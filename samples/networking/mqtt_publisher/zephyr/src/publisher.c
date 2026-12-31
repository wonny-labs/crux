/* One MQTT 3.1.1 message over TLS with Zephyr's MQTT client and TLS sockets.
 *
 * The client's own TLS transport sends CONNECT before the application can reach the socket to set a
 * send limit, and applies such a limit to each part of a packet. This file therefore gives the
 * client a custom transport, which limits each whole packet. The socket is always a TLS socket, so
 * a failed handshake never continues in plaintext. */
#include "publisher.h"
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>

/* The application's own number for the CA certificate in Zephyr's TLS credential store. Another
 * credential in the same application needs another number. */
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

/* The one connection. */
static int sock = -1;

static int64_t reply_deadline(void)
{
    return k_uptime_get() + CONFIG_CRUX_SAMPLE_MQTT_REPLY_TIMEOUT_MS;
}

static int send_all(const uint8_t *data, size_t size, int64_t deadline)
{
    while (size > 0) {
        const int64_t left = deadline - k_uptime_get();
        if (left <= 0) {
            return -ETIMEDOUT;
        }
        const struct zsock_timeval limit = {.tv_sec = left / 1000, .tv_usec = (left % 1000) * 1000};
        if (zsock_setsockopt(sock, ZSOCK_SOL_SOCKET, ZSOCK_SO_SNDTIMEO, &limit, sizeof(limit)) !=
            0) {
            return -errno;
        }
        const ssize_t sent = zsock_send(sock, data, size, 0);
        if (sent < 0) {
            return errno == EAGAIN ? -ETIMEDOUT : -errno;
        }
        data += sent;
        size -= sent;
    }
    return 0;
}

/* The five functions that CONFIG_MQTT_LIB_CUSTOM_TRANSPORT asks the application for. The client
 * closes the connection through the last one after any failure but one of the first. */
int mqtt_client_custom_transport_connect(struct mqtt_client *client)
{
    static const sec_tag_t tags[] = {CA_TAG};
    static const char name[] = CONFIG_CRUX_SAMPLE_MQTT_BROKER_NAME;
    const int verify = ZSOCK_TLS_PEER_VERIFY_REQUIRED;

    /* The protocol number is the lowest TLS version that the socket accepts. */
    sock = zsock_socket(NET_AF_INET, NET_SOCK_STREAM, NET_IPPROTO_TLS_1_2);
    if (sock < 0) {
        return -errno;
    }
    if (zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_PEER_VERIFY, &verify, sizeof(verify)) !=
            0 ||
        zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_SEC_TAG_LIST, tags, sizeof(tags)) != 0 ||
        zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_HOSTNAME, name, sizeof(name)) != 0 ||
        zsock_connect(sock, client->broker, sizeof(struct net_sockaddr_in)) != 0) {
        const int error = errno;
        (void)zsock_close(sock);
        sock = -1;
        return error > 0 ? -error : -EIO;
    }
    return 0;
}

int mqtt_client_custom_transport_write(struct mqtt_client *client, const uint8_t *data,
                                       uint32_t size)
{
    ARG_UNUSED(client);
    return send_all(data, size, reply_deadline());
}

int mqtt_client_custom_transport_write_msg(struct mqtt_client *client,
                                           const struct net_msghdr *message)
{
    ARG_UNUSED(client);
    const int64_t deadline = reply_deadline();
    int result = 0;
    for (size_t i = 0; result == 0 && i < message->msg_iovlen; i++) {
        result = send_all(message->msg_iov[i].iov_base, message->msg_iov[i].iov_len, deadline);
    }
    return result;
}

int mqtt_client_custom_transport_read(struct mqtt_client *client, uint8_t *data, uint32_t size,
                                      bool shall_block)
{
    ARG_UNUSED(client);
    /* The client blocks only to read a received message, and this sample subscribes to none. */
    if (shall_block) {
        return -ENOTSUP;
    }
    const ssize_t received = zsock_recv(sock, data, size, ZSOCK_MSG_DONTWAIT);
    return received < 0 ? -errno : (int)received;
}

int mqtt_client_custom_transport_disconnect(struct mqtt_client *client)
{
    ARG_UNUSED(client);
    const int result = zsock_close(sock) == 0 ? 0 : -errno;
    sock = -1;
    return result;
}

/* Handles input until *done, an error or the deadline. */
static int wait_for(struct mqtt_client *client, const bool *done)
{
    const int64_t deadline = reply_deadline();
    while (!*done) {
        int64_t left = deadline - k_uptime_get();
        if (left <= 0) {
            return -ETIMEDOUT;
        }
        struct zsock_pollfd item = {.fd = sock, .events = ZSOCK_POLLIN};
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
        return result;
    }
    return wait_for(client, &session.acknowledged);
}

int mqtt_publisher_publish(const void *payload, size_t size)
{
    static struct mqtt_client client;
    static uint8_t receive_buffer[128], send_buffer[256];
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
    client.transport.type = MQTT_TRANSPORT_CUSTOM;

    result = mqtt_connect(&client);
    if (result != 0) {
        return result;
    }
    result = publish(&client, payload, size);
    if (result == 0) {
        /* The broker already has the message, so a failure to say goodbye does not matter. */
        (void)mqtt_disconnect(&client, NULL);
    }
    /* Closes the connection if it is still open, and does nothing after a disconnect. */
    (void)mqtt_abort(&client);
    return result;
}
