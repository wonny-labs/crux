/* SPDX-License-Identifier: Apache-2.0 */
/* Crux's port of the network settings service for two interfaces, with Zephyr's own IPv4 code and
 * DHCPv4 client: neither interface changes the other one, and the second one never keeps a
 * gateway. And the filter: a connection to a port that it refuses gets no answer when it comes in
 * on the second interface.
 *
 * Both interfaces are dummy ones (../common/dhcp_server.c), and no packet reaches another host. The
 * device answers a connection to a port without a listener with a reset (RFC 9293, section 3.10.7),
 * so the tests need no listener to see whether a packet passed the filter. */
#include "dhcp_server.h"

#include <crux/network_settings_apply_port.h>
#include <crux/network_settings_dhcp_port.h>
#include <crux/network_settings_second_filter.h>
#include <crux/network_settings_second_port.h>

/* Before net_if.h, which compares its log level with a value of this header. */
#include <zephyr/logging/log.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/net/net_context.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_pkt.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/ztest.h>

/* After net_if.h, whose type it uses without including it. */
#include <zephyr/net/dhcpv4.h>

#include <string.h>

#define ADDRESS DHCP_SERVER_IPV4
#define FIRST_LEASE_S 12
#define LEASE_ONE ADDRESS(203, 0, 113, 50)
#define LEASE_TWO ADDRESS(198, 51, 100, 60)

static const crux_network_settings_t first_static = {ADDRESS(192, 0, 2, 10), 24u, true,
                                                     ADDRESS(192, 0, 2, 1)};
static const crux_network_settings_t second_static = {ADDRESS(198, 18, 0, 10), 16u, false, 0u};

static struct net_if *second_iface(void)
{
    return net_if_lookup_by_dev(DEVICE_DT_GET(DT_CHOSEN(crux_network_port2)));
}

static uint32_t gateway_of(struct net_if *iface)
{
    return net_ntohl(net_if_ipv4_get_gw(iface).s_addr);
}

static void check_values(bool (*running)(crux_network_settings_t *),
                         const crux_network_settings_t *expected)
{
    crux_network_settings_t now = {0};

    zassert_true(running(&now));
    zassert_equal(now.address, expected->address);
    zassert_equal(now.prefix_length, expected->prefix_length);
    zassert_equal(now.has_gateway, expected->has_gateway);
    zassert_equal(now.gateway, expected->gateway);
}

static struct net_if *default_iface;

static void before(void *fixture)
{
    ARG_UNUSED(fixture);
    if (default_iface == NULL) {
        default_iface = net_if_get_default();
    }
    net_if_set_default(default_iface);
    zassert_not_null(second_iface());
    zassert_not_equal(default_iface, second_iface());
    default_iface->config.dhcpv4.requested_ip.s_addr = 0u;
    second_iface()->config.dhcpv4.requested_ip.s_addr = 0u;
    zassert_true(crux_network_settings_port_apply(&first_static));
    zassert_true(crux_network_second_port_apply(&second_static));
    dhcp_server.on = true;
    dhcp_server.address = LEASE_ONE;
    dhcp_server.second_address = LEASE_TWO;
    dhcp_server.netmask = ADDRESS(255, 255, 255, 0);
    k_sleep(K_SECONDS(1));
    atomic_set(&dhcp_server_others[0], 0);
    atomic_set(&dhcp_server_others[1], 0);
}

/* --- the two interfaces --- */

ZTEST(network_second, test_each_interface_has_its_own_address)
{
    crux_network_settings_t other = {ADDRESS(198, 18, 7, 20), 24u, false, 0u};

    check_values(crux_network_settings_port_running, &first_static);
    check_values(crux_network_second_port_running, &second_static);
    zassert_true(crux_network_second_port_apply(&other));
    check_values(crux_network_settings_port_running, &first_static);
    check_values(crux_network_second_port_running, &other);
    zassert_equal(gateway_of(second_iface()), 0u);
    zassert_equal(gateway_of(default_iface), first_static.gateway);
}

ZTEST(network_second, test_both_get_a_lease_and_only_the_first_a_gateway)
{
    crux_network_lease_t lease = {0};

    zassert_true(crux_network_settings_port_dhcp_start());
    zassert_true(crux_network_second_port_dhcp_start());
    k_sleep(K_SECONDS(FIRST_LEASE_S));
    crux_network_settings_port_dhcp_lease(&lease);
    zassert_equal(lease.state, CRUX_NETWORK_LEASE_HELD);
    zassert_equal(lease.values.address, LEASE_ONE);
    zassert_equal(lease.values.gateway, DHCP_SERVER_ADDRESS);
    crux_network_second_port_dhcp_lease(&lease);
    zassert_equal(lease.state, CRUX_NETWORK_LEASE_HELD);
    zassert_equal(lease.values.address, LEASE_TWO);
    zassert_false(lease.values.has_gateway, "the server names a router");
    zassert_equal(gateway_of(second_iface()), 0u);

    /* The end of one client leaves the other one its lease. */
    crux_network_second_port_dhcp_stop();
    crux_network_second_port_dhcp_lease(&lease);
    zassert_equal(lease.state, CRUX_NETWORK_LEASE_NONE);
    zassert_false(crux_network_second_port_running(&lease.values));
    zassert_equal(gateway_of(second_iface()), 0u);
    crux_network_settings_port_dhcp_lease(&lease);
    zassert_equal(lease.state, CRUX_NETWORK_LEASE_HELD);
    zassert_equal(gateway_of(default_iface), DHCP_SERVER_ADDRESS);

    /* A client that was stopped starts again. */
    zassert_true(crux_network_second_port_dhcp_start());
    k_sleep(K_SECONDS(FIRST_LEASE_S));
    crux_network_second_port_dhcp_lease(&lease);
    zassert_equal(lease.state, CRUX_NETWORK_LEASE_HELD);
}

/* Such a lease has no network that could be compared. The port reports it as held with the prefix
 * length 0, so that crux_network_second_check_leases() can refuse it, and it has no values. */
static void check_no_prefix(bool (*running)(crux_network_settings_t *),
                            void (*read)(crux_network_lease_t *), void (*stop)(void),
                            struct net_if *iface, uint32_t address)
{
    const struct net_in_addr leased = {.s_addr = net_htonl(address)};
    crux_network_settings_t values;
    crux_network_lease_t lease = {0};

    zassert_not_null(net_if_ipv4_addr_lookup_by_iface(iface, &leased), "Zephyr took the lease");
    zassert_false(running(&values));
    read(&lease);
    zassert_equal(lease.state, CRUX_NETWORK_LEASE_HELD);
    zassert_equal(lease.values.address, address);
    zassert_equal(lease.values.prefix_length, 0u);
    stop();
    read(&lease);
    zassert_equal(lease.state, CRUX_NETWORK_LEASE_NONE);
    zassert_is_null(net_if_ipv4_addr_lookup_by_iface(iface, &leased));
}

ZTEST(network_second, test_a_lease_without_a_prefix_length_is_told_and_stopped)
{
    dhcp_server.netmask = ADDRESS(255, 0, 255, 0);
    zassert_true(crux_network_settings_port_dhcp_start());
    zassert_true(crux_network_second_port_dhcp_start());
    k_sleep(K_SECONDS(FIRST_LEASE_S));
    check_no_prefix(crux_network_settings_port_running, crux_network_settings_port_dhcp_lease,
                    crux_network_settings_port_dhcp_stop, default_iface, LEASE_ONE);
    check_no_prefix(crux_network_second_port_running, crux_network_second_port_dhcp_lease,
                    crux_network_second_port_dhcp_stop, second_iface(), LEASE_TWO);
}

ZTEST(network_second, test_one_interface_for_both_is_refused)
{
    crux_network_settings_t running;
    crux_network_lease_t lease;

    net_if_set_default(second_iface());
    zassert_false(crux_network_settings_port_apply(&first_static));
    zassert_false(crux_network_settings_port_running(&running));
    zassert_false(crux_network_settings_port_dhcp_start());
    crux_network_settings_port_dhcp_lease(&lease);
    zassert_equal(lease.state, CRUX_NETWORK_LEASE_NONE);
    check_values(crux_network_second_port_running, &second_static);
}

/* --- the way out: the first interface has the gateway, the second one its own network only --- */

/* 198.51.100.9 has ten leading bits in common with the network of the second interface and five
 * with the one of the first, and is in neither. */
#define DISTANT ADDRESS(198, 51, 100, 9)

/* The interface that Zephyr picks for a host, checked with a datagram that is really sent. */
static struct net_if *way_to(uint32_t host)
{
    struct net_sockaddr_in to = {.sin_family = NET_AF_INET, .sin_port = net_htons(9u)};
    const struct net_in_addr *source = NULL;
    struct net_context *context;
    struct net_if *iface;
    struct net_if *owner = NULL;
    const char byte = 0;

    to.sin_addr.s_addr = net_htonl(host);
    iface = net_if_ipv4_select_src_iface_addr(&to.sin_addr, &source);
    zassert_not_null(source);
    zassert_not_null(net_if_ipv4_addr_lookup(source, &owner));
    zassert_equal(owner, iface, "the source address is another interface's");

    atomic_set(&dhcp_server_others[0], 0);
    atomic_set(&dhcp_server_others[1], 0);
    zassert_ok(net_context_get(NET_AF_INET, NET_SOCK_DGRAM, NET_IPPROTO_UDP, &context));
    zassert_ok(
        net_context_connect(context, (struct net_sockaddr *)&to, sizeof to, NULL, K_NO_WAIT, NULL));
    zassert_equal(net_context_send(context, &byte, sizeof byte, NULL, K_NO_WAIT, NULL),
                  (int)sizeof byte);
    k_sleep(K_MSEC(200));
    zassert_ok(net_context_put(context));
    zassert_equal(atomic_get(&dhcp_server_others[0]), iface == second_iface() ? 0 : 1);
    zassert_equal(atomic_get(&dhcp_server_others[1]), iface == second_iface() ? 1 : 0);
    return iface;
}

ZTEST(network_second, test_a_distant_host_is_reached_through_the_gateway)
{
    static const crux_network_settings_t other_gateway = {ADDRESS(192, 0, 2, 10), 24u, true,
                                                          ADDRESS(192, 0, 2, 254)};
    static const crux_network_settings_t no_gateway = {ADDRESS(192, 0, 2, 10), 24u, false, 0u};
    struct net_if_router *router;

    zassert_equal(way_to(DISTANT), default_iface);
    zassert_equal(way_to(ADDRESS(192, 0, 2, 77)), default_iface);
    zassert_equal(way_to(ADDRESS(198, 18, 9, 9)), second_iface());

    /* One router, which follows the settings. */
    zassert_true(crux_network_settings_port_apply(&other_gateway));
    router = net_if_ipv4_router_find_default(NULL, NULL);
    zassert_not_null(router);
    zassert_equal(net_ntohl(net_if_router_ipv4(router)->s_addr), other_gateway.gateway);
    zassert_equal(way_to(DISTANT), default_iface);
    zassert_true(crux_network_settings_port_apply(&no_gateway));
    zassert_is_null(net_if_ipv4_router_find_default(NULL, NULL));
}

ZTEST(network_second, test_the_gateway_of_a_lease_is_the_way_out_too)
{
    crux_network_settings_t running;

    zassert_true(crux_network_settings_port_dhcp_start());
    zassert_is_null(net_if_ipv4_router_find_default(NULL, NULL));
    zassert_true(crux_network_second_port_dhcp_start());
    k_sleep(K_SECONDS(FIRST_LEASE_S));
    /* The composition reads both periodically (crux_network_second_check_leases()). */
    zassert_true(crux_network_settings_port_running(&running));
    zassert_true(crux_network_second_port_running(&running));
    /* The lease of the second interface is 198.51.100.60, so this host is distant to both and
     * nearer to it. */
    zassert_equal(way_to(ADDRESS(198, 51, 200, 9)), default_iface);
    crux_network_settings_port_dhcp_stop();
    zassert_is_null(net_if_ipv4_router_find_default(NULL, NULL));
}

/* --- the filter, which no test can take out again: the names set the order --- */

static const uint16_t management[] = {443u, 22u};

static uint16_t checksum(const uint8_t *bytes, size_t length, uint32_t sum)
{
    for (size_t at = 0u; at < length; at += 2u) {
        sum += sys_get_be16(&bytes[at]);
    }
    sum = (sum & 0xFFFFu) + (sum >> 16);
    sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

/* A host behind the interface asks for a connection. The options are bytes of the IPv4 header.
 * Gives the packets that the device sent in return, on either interface. */
static int answers_to(struct net_if *iface, uint32_t to, uint16_t port, size_t options)
{
    static uint16_t source_port = 40000u;
    const uint32_t from =
        iface == second_iface() ? ADDRESS(198, 18, 0, 20) : ADDRESS(192, 0, 2, 20);
    uint8_t packet[20 + 8 + 20] = {0};
    const size_t header = 20u + options;
    uint8_t *tcp = &packet[header];
    struct net_pkt *pkt;

    zassert_true(options % 4u == 0u && options <= 8u);
    packet[0] = (uint8_t)(0x40u | (header / 4u));
    sys_put_be16((uint16_t)(header + 20u), &packet[2]);
    packet[8] = 64u;
    packet[9] = 6u;
    sys_put_be32(from, &packet[12]);
    sys_put_be32(to, &packet[16]);
    memset(&packet[20], 1, options); /* no operation */
    sys_put_be16(checksum(packet, header, 0u), &packet[10]);
    sys_put_be16(++source_port, &tcp[0]);
    sys_put_be16(port, &tcp[2]);
    sys_put_be32(1000u, &tcp[4]);
    tcp[12] = 0x50u;
    tcp[13] = 0x02u; /* SYN */
    sys_put_be16(1024u, &tcp[14]);
    sys_put_be16(checksum(tcp, 20u,
                          (from >> 16) + (from & 0xFFFFu) + (to >> 16) + (to & 0xFFFFu) + 6u + 20u),
                 &tcp[16]);

    atomic_set(&dhcp_server_others[0], 0);
    atomic_set(&dhcp_server_others[1], 0);
    pkt = net_pkt_rx_alloc_with_buffer(iface, header + 20u, NET_AF_INET, 0, K_NO_WAIT);
    zassert_not_null(pkt);
    zassert_ok(net_pkt_write(pkt, packet, header + 20u));
    zassert_ok(net_recv_data(iface, pkt));
    k_sleep(K_MSEC(200));
    return (int)(atomic_get(&dhcp_server_others[0]) + atomic_get(&dhcp_server_others[1]));
}

ZTEST(network_second, test_a_connection_is_answered_without_the_filter)
{
    zassert_equal(answers_to(second_iface(), second_static.address, 443u, 0u), 1);
    zassert_equal(answers_to(second_iface(), first_static.address, 443u, 0u), 1,
                  "Zephyr takes a packet for the address of another interface");
}

ZTEST(network_second, test_management_answers_on_the_first_interface_only)
{
    crux_network_second_refuse_tcp(management, ARRAY_SIZE(management));
    for (size_t index = 0u; index < ARRAY_SIZE(management); ++index) {
        const uint16_t port = management[index];

        zassert_equal(answers_to(default_iface, first_static.address, port, 0u), 1, "%u", port);
        zassert_equal(answers_to(second_iface(), second_static.address, port, 0u), 0, "%u", port);
        zassert_equal(answers_to(second_iface(), second_static.address, port, 8u), 0, "%u", port);
        zassert_equal(answers_to(second_iface(), first_static.address, port, 0u), 0, "%u", port);
    }
    /* Every other port of the second interface stays the application's. */
    zassert_equal(answers_to(second_iface(), second_static.address, 502u, 0u), 1);
    zassert_equal(answers_to(second_iface(), second_static.address, 502u, 8u), 1);
}

ZTEST(network_second, test_the_filter_leaves_dhcp_alone)
{
    crux_network_lease_t lease;

    crux_network_second_refuse_tcp(management, ARRAY_SIZE(management)); /* again changes nothing */
    zassert_true(crux_network_second_port_dhcp_start());
    k_sleep(K_SECONDS(FIRST_LEASE_S));
    crux_network_second_port_dhcp_lease(&lease);
    zassert_equal(lease.state, CRUX_NETWORK_LEASE_HELD);
}

ZTEST_SUITE(network_second, NULL, NULL, before, NULL, NULL);
