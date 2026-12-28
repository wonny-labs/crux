/* SPDX-License-Identifier: Apache-2.0 */
/* The DHCP port of the network settings service (components/network_settings/ports/zephyr) with
 * Zephyr's own DHCPv4 client. The interface is a dummy one: what the client sends goes to a small
 * server below, which answers as RFC 2131 says a server does, or stays silent. No address reaches
 * another host. The structure follows Zephyr's own client test (tests/net/dhcpv4/client).
 *
 * The time values are the client's own, and native_sim skips the idle time between them. */
#include <crux/network_settings_apply_port.h>
#include <crux/network_settings_dhcp_port.h>

/* Before net_if.h, which compares its log level with a value of this header. */
#include <zephyr/logging/log.h>

#include <zephyr/kernel.h>
#include <zephyr/net/dummy.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_pkt.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/ztest.h>

/* After net_if.h, whose type it uses without including it. */
#include <zephyr/net/dhcpv4.h>

#include <string.h>

#define ADDRESS(a, b, c, d)                                                                        \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

/* The first DISCOVER goes out at most 10 s after the start (RFC 2131, section 4.4.1), and two
 * DISCOVERs are at most 64 s apart, plus one second of random (section 4.1). */
#define FIRST_LEASE_S 12
#define LATE_SERVER_S 75

/* --- the server --- */

#define SERVER_ADDRESS ADDRESS(203, 0, 113, 1)
#define LEASE_ONE ADDRESS(203, 0, 113, 50)
#define LEASE_TWO ADDRESS(203, 0, 113, 77)

enum { DISCOVER = 1, OFFER = 2, REQUEST = 3, ACK = 5, NAK = 6 };

/* IPv4 header, UDP header, the fixed part of a DHCP message and its cookie. */
#define IP_BYTES 20u
#define UDP_BYTES 8u
#define DHCP_BYTES 236u
#define HEADERS (IP_BYTES + UDP_BYTES)
#define OPTIONS_AT (HEADERS + DHCP_BYTES + 4u)
#define MESSAGE_MAX 600u

static struct {
    bool on;
    uint32_t address;
    uint32_t lease_s;
    uint32_t t1_s;
    uint32_t t2_s;
} server;

static atomic_t discovers;
static atomic_t requests;
static uint8_t incoming[MESSAGE_MAX];
static uint8_t reply[MESSAGE_MAX];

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
        sys_put_be32(server.address, &reply[HEADERS + 16u]);
    }
    sys_put_be32(0x63825363u, &reply[HEADERS + DHCP_BYTES]);
    reply[at] = 53u;
    reply[at + 1u] = 1u;
    reply[at + 2u] = type;
    at = put_option(at + 3u, 54u, SERVER_ADDRESS);
    if (type != NAK) {
        at = put_option(at, 1u, ADDRESS(255, 255, 255, 0));
        at = put_option(at, 3u, SERVER_ADDRESS); /* the router */
        at = put_option(at, 51u, server.lease_s);
        at = put_option(at, 58u, server.t1_s);
        at = put_option(at, 59u, server.t2_s);
    }
    reply[at++] = 255u;

    reply[0] = 0x45u;
    sys_put_be16((uint16_t)at, &reply[2]);
    reply[8] = 64u;
    reply[9] = 17u;
    sys_put_be32(SERVER_ADDRESS, &reply[12]);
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
        return 0;
    }
    type = option(incoming, length, 53u);
    if (type == NULL) {
        return 0;
    }
    if (*type == DISCOVER) {
        (void)atomic_inc(&discovers);
        return server.on ? answer(net_pkt_iface(pkt), OFFER) : 0;
    }
    if (*type != REQUEST) {
        return 0;
    }
    (void)atomic_inc(&requests);
    if (!server.on) {
        return 0;
    }
    /* The address that the client holds, or the one that it asks for. */
    requested = option(incoming, length, 50u);
    wanted = requested != NULL ? sys_get_be32(requested) : sys_get_be32(&incoming[HEADERS + 12u]);
    return answer(net_pkt_iface(pkt), wanted == server.address ? ACK : NAK);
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

/* --- what the tests read --- */

static bool on_interface(uint32_t host_order)
{
    struct net_in_addr address = {.s_addr = net_htonl(host_order)};
    struct net_if_addr *found = net_if_ipv4_addr_lookup_by_iface(net_if_get_default(), &address);

    return found != NULL && found->is_added;
}

static uint32_t gateway(void)
{
    struct net_in_addr address = net_if_ipv4_get_gw(net_if_get_default());

    return net_ntohl(address.s_addr);
}

static crux_network_lease_t lease_now(void)
{
    crux_network_lease_t lease;

    memset(&lease, 0xA5, sizeof lease);
    crux_network_settings_port_dhcp_lease(&lease);
    return lease;
}

/* Seconds until the lease has the state, at most limit; limit + 1 when it did not get there. */
static int wait_for(crux_network_lease_state_t state, int limit)
{
    for (int second = 0; second <= limit; ++second) {
        if (lease_now().state == state) {
            return second;
        }
        k_sleep(K_SECONDS(1));
    }
    return limit + 1;
}

static void check_no_address(crux_network_lease_state_t state)
{
    const crux_network_lease_t lease = lease_now();
    crux_network_settings_t running;

    zassert_equal(lease.state, state, "state %d", lease.state);
    zassert_equal(lease.remaining_s, 0u);
    zassert_equal(lease.values.address, 0u);
    zassert_false(crux_network_settings_port_running(&running));
    zassert_equal(gateway(), 0u);
}

static void check_lease(uint32_t address)
{
    const crux_network_lease_t lease = lease_now();
    crux_network_settings_t running = {0};

    zassert_equal(lease.state, CRUX_NETWORK_LEASE_HELD, "state %d", lease.state);
    zassert_equal(lease.values.address, address);
    zassert_equal(lease.values.prefix_length, 24u);
    zassert_true(lease.values.has_gateway);
    zassert_equal(lease.values.gateway, SERVER_ADDRESS);
    zassert_true(lease.remaining_s > 0u && lease.remaining_s <= server.lease_s);
    zassert_true(crux_network_settings_port_running(&running));
    zassert_equal(running.address, address);
    zassert_true(on_interface(address));
    zassert_equal(gateway(), SERVER_ADDRESS);
}

static const crux_network_settings_t defaults = {ADDRESS(192, 0, 2, 10), 24u, true,
                                                 ADDRESS(192, 0, 2, 1)};

static struct net_in_addr held;
static bool holding;

/* Every case starts as a boot does: the interface up with an address that the image gave it, the
 * client stopped, and nothing remembered of an earlier lease, which only RAM holds. */
static void before(void *fixture)
{
    struct net_if *iface = net_if_get_default();

    ARG_UNUSED(fixture);
    zassert_not_null(iface);
    net_if_carrier_on(iface);
    net_dhcpv4_stop(iface);
    iface->config.dhcpv4.requested_ip.s_addr = 0u;
    zassert_true(crux_network_settings_port_apply(&defaults));
    server.on = true;
    server.address = LEASE_ONE;
    server.lease_s = 300u;
    server.t1_s = 150u;
    server.t2_s = 260u;
    k_sleep(K_SECONDS(1));
    atomic_set(&discovers, 0);
    atomic_set(&requests, 0);
}

static void after(void *fixture)
{
    ARG_UNUSED(fixture);
    if (holding) {
        holding = false;
        (void)net_if_addr_unref(net_if_get_default(), NET_AF_INET, &held, NULL);
    }
}

/* --- the cases --- */

ZTEST(network_dhcp, test_the_lease_replaces_the_address_of_the_image)
{
    zassert_true(crux_network_settings_port_dhcp_start());
    /* The start waits for nobody, and the static address is gone at once. */
    check_no_address(CRUX_NETWORK_LEASE_SEARCHING);
    zassert_false(on_interface(defaults.address));
    zassert_true(wait_for(CRUX_NETWORK_LEASE_HELD, FIRST_LEASE_S) <= FIRST_LEASE_S);
    check_lease(LEASE_ONE);
}

ZTEST(network_dhcp, test_without_a_server_there_is_no_address_and_the_client_keeps_asking)
{
    atomic_val_t before_hour;

    server.on = false;
    zassert_true(crux_network_settings_port_dhcp_start());
    k_sleep(K_MINUTES(10));
    check_no_address(CRUX_NETWORK_LEASE_SEARCHING);
    zassert_true(atomic_get(&discovers) >= 8, "%ld", atomic_get(&discovers));
    before_hour = atomic_get(&discovers);
    k_sleep(K_HOURS(1));
    check_no_address(CRUX_NETWORK_LEASE_SEARCHING);
    zassert_true(atomic_get(&discovers) - before_hour >= 3600 / LATE_SERVER_S);
}

ZTEST(network_dhcp, test_a_server_that_appears_late_is_found)
{
    server.on = false;
    zassert_true(crux_network_settings_port_dhcp_start());
    k_sleep(K_MINUTES(10));
    server.on = true;
    zassert_true(wait_for(CRUX_NETWORK_LEASE_HELD, LATE_SERVER_S) <= LATE_SERVER_S);
    check_lease(LEASE_ONE);
}

ZTEST(network_dhcp, test_a_lease_is_renewed)
{
    zassert_true(crux_network_settings_port_dhcp_start());
    (void)wait_for(CRUX_NETWORK_LEASE_HELD, FIRST_LEASE_S);
    atomic_set(&requests, 0);
    k_sleep(K_SECONDS(100));
    zassert_true(lease_now().remaining_s <= 200u);
    k_sleep(K_SECONDS(60));
    /* T1 has passed: the same address, for a full period from the renewal. */
    zassert_equal(atomic_get(&requests), 1);
    zassert_true(lease_now().remaining_s > 280u);
    k_sleep(K_HOURS(1));
    check_lease(LEASE_ONE);
}

ZTEST(network_dhcp, test_the_address_goes_when_the_lease_ends)
{
    zassert_true(crux_network_settings_port_dhcp_start());
    (void)wait_for(CRUX_NETWORK_LEASE_HELD, FIRST_LEASE_S);
    server.on = false;
    k_sleep(K_SECONDS(270));
    check_lease(LEASE_ONE);
    k_sleep(K_SECONDS(40));
    check_no_address(CRUX_NETWORK_LEASE_SEARCHING);
    zassert_false(on_interface(LEASE_ONE));
    zassert_false(on_interface(defaults.address), "no other address takes its place");
    server.on = true;
    zassert_true(wait_for(CRUX_NETWORK_LEASE_HELD, LATE_SERVER_S) <= LATE_SERVER_S);
}

ZTEST(network_dhcp, test_a_changed_address_replaces_the_old_one)
{
    zassert_true(crux_network_settings_port_dhcp_start());
    (void)wait_for(CRUX_NETWORK_LEASE_HELD, FIRST_LEASE_S);
    server.address = LEASE_TWO;
    k_sleep(K_SECONDS(170));
    check_lease(LEASE_TWO);
    zassert_false(on_interface(LEASE_ONE));
}

/* A connection keeps the slot of the old address in use, so the interface needs a second one. */
ZTEST(network_dhcp, test_a_connection_on_the_old_address_does_not_stop_the_new_one)
{
    zassert_true(crux_network_settings_port_dhcp_start());
    (void)wait_for(CRUX_NETWORK_LEASE_HELD, FIRST_LEASE_S);
    held.s_addr = net_htonl(LEASE_ONE);
    zassert_not_null(net_if_addr_ref(net_if_get_default(), NET_AF_INET, &held));
    holding = true;
    server.address = LEASE_TWO;
    k_sleep(K_SECONDS(170));
    check_lease(LEASE_TWO);
    zassert_false(on_interface(LEASE_ONE));
}

ZTEST(network_dhcp, test_a_link_that_goes_and_comes_back)
{
    zassert_true(crux_network_settings_port_dhcp_start());
    (void)wait_for(CRUX_NETWORK_LEASE_HELD, FIRST_LEASE_S);
    net_if_carrier_off(net_if_get_default());
    k_sleep(K_SECONDS(1));
    check_no_address(CRUX_NETWORK_LEASE_LINK_DOWN);
    /* Another network behind the same cable. */
    server.address = LEASE_TWO;
    net_if_carrier_on(net_if_get_default());
    zassert_true(wait_for(CRUX_NETWORK_LEASE_HELD, 30) <= 30);
    check_lease(LEASE_TWO);
}

ZTEST(network_dhcp, test_a_lease_with_no_end)
{
    server.lease_s = UINT32_MAX;
    server.t1_s = UINT32_MAX / 2u;
    server.t2_s = UINT32_MAX / 8u * 7u;
    zassert_true(crux_network_settings_port_dhcp_start());
    (void)wait_for(CRUX_NETWORK_LEASE_HELD, FIRST_LEASE_S);
    k_sleep(K_HOURS(1));
    zassert_equal(lease_now().remaining_s, CRUX_NETWORK_LEASE_NO_END);
}

/* A product that applies a static address after all, as the boot does when the start fails. */
ZTEST(network_dhcp, test_a_static_address_ends_the_client)
{
    zassert_true(crux_network_settings_port_dhcp_start());
    (void)wait_for(CRUX_NETWORK_LEASE_HELD, FIRST_LEASE_S);
    zassert_true(crux_network_settings_port_apply(&defaults));
    zassert_equal(lease_now().state, CRUX_NETWORK_LEASE_NONE);
    zassert_equal(lease_now().remaining_s, 0u);
    atomic_set(&discovers, 0);
    atomic_set(&requests, 0);
    k_sleep(K_HOURS(1));
    zassert_equal(atomic_get(&discovers) + atomic_get(&requests), 0);
    zassert_true(on_interface(defaults.address));
    zassert_false(on_interface(LEASE_ONE));
    zassert_equal(gateway(), defaults.gateway);
}

ZTEST_SUITE(network_dhcp, NULL, NULL, before, after, NULL);
