/* SPDX-License-Identifier: Apache-2.0 */
/* The apply port of <crux/network_settings_apply_port.h> on Zephyr's default interface, which
 * CONFIG_CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR builds. It uses the public IPv4 calls and structures
 * of <zephyr/net/net_if.h> only, and no Crux header names a Zephyr type.
 *
 * apply makes the settings the only IPv4 configuration of the interface. It stops DHCPv4 when the
 * image has it, clears the gateway, removes every IPv4 address, adds the address as a manual
 * address with no lifetime, sets its netmask and checks it, and sets the gateway. The service
 * calls it only at boot, and the composition calls the boot before anything opens a connection.
 * When the add or the netmask fails, apply returns false and leaves DHCPv4 stopped, the gateway
 * cleared and no IPv4 address offered for new connections, so the boot's fallback starts from that
 * state. With no default interface it changes nothing. When an address is still offered after the
 * removal, which needs other code adding addresses at the same time, it returns false and that
 * address stays. An address that a connection holds keeps its slot until the holder lets go, so
 * both of the boot's calls can fail.
 *
 * running reports, from one pass over the interface with its lock held, the first preferred
 * address, a link-local one only when there is no other, its netmask as a prefix length, and the
 * gateway. An address under conflict detection (CONFIG_NET_IPV4_ACD) is not preferred yet, so it
 * reads as no running values until the check ends. */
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

/* An address that the interface offers for new connections. One that was removed while a
 * connection still holds it is no longer added, and Zephyr frees it when the last holder lets
 * go. */
static bool offered(const struct net_if_addr *if_addr)
{
    return if_addr->is_added && if_addr->address.family == NET_AF_INET;
}

/* The netmask and gateway of the slot that holds if_addr. Called from net_if_ipv4_addr_foreach,
 * which holds the interface lock, so the values belong to the same state as the address. */
/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the netmask, then the gateway, as set. */
static bool slot_config(struct net_if *iface, const struct net_if_addr *if_addr,
                        struct net_in_addr *netmask, struct net_in_addr *gateway)
{
    struct net_if_ipv4 *ipv4 = NULL;

    if (net_if_config_ipv4_get(iface, &ipv4) < 0 || ipv4 == NULL) {
        return false;
    }
    for (size_t i = 0u; i < sizeof(ipv4->unicast) / sizeof(ipv4->unicast[0]); ++i) {
        if (&ipv4->unicast[i].ipv4 == if_addr) {
            *netmask = ipv4->unicast[i].netmask;
            *gateway = ipv4->gw;
            return true;
        }
    }
    return false;
}

struct offered_list {
    struct net_in_addr addresses[CONFIG_NET_IF_UNICAST_IPV4_ADDR_COUNT];
    size_t count;
};

static void list_offered(struct net_if *iface, struct net_if_addr *if_addr, void *user_data)
{
    struct offered_list *list = user_data;

    (void)iface;
    if (offered(if_addr) && list->count < CONFIG_NET_IF_UNICAST_IPV4_ADDR_COUNT) {
        list->addresses[list->count++] = if_addr->address.in_addr;
    }
}

/* Removes every offered address, link-local ones too. net_if_ipv4_addr_rm returns false for an
 * address that a connection still holds, but it has then stopped offering it, so the result that
 * counts is the second list. */
static bool remove_addresses(struct net_if *iface)
{
    struct offered_list list = {0};

    net_if_ipv4_addr_foreach(iface, list_offered, &list);
    for (size_t i = 0u; i < list.count; ++i) {
        (void)net_if_ipv4_addr_rm(iface, &list.addresses[i]);
    }
    list.count = 0u;
    net_if_ipv4_addr_foreach(iface, list_offered, &list);
    return list.count == 0u;
}

struct exact_view {
    struct net_in_addr address;
    bool found;
    struct net_in_addr netmask;
    struct net_in_addr gateway;
};

static void find_exact(struct net_if *iface, struct net_if_addr *if_addr, void *user_data)
{
    struct exact_view *view = user_data;

    if (!view->found && offered(if_addr) &&
        if_addr->address.in_addr.s_addr == view->address.s_addr) {
        view->found = slot_config(iface, if_addr, &view->netmask, &view->gateway);
    }
}

bool crux_network_settings_port_apply(const crux_network_settings_t *settings)
{
    struct net_if *iface = net_if_get_default();
    struct net_in_addr none = to_zephyr(0u);
    struct net_in_addr netmask;
    struct net_in_addr gateway;
    struct exact_view view = {0};

    if (settings == NULL || iface == NULL) {
        return false;
    }
#if defined(CONFIG_NET_DHCPV4)
    net_dhcpv4_stop(iface);
#endif
    net_if_ipv4_set_gw(iface, &none);
    if (!remove_addresses(iface)) {
        return false;
    }
    view.address = to_zephyr(settings->address);
    netmask = to_zephyr(netmask_of(settings->prefix_length));
    gateway = to_zephyr(settings->has_gateway ? settings->gateway : 0u);
    if (net_if_ipv4_addr_add(iface, &view.address, NET_ADDR_MANUAL, 0u) == NULL) {
        return false;
    }
    /* Zephyr sets the netmask of the first address in the same subnet, which can be an address
     * that a connection still holds, so the result is read back from the new address itself. */
    (void)net_if_ipv4_set_netmask_by_addr(iface, &view.address, &netmask);
    net_if_ipv4_addr_foreach(iface, find_exact, &view);
    if (!view.found || view.netmask.s_addr != netmask.s_addr) {
        (void)remove_addresses(iface);
        return false;
    }
    net_if_ipv4_set_gw(iface, &gateway);
    return true;
}

struct running_view {
    bool found;
    bool link_local;
    struct net_in_addr address;
    struct net_in_addr netmask;
    struct net_in_addr gateway;
};

static void find_running(struct net_if *iface, struct net_if_addr *if_addr, void *user_data)
{
    struct running_view *view = user_data;
    struct running_view next = {0};
    bool link_local;

    if (!offered(if_addr) || if_addr->addr_state != NET_ADDR_PREFERRED) {
        return;
    }
    link_local = net_ipv4_is_ll_addr(&if_addr->address.in_addr);
    if (view->found && (link_local || !view->link_local)) {
        return;
    }
    if (!slot_config(iface, if_addr, &next.netmask, &next.gateway)) {
        return;
    }
    next.found = true;
    next.link_local = link_local;
    next.address = if_addr->address.in_addr;
    *view = next;
}

bool crux_network_settings_port_running(crux_network_settings_t *settings)
{
    struct net_if *iface = net_if_get_default();
    struct running_view view = {0};
    uint32_t prefix_length = 0u;

    if (settings == NULL || iface == NULL) {
        return false;
    }
    net_if_ipv4_addr_foreach(iface, find_running, &view);
    if (!view.found || !prefix_of(from_zephyr(&view.netmask), &prefix_length)) {
        return false;
    }
    settings->address = from_zephyr(&view.address);
    settings->prefix_length = prefix_length;
    settings->gateway = from_zephyr(&view.gateway);
    settings->has_gateway = settings->gateway != 0u;
    return true;
}
