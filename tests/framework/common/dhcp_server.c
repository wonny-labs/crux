/* SPDX-License-Identifier: Apache-2.0 */

#include "dhcp_server.h"

/* Before net_if.h, which compares its log level with a value of this header. */
#include <zephyr/logging/log.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/net/dummy.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_pkt.h>
#include <zephyr/sys/byteorder.h>

#include <errno.h>
#include <stddef.h>
#include <string.h>

enum { DISCOVER = 1, OFFER = 2, REQUEST = 3, ACK = 5, NAK = 6 };

/* IPv4 header, UDP header, the fixed part of a DHCP message and its cookie. */
#define IP_BYTES 20u
#define UDP_BYTES 8u
#define DHCP_BYTES 236u
#define HEADERS (IP_BYTES + UDP_BYTES)
#define OPTIONS_AT (HEADERS + DHCP_BYTES + 4u)
#define MESSAGE_MAX 600u

struct dhcp_server dhcp_server = {
    .on = true,
    .address = DHCP_SERVER_IPV4(203, 0, 113, 50),
    .netmask = DHCP_SERVER_IPV4(255, 255, 255, 0),
    .lease_s = 300u,
    .t1_s = 150u,
    .t2_s = 260u,
};

atomic_t dhcp_server_discovers;
atomic_t dhcp_server_requests;
atomic_t dhcp_server_others[2];
static uint8_t incoming[MESSAGE_MAX];
static uint8_t reply[MESSAGE_MAX];

static bool is_second(const struct net_if *iface)
{
#if DT_HAS_CHOSEN(crux_network_port2)
    return net_if_get_device((struct net_if *)iface) ==
           DEVICE_DT_GET(DT_CHOSEN(crux_network_port2));
#else
    ARG_UNUSED(iface);
    return false;
#endif
}

static uint32_t address_for(const struct net_if *iface)
{
    return is_second(iface) ? dhcp_server.second_address : dhcp_server.address;
}

static const uint8_t *option(const uint8_t *message, size_t length, uint8_t code)
{
    size_t at = OPTIONS_AT;

    while (at + 1u < length && message[at] != 255u) {
        if (message[at] == 0u) {
            ++at;
            continue;
        }
        if (message[at] == code) {
            return &message[at + 2u];
        }
        at += 2u + message[at + 1u];
    }
    return NULL;
}

static size_t put_option(size_t at, uint8_t code, uint32_t value)
{
    reply[at] = code;
    reply[at + 1u] = 4u;
    sys_put_be32(value, &reply[at + 2u]);
    return at + 6u;
}

static uint16_t header_checksum(const uint8_t *header)
{
    uint32_t sum = 0u;

    for (size_t at = 0u; at < IP_BYTES; at += 2u) {
        sum += sys_get_be16(&header[at]);
    }
    sum = (sum & 0xFFFFu) + (sum >> 16);
    sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

static int answer(struct net_if *iface, uint8_t type)
{
    size_t at = OPTIONS_AT;
    struct net_pkt *pkt;

    memset(reply, 0, sizeof reply);
    reply[HEADERS] = 2u;      /* a reply */
    reply[HEADERS + 1u] = 1u; /* Ethernet */
    reply[HEADERS + 2u] = 6u;
    memcpy(&reply[HEADERS + 4u], &incoming[HEADERS + 4u], 4u);    /* xid */
    memcpy(&reply[HEADERS + 28u], &incoming[HEADERS + 28u], 16u); /* chaddr */
    if (type != NAK) {
        sys_put_be32(address_for(iface), &reply[HEADERS + 16u]);
    }
    sys_put_be32(0x63825363u, &reply[HEADERS + DHCP_BYTES]);
    reply[at] = 53u;
    reply[at + 1u] = 1u;
    reply[at + 2u] = type;
    at = put_option(at + 3u, 54u, DHCP_SERVER_ADDRESS);
    if (type != NAK) {
        at = put_option(at, 1u, dhcp_server.netmask);
        at = put_option(at, 3u, DHCP_SERVER_ADDRESS); /* the router */
        at = put_option(at, 51u, dhcp_server.lease_s);
        at = put_option(at, 58u, dhcp_server.t1_s);
        at = put_option(at, 59u, dhcp_server.t2_s);
    }
    reply[at++] = 255u;

    reply[0] = 0x45u;
    sys_put_be16((uint16_t)at, &reply[2]);
    reply[8] = 64u;
    reply[9] = 17u;
    sys_put_be32(DHCP_SERVER_ADDRESS, &reply[12]);
    sys_put_be32(UINT32_MAX, &reply[16]);
    sys_put_be16(header_checksum(reply), &reply[10]);
    sys_put_be16(67u, &reply[IP_BYTES]);
    sys_put_be16(68u, &reply[IP_BYTES + 2u]);
    sys_put_be16((uint16_t)(at - IP_BYTES), &reply[IP_BYTES + 4u]);

    pkt = net_pkt_rx_alloc_with_buffer(iface, at, NET_AF_INET, 0, K_NO_WAIT);
    if (pkt == NULL) {
        return -ENOMEM;
    }
    if (net_pkt_write(pkt, reply, at) < 0 || net_recv_data(iface, pkt) < 0) {
        net_pkt_unref(pkt);
        return -EIO;
    }
    return 0;
}

static int from_client(const struct device *dev, struct net_pkt *pkt)
{
    const size_t length = net_pkt_get_len(pkt);
    const uint8_t *type;
    const uint8_t *requested;
    uint32_t wanted;
    bool answers;

    ARG_UNUSED(dev);
    if (length > sizeof incoming) {
        return -EMSGSIZE;
    }
    net_pkt_cursor_init(pkt);
    if (net_pkt_read(pkt, incoming, length) < 0) {
        return -EIO;
    }
    if (length < OPTIONS_AT || incoming[9] != 17u ||
        sys_get_be16(&incoming[IP_BYTES + 2u]) != 67u) {
        (void)atomic_inc(&dhcp_server_others[is_second(net_pkt_iface(pkt)) ? 1 : 0]);
        return 0;
    }
    answers = dhcp_server.on && address_for(net_pkt_iface(pkt)) != 0u;
    type = option(incoming, length, 53u);
    if (type == NULL) {
        return 0;
    }
    if (*type == DISCOVER) {
        (void)atomic_inc(&dhcp_server_discovers);
        return answers ? answer(net_pkt_iface(pkt), OFFER) : 0;
    }
    if (*type != REQUEST) {
        return 0;
    }
    (void)atomic_inc(&dhcp_server_requests);
    if (!answers) {
        return 0;
    }
    /* The address that the client holds, or the one that it asks for. */
    requested = option(incoming, length, 50u);
    wanted = requested != NULL ? sys_get_be32(requested) : sys_get_be32(&incoming[HEADERS + 12u]);
    return answer(net_pkt_iface(pkt), wanted == address_for(net_pkt_iface(pkt)) ? ACK : NAK);
}

static uint8_t mac[6] = {0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}; /* RFC 7042, documentation */

static void interface_init(struct net_if *iface)
{
    (void)net_if_set_link_addr(iface, mac, sizeof mac, NET_LINK_ETHERNET);
}

static const struct dummy_api interface_api = {.iface_api.init = interface_init,
                                               .send = from_client};

NET_DEVICE_INIT(dhcp_test_interface, "dhcp_test", NULL, NULL, NULL, NULL,
                CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &interface_api, DUMMY_L2,
                NET_L2_GET_CTX_TYPE(DUMMY_L2), 576);

#if DT_HAS_CHOSEN(crux_network_port2)
static uint8_t second_mac[6] = {0x00, 0x00, 0x5E, 0x00, 0x53, 0x02};

static void second_interface_init(struct net_if *iface)
{
    (void)net_if_set_link_addr(iface, second_mac, sizeof second_mac, NET_LINK_ETHERNET);
}

static const struct dummy_api second_interface_api = {.iface_api.init = second_interface_init,
                                                      .send = from_client};

NET_DEVICE_DT_DEFINE(DT_CHOSEN(crux_network_port2), NULL, NULL, NULL, NULL,
                     CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &second_interface_api, DUMMY_L2,
                     NET_L2_GET_CTX_TYPE(DUMMY_L2), 576);
#endif
