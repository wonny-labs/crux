/* SPDX-License-Identifier: Apache-2.0 */
/* The Zephyr apply port of the network settings service on native_sim, on the loopback interface,
 * which is the image's default and only interface. The boot of the service calls apply once with
 * the values it decided, so a boot after a `network set` is apply with the saved set: these cases
 * call the port as the boot does and read the interface through Zephyr's own calls. */
#include <crux/network_settings_apply_port.h>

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

static bool on_interface(uint32_t host_order)
{
    struct net_in_addr address = zephyr_address(host_order);

    return net_if_ipv4_addr_lookup_by_iface(net_if_get_default(), &address) != NULL;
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

static const crux_network_settings_t defaults = {ADDRESS(192, 0, 2, 10), 24u, true,
                                                 ADDRESS(192, 0, 2, 1)};
static const crux_network_settings_t saved = {ADDRESS(198, 51, 100, 20), 28u, false, 0u};

ZTEST(network_settings_apply_zephyr, test_boot_applies_the_defaults)
{
    crux_network_settings_t running = {0};

    zassert_not_null(net_if_get_default());
    zassert_true(crux_network_settings_port_apply(&defaults));
    zassert_true(on_interface(defaults.address));
    /* The image's own address is gone: the settings are the interface's only IPv4 address. */
    zassert_false(on_interface(ADDRESS(127, 0, 0, 1)));
    zassert_equal(netmask_of(defaults.address), ADDRESS(255, 255, 255, 0));
    zassert_equal(gateway(), defaults.gateway);
    zassert_true(crux_network_settings_port_running(&running));
    zassert_equal(running.address, defaults.address);
    zassert_equal(running.prefix_length, 24u);
    zassert_true(running.has_gateway);
    zassert_equal(running.gateway, defaults.gateway);
}

ZTEST(network_settings_apply_zephyr, test_the_boot_after_a_set_applies_the_saved_set)
{
    crux_network_settings_t running = {0};

    /* The boot before the set. A set itself does not call the port. */
    zassert_true(crux_network_settings_port_apply(&defaults));
    zassert_true(on_interface(defaults.address));
    /* The restart: the boot applies the saved set in place of the defaults. */
    zassert_true(crux_network_settings_port_apply(&saved));
    zassert_true(on_interface(saved.address));
    zassert_false(on_interface(defaults.address));
    zassert_equal(netmask_of(saved.address), ADDRESS(255, 255, 255, 240));
    zassert_equal(gateway(), 0u, "a set with no gateway clears the old one");
    zassert_true(crux_network_settings_port_running(&running));
    zassert_equal(running.address, saved.address);
    zassert_equal(running.prefix_length, 28u);
    zassert_false(running.has_gateway);
}

ZTEST(network_settings_apply_zephyr, test_applying_the_same_set_twice_keeps_one_address)
{
    crux_network_settings_t running = {0};

    zassert_true(crux_network_settings_port_apply(&saved));
    zassert_true(crux_network_settings_port_apply(&saved));
    zassert_true(on_interface(saved.address));
    zassert_true(crux_network_settings_port_running(&running));
    zassert_equal(running.address, saved.address);
    zassert_equal(running.prefix_length, 28u);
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

ZTEST_SUITE(network_settings_apply_zephyr, NULL, NULL, NULL, NULL, NULL);
