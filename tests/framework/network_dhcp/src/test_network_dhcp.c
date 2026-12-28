/* SPDX-License-Identifier: Apache-2.0 */
/* The DHCP port of the network settings service (components/network_settings/ports/zephyr) with
 * Zephyr's own DHCPv4 client. The interface is a dummy one: what the client sends goes to a small
 * server (../common/dhcp_server.c), which answers as RFC 2131 says a server does, or stays silent.
 * No address reaches another host. The structure follows Zephyr's own client test
 * (tests/net/dhcpv4/client).
 *
 * The time values are the client's own, and native_sim skips the idle time between them. */
#include <crux/network_settings_apply_port.h>
#include <crux/network_settings_dhcp_port.h>

/* Before net_if.h, which compares its log level with a value of this header. */
#include <zephyr/logging/log.h>

#include <zephyr/kernel.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/ztest.h>

/* After net_if.h, whose type it uses without including it. */
#include <zephyr/net/dhcpv4.h>

#include <string.h>

#include "dhcp_server.h"

#define ADDRESS DHCP_SERVER_IPV4

/* The first DISCOVER goes out at most 10 s after the start (RFC 2131, section 4.4.1), and two
 * DISCOVERs are at most 64 s apart, plus one second of random (section 4.1). */
#define FIRST_LEASE_S 12
#define LATE_SERVER_S 75

#define LEASE_ONE ADDRESS(203, 0, 113, 50)
#define LEASE_TWO ADDRESS(203, 0, 113, 77)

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
    zassert_equal(lease.values.gateway, DHCP_SERVER_ADDRESS);
    zassert_true(lease.remaining_s > 0u && lease.remaining_s <= dhcp_server.lease_s);
    zassert_true(crux_network_settings_port_running(&running));
    zassert_equal(running.address, address);
    zassert_true(on_interface(address));
    zassert_equal(gateway(), DHCP_SERVER_ADDRESS);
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
    dhcp_server.on = true;
    dhcp_server.address = LEASE_ONE;
    dhcp_server.lease_s = 300u;
    dhcp_server.t1_s = 150u;
    dhcp_server.t2_s = 260u;
    k_sleep(K_SECONDS(1));
    atomic_set(&dhcp_server_discovers, 0);
    atomic_set(&dhcp_server_requests, 0);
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

    dhcp_server.on = false;
    zassert_true(crux_network_settings_port_dhcp_start());
    k_sleep(K_MINUTES(10));
    check_no_address(CRUX_NETWORK_LEASE_SEARCHING);
    zassert_true(atomic_get(&dhcp_server_discovers) >= 8, "%ld",
                 atomic_get(&dhcp_server_discovers));
    before_hour = atomic_get(&dhcp_server_discovers);
    k_sleep(K_HOURS(1));
    check_no_address(CRUX_NETWORK_LEASE_SEARCHING);
    zassert_true(atomic_get(&dhcp_server_discovers) - before_hour >= 3600 / LATE_SERVER_S);
}

ZTEST(network_dhcp, test_a_server_that_appears_late_is_found)
{
    dhcp_server.on = false;
    zassert_true(crux_network_settings_port_dhcp_start());
    k_sleep(K_MINUTES(10));
    dhcp_server.on = true;
    zassert_true(wait_for(CRUX_NETWORK_LEASE_HELD, LATE_SERVER_S) <= LATE_SERVER_S);
    check_lease(LEASE_ONE);
}

ZTEST(network_dhcp, test_a_lease_is_renewed)
{
    zassert_true(crux_network_settings_port_dhcp_start());
    (void)wait_for(CRUX_NETWORK_LEASE_HELD, FIRST_LEASE_S);
    atomic_set(&dhcp_server_requests, 0);
    k_sleep(K_SECONDS(100));
    zassert_true(lease_now().remaining_s <= 200u);
    k_sleep(K_SECONDS(60));
    /* T1 has passed: the same address, for a full period from the renewal. */
    zassert_equal(atomic_get(&dhcp_server_requests), 1);
    zassert_true(lease_now().remaining_s > 280u);
    k_sleep(K_HOURS(1));
    check_lease(LEASE_ONE);
}

ZTEST(network_dhcp, test_the_address_goes_when_the_lease_ends)
{
    zassert_true(crux_network_settings_port_dhcp_start());
    (void)wait_for(CRUX_NETWORK_LEASE_HELD, FIRST_LEASE_S);
    dhcp_server.on = false;
    k_sleep(K_SECONDS(270));
    check_lease(LEASE_ONE);
    k_sleep(K_SECONDS(40));
    check_no_address(CRUX_NETWORK_LEASE_SEARCHING);
    zassert_false(on_interface(LEASE_ONE));
    zassert_false(on_interface(defaults.address), "no other address takes its place");
    dhcp_server.on = true;
    zassert_true(wait_for(CRUX_NETWORK_LEASE_HELD, LATE_SERVER_S) <= LATE_SERVER_S);
}

ZTEST(network_dhcp, test_a_changed_address_replaces_the_old_one)
{
    zassert_true(crux_network_settings_port_dhcp_start());
    (void)wait_for(CRUX_NETWORK_LEASE_HELD, FIRST_LEASE_S);
    dhcp_server.address = LEASE_TWO;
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
    dhcp_server.address = LEASE_TWO;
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
    dhcp_server.address = LEASE_TWO;
    net_if_carrier_on(net_if_get_default());
    zassert_true(wait_for(CRUX_NETWORK_LEASE_HELD, 30) <= 30);
    check_lease(LEASE_TWO);
}

ZTEST(network_dhcp, test_a_lease_with_no_end)
{
    dhcp_server.lease_s = UINT32_MAX;
    dhcp_server.t1_s = UINT32_MAX / 2u;
    dhcp_server.t2_s = UINT32_MAX / 8u * 7u;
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
    atomic_set(&dhcp_server_discovers, 0);
    atomic_set(&dhcp_server_requests, 0);
    k_sleep(K_HOURS(1));
    zassert_equal(atomic_get(&dhcp_server_discovers) + atomic_get(&dhcp_server_requests), 0);
    zassert_true(on_interface(defaults.address));
    zassert_false(on_interface(LEASE_ONE));
    zassert_equal(gateway(), defaults.gateway);
}

/* A boot that cannot apply a static address, whatever the client did before. */
ZTEST(network_dhcp, test_a_stop_alone_leaves_a_static_address)
{
    net_dhcpv4_start(net_if_get_default()); /* as Zephyr's network configuration does */
    crux_network_settings_port_dhcp_stop();
    k_sleep(K_MINUTES(5));
    zassert_equal(atomic_get(&dhcp_server_discovers) + atomic_get(&dhcp_server_requests), 0);
    zassert_equal(lease_now().state, CRUX_NETWORK_LEASE_NONE);
    zassert_true(on_interface(defaults.address));
    zassert_equal(gateway(), defaults.gateway);
}

ZTEST_SUITE(network_dhcp, NULL, NULL, before, after, NULL);
