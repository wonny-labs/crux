/* SPDX-License-Identifier: Apache-2.0 */
/* The Zephyr apply port of the network settings service on native_sim, on the loopback interface,
 * which is the image's default and only interface. The boot of the service calls apply once with
 * the values it decided, so a boot after a `network set` is apply with the saved set: these cases
 * call the port as the boot does and read the interface through Zephyr's own calls.
 *
 * The failure cases make Zephyr refuse a step for real: they hold a reference to an address, as an
 * open connection does, so that removing it leaves its slot in use. net_if_addr_ref() is internal
 * to Zephyr and is used here only to stand in for that connection. */
#include <crux/network_settings_apply_port.h>

/* Before net_if.h, which compares the log level of net_if with LOG_LEVEL_DBG and does not include
 * its definition. Without it, both are 0 in an image without logging, and net_if_addr_ref() names a
 * function that only a debug build has. */
#include <zephyr/logging/log.h>

#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/ztest.h>

#define ADDRESS(a, b, c, d)                                                                        \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

static struct net_in_addr zephyr_address(uint32_t host_order)
{
    struct net_in_addr address;

    address.s_addr = net_htonl(host_order);
    return address;
}

/* The interface offers the address for new connections. */
static bool on_interface(uint32_t host_order)
{
    struct net_in_addr address = zephyr_address(host_order);
    struct net_if_addr *found = net_if_ipv4_addr_lookup_by_iface(net_if_get_default(), &address);

    return found != NULL && found->is_added;
}

static uint32_t netmask_of(uint32_t host_order)
{
    struct net_in_addr address = zephyr_address(host_order);
    struct net_in_addr netmask = net_if_ipv4_get_netmask_by_addr(net_if_get_default(), &address);

    return net_ntohl(netmask.s_addr);
}

static uint32_t gateway(void)
{
    struct net_in_addr address = net_if_ipv4_get_gw(net_if_get_default());

    return net_ntohl(address.s_addr);
}

static struct net_in_addr held[CONFIG_NET_IF_UNICAST_IPV4_ADDR_COUNT];
static size_t held_count;

/* A second holder of the address, as a connection that uses it. */
static void hold(uint32_t host_order)
{
    zassert_true(held_count < ARRAY_SIZE(held));
    held[held_count] = zephyr_address(host_order);
    zassert_not_null(net_if_addr_ref(net_if_get_default(), NET_AF_INET, &held[held_count]));
    ++held_count;
}

static void release_all(void *fixture)
{
    (void)fixture;
    while (held_count > 0u) {
        --held_count;
        (void)net_if_addr_unref(net_if_get_default(), NET_AF_INET, &held[held_count], NULL);
    }
}

static const crux_network_settings_t defaults = {ADDRESS(192, 0, 2, 10), 24u, true,
                                                 ADDRESS(192, 0, 2, 1)};
static const crux_network_settings_t saved = {ADDRESS(198, 51, 100, 20), 28u, false, 0u};

static void check_running(const crux_network_settings_t *expected)
{
    crux_network_settings_t running = {0};

    zassert_true(crux_network_settings_port_running(&running));
    zassert_equal(running.address, expected->address);
    zassert_equal(running.prefix_length, expected->prefix_length);
    zassert_equal(running.has_gateway, expected->has_gateway);
    if (expected->has_gateway) {
        zassert_equal(running.gateway, expected->gateway);
    }
}

/* What apply leaves when it fails: no address offered, no gateway, no running values. */
static void check_nothing_applied(void)
{
    crux_network_settings_t running = {0};

    zassert_false(crux_network_settings_port_running(&running));
    zassert_equal(gateway(), 0u);
}

ZTEST(network_settings_apply_zephyr, test_boot_applies_the_defaults)
{
    zassert_not_null(net_if_get_default());
    zassert_true(crux_network_settings_port_apply(&defaults));
    zassert_true(on_interface(defaults.address));
    /* The image's own address is gone: the settings are the interface's only IPv4 address. */
    zassert_false(on_interface(ADDRESS(127, 0, 0, 1)));
    zassert_equal(netmask_of(defaults.address), ADDRESS(255, 255, 255, 0));
    zassert_equal(gateway(), defaults.gateway);
    check_running(&defaults);
}

ZTEST(network_settings_apply_zephyr, test_the_boot_after_a_set_applies_the_saved_set)
{
    /* The boot before the set. A set itself does not call the port. */
    zassert_true(crux_network_settings_port_apply(&defaults));
    zassert_true(on_interface(defaults.address));
    /* The restart: the boot applies the saved set in place of the defaults. */
    zassert_true(crux_network_settings_port_apply(&saved));
    zassert_true(on_interface(saved.address));
    zassert_false(on_interface(defaults.address));
    zassert_equal(netmask_of(saved.address), ADDRESS(255, 255, 255, 240));
    zassert_equal(gateway(), 0u, "a set with no gateway clears the old one");
    check_running(&saved);
}

ZTEST(network_settings_apply_zephyr, test_applying_the_same_set_twice_keeps_one_address)
{
    zassert_true(crux_network_settings_port_apply(&saved));
    zassert_true(crux_network_settings_port_apply(&saved));
    zassert_true(on_interface(saved.address));
    check_running(&saved);
}

ZTEST(network_settings_apply_zephyr, test_a_saved_link_local_address_reads_back)
{
    static const crux_network_settings_t link_local = {ADDRESS(169, 254, 1, 1), 16u, false, 0u};
    static const crux_network_settings_t other = {ADDRESS(169, 254, 7, 7), 16u, false, 0u};

    zassert_true(crux_network_settings_port_apply(&link_local));
    check_running(&link_local);
    /* A second link-local set replaces the first and does not sit beside it. */
    zassert_true(crux_network_settings_port_apply(&other));
    zassert_false(on_interface(link_local.address));
    check_running(&other);
}

ZTEST(network_settings_apply_zephyr, test_a_failed_add_leaves_nothing_and_the_fallback_applies)
{
    struct net_in_addr extra = zephyr_address(ADDRESS(203, 0, 113, 5));

    /* Both slots stay in use after their removal, because connections hold them. */
    zassert_true(crux_network_settings_port_apply(&defaults));
    hold(defaults.address);
    zassert_not_null(net_if_ipv4_addr_add(net_if_get_default(), &extra, NET_ADDR_MANUAL, 0u));
    hold(ADDRESS(203, 0, 113, 5));

    zassert_false(crux_network_settings_port_apply(&saved));
    zassert_false(on_interface(saved.address));
    zassert_false(on_interface(defaults.address), "a held address is no longer offered");
    check_nothing_applied();

    /* The boot's fallback, once the holders let go. */
    release_all(NULL);
    zassert_true(crux_network_settings_port_apply(&defaults));
    check_running(&defaults);
}

ZTEST(network_settings_apply_zephyr, test_a_netmask_set_elsewhere_fails_and_the_fallback_applies)
{
    static const crux_network_settings_t same_subnet = {ADDRESS(192, 0, 2, 20), 28u, false, 0u};

    /* The held defaults stay in the first slot, in the same subnet as the new address, so Zephyr
     * gives the new netmask to them and the new address keeps the default one. */
    zassert_true(crux_network_settings_port_apply(&defaults));
    hold(defaults.address);

    zassert_false(crux_network_settings_port_apply(&same_subnet));
    zassert_false(on_interface(same_subnet.address), "the new address is removed again");
    check_nothing_applied();

    /* The boot's fallback while the defaults are still held. The add finds the held slot and offers
     * it again, so the netmask goes to the address that apply checks, and the fallback succeeds
     * although a holder remains. */
    zassert_true(crux_network_settings_port_apply(&defaults));
    zassert_true(on_interface(defaults.address));
    zassert_false(on_interface(same_subnet.address));
    zassert_equal(netmask_of(defaults.address), ADDRESS(255, 255, 255, 0));
    zassert_equal(gateway(), defaults.gateway);
    check_running(&defaults);

    /* Once the holder lets go, the fallback still applies. */
    release_all(NULL);
    zassert_true(crux_network_settings_port_apply(&defaults));
    check_running(&defaults);
}

ZTEST(network_settings_apply_zephyr, test_no_address_means_no_running_values)
{
    struct net_in_addr address = zephyr_address(saved.address);
    crux_network_settings_t running = {0};

    zassert_true(crux_network_settings_port_apply(&saved));
    zassert_true(net_if_ipv4_addr_rm(net_if_get_default(), &address));
    zassert_false(crux_network_settings_port_running(&running));
}

ZTEST(network_settings_apply_zephyr, test_missing_settings_are_refused)
{
    zassert_false(crux_network_settings_port_apply(NULL));
    zassert_false(crux_network_settings_port_running(NULL));
}

ZTEST_SUITE(network_settings_apply_zephyr, NULL, NULL, NULL, release_all, NULL);
