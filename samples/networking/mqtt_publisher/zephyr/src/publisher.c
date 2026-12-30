/* One MQTT 3.1.1 message over TLS with Zephyr's MQTT client. The transport type is always TLS, so a
 * failed handshake never continues in plaintext. */
#include "publisher.h"
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>

#define CA_TAG 1
/* Any identifier but 0 will do: one message is in flight, in a session that starts clean. */
#define MESSAGE_ID 1

static const unsigned char ca_certificate[] = {
#include "ca.der.inc"
};

/* What the broker did, as the event handler saw it. The handler runs inside mqtt_* calls of this
 * thread. */
static struct {
    bool connected;
    bool acknowledged;
    int error;
} session;

static void on_event(struct mqtt_client *client, const struct mqtt_evt *event)
{
    ARG_UNUSED(client);
    switch (event->type) {
    case MQTT_EVT_CONNACK:
        if (event->result == 0) {
            session.connected = true;
        } else {
            session.error = event->result < 0 ? event->result : -ECONNREFUSED;
        }
        break;
    case MQTT_EVT_PUBACK:
        if (event->result == 0 && event->param.puback.message_id == MESSAGE_ID) {
            session.acknowledged = true;
        }
        break;
    case MQTT_EVT_DISCONNECT:
        if (session.error == 0) {
            session.error = event->result < 0 ? event->result : -ECONNRESET;
        }
        break;
    default:
        break;
    }
}

/* Handles input until *done, an error or the deadline. */
static int wait_for(struct mqtt_client *client, const bool *done)
{
    const int64_t deadline = k_uptime_get() + CONFIG_CRUX_SAMPLE_MQTT_REPLY_TIMEOUT_MS;
    while (!*done) {
        int64_t left = deadline - k_uptime_get();
        if (left <= 0) {
            return -ETIMEDOUT;
        }
        struct zsock_pollfd item = {.fd = client->transport.tls.sock, .events = ZSOCK_POLLIN};
        int result = zsock_poll(&item, 1, (int)left);
        if (result < 0) {
            return -errno;
        }
        if (result == 0) {
            return -ETIMEDOUT;
        }
        result = mqtt_input(client);
        if (session.error != 0) {
            return session.error;
        }
        if (result < 0) {
            return result;
        }
    }
    return 0;
}

static int publish(struct mqtt_client *client, const void *payload, size_t size)
{
    /* The client library sends with no limit of its own. */
    const struct zsock_timeval limit = {
        .tv_sec = CONFIG_CRUX_SAMPLE_MQTT_REPLY_TIMEOUT_MS / 1000,
        .tv_usec = (CONFIG_CRUX_SAMPLE_MQTT_REPLY_TIMEOUT_MS % 1000) * 1000,
    };
    if (zsock_setsockopt(client->transport.tls.sock, ZSOCK_SOL_SOCKET, ZSOCK_SO_SNDTIMEO, &limit,
                         sizeof(limit)) != 0) {
        return -errno;
    }
    int result = wait_for(client, &session.connected);
    if (result != 0) {
        return result;
    }

    static const char topic[] = CONFIG_CRUX_SAMPLE_MQTT_TOPIC;
    const struct mqtt_publish_param message = {
        .message.topic = {.topic = {.utf8 = (const uint8_t *)topic, .size = sizeof(topic) - 1},
                          .qos = MQTT_QOS_1_AT_LEAST_ONCE},
        .message.payload = {.data = (uint8_t *)payload, .len = size},
        .message_id = MESSAGE_ID,
    };
    result = mqtt_publish(client, &message);
    if (result != 0) {
        return result == -EAGAIN ? -ETIMEDOUT : result;
    }
    return wait_for(client, &session.acknowledged);
}

int mqtt_publisher_publish(const void *payload, size_t size)
{
    static struct mqtt_client client;
    static uint8_t receive_buffer[128], send_buffer[256];
    static const sec_tag_t tags[] = {CA_TAG};
    static const char client_id[] = CONFIG_CRUX_SAMPLE_MQTT_CLIENT_ID;
    struct net_sockaddr_in broker = {
        .sin_family = NET_AF_INET,
        .sin_port = net_htons(CONFIG_CRUX_SAMPLE_MQTT_BROKER_PORT),
    };

    if (payload == NULL || size == 0 ||
        zsock_inet_pton(NET_AF_INET, CONFIG_CRUX_SAMPLE_MQTT_BROKER_ADDRESS, &broker.sin_addr) !=
            1) {
        return -EINVAL;
    }
    int result = tls_credential_add(CA_TAG, TLS_CREDENTIAL_CA_CERTIFICATE, ca_certificate,
                                    sizeof(ca_certificate));
    if (result != 0 && result != -EEXIST) {
        return result;
    }

    memset(&session, 0, sizeof(session));
    mqtt_client_init(&client);
    client.broker = &broker;
    client.evt_cb = on_event;
    client.client_id.utf8 = (const uint8_t *)client_id;
    client.client_id.size = sizeof(client_id) - 1;
    client.protocol_version = MQTT_VERSION_3_1_1;
    client.rx_buf = receive_buffer;
    client.rx_buf_size = sizeof(receive_buffer);
    client.tx_buf = send_buffer;
    client.tx_buf_size = sizeof(send_buffer);
    client.transport.type = MQTT_TRANSPORT_SECURE;
    client.transport.tls.config = (struct mqtt_sec_config){
        .peer_verify = ZSOCK_TLS_PEER_VERIFY_REQUIRED,
        .sec_tag_list = tags,
        .sec_tag_count = ARRAY_SIZE(tags),
        .hostname = CONFIG_CRUX_SAMPLE_MQTT_BROKER_NAME,
    };

    result = mqtt_connect(&client);
    if (result != 0) {
        return result;
    }
    result = publish(&client, payload, size);
    if (result == 0) {
        result = mqtt_disconnect(&client, NULL);
    }
    /* Closes the socket if it is still open, and does nothing after a disconnect. */
    (void)mqtt_abort(&client);
    return result;
}
