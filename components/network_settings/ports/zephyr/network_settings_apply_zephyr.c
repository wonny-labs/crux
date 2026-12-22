/* SPDX-License-Identifier: Apache-2.0 */
/* The apply port of <crux/network_settings_apply_port.h> on Zephyr's default interface, which
 * CONFIG_CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR builds. It uses the public IPv4 calls of
 * <zephyr/net/net_if.h> only, and no Crux header names a Zephyr type.
 *
 * apply makes the settings the only IPv4 configuration of the interface: it stops DHCPv4 when the
 * image has it, removes every IPv4 address that is not link-local, adds the address as a manual
 * address with no lifetime, sets its netmask and sets the gateway, or clears it. The service calls
 * it only at boot, before any management channel starts, so no session is connected yet.
 *
 * running reports the first preferred address that is not link-local, its netmask as a prefix
 * length, and the gateway. An address under conflict detection (CONFIG_NET_IPV4_ACD) is not
 * preferred yet, so it reads as no running values until the check ends. */
#include <crux/network_settings_apply_port.h>

#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#if defined(CONFIG_NET_DHCPV4)
#include <zephyr/net/dhcpv4.h>
#endif

#include <stddef.h>
#include <stdint.h>

static struct net_in_addr to_zephyr(uint32_t host_order)
{
    struct net_in_addr address;

    address.s_addr = net_htonl(host_order);
    return address;
}

static uint32_t from_zephyr(const struct net_in_addr *address)
{
    return net_ntohl(address->s_addr);
}

static uint32_t netmask_of(uint32_t prefix_length)
{
    if (prefix_length == 0u) {
        return 0u;
    }
    return prefix_length >= 32u ? UINT32_MAX : UINT32_MAX << (32u - prefix_length);
}

/* The prefix length of a contiguous netmask. */
static bool prefix_of(uint32_t netmask, uint32_t *prefix_length)
{
    uint32_t host = ~netmask;
    uint32_t count = 0u;

    if ((host & (host + 1u)) != 0u) {
        return false;
    }
    while (count < 32u && (netmask & (UINT32_C(0x80000000) >> count)) != 0u) {
        ++count;
    }
    *prefix_length = count;
    return true;
}

/* Every address but a link-local one, whatever its state. An address that something else still
 * holds a reference to is not removed, and then the interface is not the settings' alone. */
static bool remove_addresses(struct net_if *iface)
{
    for (int attempt = 0; attempt < CONFIG_NET_IF_UNICAST_IPV4_ADDR_COUNT; ++attempt) {
        struct net_in_addr *found = net_if_ipv4_get_global_addr(iface, NET_ADDR_ANY_STATE);
        struct net_in_addr address;

        if (found == NULL) {
            return true;
        }
        address = *found;
        if (!net_if_ipv4_addr_rm(iface, &address)) {
            return false;
        }
    }
    return net_if_ipv4_get_global_addr(iface, NET_ADDR_ANY_STATE) == NULL;
}

bool crux_network_settings_port_apply(const crux_network_settings_t *settings)
{
    struct net_if *iface = net_if_get_default();
    struct net_in_addr address;
    struct net_in_addr netmask;
    struct net_in_addr gateway;

    if (settings == NULL || iface == NULL) {
        return false;
    }
#if defined(CONFIG_NET_DHCPV4)
    net_dhcpv4_stop(iface);
#endif
    if (!remove_addresses(iface)) {
        return false;
    }
    address = to_zephyr(settings->address);
    netmask = to_zephyr(netmask_of(settings->prefix_length));
    gateway = to_zephyr(settings->has_gateway ? settings->gateway : 0u);
    if (net_if_ipv4_addr_add(iface, &address, NET_ADDR_MANUAL, 0u) == NULL) {
        return false;
    }
    if (!net_if_ipv4_set_netmask_by_addr(iface, &address, &netmask)) {
        (void)net_if_ipv4_addr_rm(iface, &address);
        return false;
    }
    net_if_ipv4_set_gw(iface, &gateway);
    return true;
}

bool crux_network_settings_port_running(crux_network_settings_t *settings)
{
    struct net_if *iface = net_if_get_default();
    struct net_in_addr *found;
    struct net_in_addr address;
    struct net_in_addr netmask;
    struct net_in_addr gateway;
    uint32_t prefix_length = 0u;

    if (settings == NULL || iface == NULL) {
        return false;
    }
    /* The call returns a pointer into the interface after it unlocks it, so it is copied at once.
     * An address removed in between reads as it was, which a later call corrects. */
    found = net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED);
    if (found == NULL) {
        return false;
    }
    address = *found;
    netmask = net_if_ipv4_get_netmask_by_addr(iface, &address);
    if (!prefix_of(from_zephyr(&netmask), &prefix_length)) {
        return false;
    }
    gateway = net_if_ipv4_get_gw(iface);
    settings->address = from_zephyr(&address);
    settings->prefix_length = prefix_length;
    settings->gateway = from_zephyr(&gateway);
    settings->has_gateway = settings->gateway != 0u;
    return true;
}
