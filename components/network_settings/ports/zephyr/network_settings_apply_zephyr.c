/* SPDX-License-Identifier: Apache-2.0 */
/* The apply port of <crux/network_settings_apply_port.h> on Zephyr's default interface, which
 * CONFIG_CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR builds, and with CONFIG_CRUX_NETWORK_SETTINGS_DHCP the
 * DHCP port of <crux/network_settings_dhcp_port.h> on the same interface. It uses the public IPv4
 * calls and structures of <zephyr/net/net_if.h> and <zephyr/net/dhcpv4.h> only, and no Crux header
 * names a Zephyr type.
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
 * reads as no running values until the check ends.
 *
 * dhcp_start clears the gateway and removes every IPv4 address, as apply does, and starts Zephyr's
 * DHCPv4 client, which sends its first message 1 to 10 s later. The gateway is cleared first
 * because the client puts the earlier one back when a lease ends. dhcp_lease reads the client's
 * state from the interface, as Zephyr's own shell does: Zephyr has no call for it.
 *
 * With CONFIG_CRUX_NETWORK_SETTINGS_SECOND it does the same for a second interface, the one of the
 * chosen node crux,network-port2 (<crux/network_settings_second_port.h>). That interface never
 * keeps a gateway. The gateway of the first interface is then also registered as Zephyr's default
 * router, because Zephyr picks the interface for a host outside both networks by its routers, and
 * without one by the address with the most leading bits in common. If the second interface is also
 * Zephyr's default interface, the first one has none: its functions then return false, so that the
 * two never set the same interface. */
#include <crux/network_settings_apply_port.h>
#if defined(CRUX_NETWORK_SETTINGS_DHCP)
#include <crux/network_settings_dhcp_port.h>
#endif

#if defined(CRUX_NETWORK_SETTINGS_SECOND)
#include <crux/network_settings_second_port.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/logging/log.h>
#endif

#include <zephyr/kernel.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#if defined(CONFIG_NET_DHCPV4)
#include <zephyr/net/dhcpv4.h>
#endif

#include <stddef.h>
#include <stdint.h>

#if defined(CRUX_NETWORK_SETTINGS_SECOND)
BUILD_ASSERT(DT_HAS_CHOSEN(crux_network_port2),
             "CONFIG_CRUX_NETWORK_SETTINGS_SECOND needs the chosen node crux,network-port2");

LOG_MODULE_REGISTER(crux_network_apply, LOG_LEVEL_ERR);

static struct net_if *second_interface(void)
{
    return net_if_lookup_by_dev(DEVICE_DT_GET(DT_CHOSEN(crux_network_port2)));
}

static struct net_if *first_interface(void)
{
    struct net_if *iface = net_if_get_default();

    return iface == second_interface() ? NULL : iface;
}
#else
static struct net_if *first_interface(void)
{
    return net_if_get_default();
}
#endif

#if defined(CRUX_NETWORK_SETTINGS_SECOND)
static K_MUTEX_DEFINE(router_lock);

/* Makes the gateway of the first interface Zephyr's default router. Zephyr's DHCP client sets the
 * gateway alone, so the calls that read a lease come here too, on any thread. */
static void follow_gateway(void)
{
    static bool reported;
    struct net_if *iface = first_interface();
    struct net_if_router *router;
    struct net_in_addr gateway;

    if (iface == NULL) {
        return;
    }
    (void)k_mutex_lock(&router_lock, K_FOREVER);
    gateway = net_if_ipv4_get_gw(iface);
    router = net_if_ipv4_router_find_default(iface, NULL);
    if (router != NULL && net_if_router_ipv4(router)->s_addr != gateway.s_addr) {
        (void)net_if_ipv4_router_rm(router);
        router = NULL;
    }
    if (router == NULL && gateway.s_addr != 0u &&
        net_if_ipv4_router_add(iface, &gateway, true, 0u) == NULL && !reported) {
        reported = true;
        LOG_ERR("no place for the default router: see CONFIG_NET_MAX_ROUTERS");
    }
    (void)k_mutex_unlock(&router_lock);
}
#else
static void follow_gateway(void)
{
}
#endif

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

static bool apply_to(struct net_if *iface, const crux_network_settings_t *settings)
{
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

bool crux_network_settings_port_apply(const crux_network_settings_t *settings)
{
    bool applied = apply_to(first_interface(), settings);

    follow_gateway();
    return applied;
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

static bool running_on(struct net_if *iface, crux_network_settings_t *settings)
{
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

bool crux_network_settings_port_running(crux_network_settings_t *settings)
{
    follow_gateway();
    return running_on(first_interface(), settings);
}

#if defined(CRUX_NETWORK_SETTINGS_DHCP)

#define LEASE_READS 3

static bool start_client(struct net_if *iface)
{
    struct net_in_addr none = to_zephyr(0u);

    if (iface == NULL) {
        return false;
    }
    /* The network configuration of the image may have started the client already. */
    net_dhcpv4_stop(iface);
    net_if_ipv4_set_gw(iface, &none);
    if (!remove_addresses(iface)) {
        return false;
    }
    net_dhcpv4_start(iface);
    /* The call has no result. It leaves the client disabled when the interface has no IPv4. */
    return iface->config.dhcpv4.state != NET_DHCPV4_DISABLED;
}

static void stop_client(struct net_if *iface)
{
    if (iface != NULL) {
        net_dhcpv4_stop(iface);
    }
}

bool crux_network_settings_port_dhcp_start(void)
{
    bool started = start_client(first_interface());

    follow_gateway();
    return started;
}

void crux_network_settings_port_dhcp_stop(void)
{
    stop_client(first_interface());
    follow_gateway();
}

/* What the client wrote about its lease. Its lock is private to Zephyr. */
struct client_view {
    enum net_dhcpv4_state state;
    int64_t since_ms;
    uint32_t lease_s;
};

static struct client_view client_of(const struct net_if *iface)
{
    const struct net_if_dhcpv4 *client = &iface->config.dhcpv4;
    struct client_view view = {client->state, client->timer_start, client->lease_time};

    return view;
}

static bool same_client(const struct client_view *left, const struct client_view *right)
{
    return left->state == right->state && left->since_ms == right->since_ms &&
           left->lease_s == right->lease_s;
}

static bool client_holds(const struct client_view *client)
{
    return client->state == NET_DHCPV4_BOUND || client->state == NET_DHCPV4_RENEWING ||
           client->state == NET_DHCPV4_REBINDING;
}

static uint32_t remaining_of(const struct client_view *client)
{
    int64_t left_ms;

    if (client->lease_s == UINT32_MAX) {
        return CRUX_NETWORK_LEASE_NO_END; /* RFC 2131, section 3.3 */
    }
    left_ms = client->since_ms + ((int64_t)client->lease_s * 1000) - k_uptime_get();
    if (left_ms <= 0) {
        return 0u;
    }
    left_ms = (left_ms + 999) / 1000;
    return left_ms > (int64_t)client->lease_s ? client->lease_s : (uint32_t)left_ms;
}

/* True when the interface has an address whose netmask has no prefix length. Only an image with a
 * second interface compares networks and refuses such a lease. */
static bool without_prefix(struct net_if *iface, crux_network_settings_t *values)
{
#if defined(CRUX_NETWORK_SETTINGS_SECOND)
    struct running_view view = {0};
    uint32_t prefix_length;

    net_if_ipv4_addr_foreach(iface, find_running, &view);
    if (view.found && !prefix_of(from_zephyr(&view.netmask), &prefix_length)) {
        *values = (crux_network_settings_t){.address = from_zephyr(&view.address)};
        return true;
    }
#else
    ARG_UNUSED(iface);
    ARG_UNUSED(values);
#endif
    return false;
}

static void lease_on(struct net_if *iface, crux_network_lease_t *lease)
{
    const crux_network_lease_t none = {0};
    struct client_view client;
    struct client_view again;
    bool has_values;

    if (lease == NULL) {
        return;
    }
    *lease = none;
    if (iface == NULL || iface->config.dhcpv4.state == NET_DHCPV4_DISABLED) {
        return;
    }
    if (!net_if_is_up(iface)) {
        lease->state = CRUX_NETWORK_LEASE_LINK_DOWN;
        return;
    }
    /* The client can change its lease between these reads, so they count when two agree. */
    again = client_of(iface);
    for (int reads = 0; reads < LEASE_READS; ++reads) {
        client = again;
        has_values = running_on(iface, &lease->values) || without_prefix(iface, &lease->values);
        again = client_of(iface);
        if (same_client(&client, &again)) {
            if (client_holds(&client) && has_values) {
                lease->state = CRUX_NETWORK_LEASE_HELD;
                lease->remaining_s = remaining_of(&client);
                return;
            }
            break;
        }
    }
    *lease = none;
    lease->state = CRUX_NETWORK_LEASE_SEARCHING;
}

void crux_network_settings_port_dhcp_lease(crux_network_lease_t *lease)
{
    follow_gateway();
    lease_on(first_interface(), lease);
}

#endif

#if defined(CRUX_NETWORK_SETTINGS_SECOND)

bool crux_network_second_port_apply(const crux_network_settings_t *settings)
{
    return apply_to(second_interface(), settings);
}

/* A lease may have brought a router, which Zephyr's client sets as the gateway. */
static void drop_gateway(void)
{
    struct net_if *iface = second_interface();
    struct net_in_addr none = to_zephyr(0u);

    if (iface != NULL && net_if_ipv4_get_gw(iface).s_addr != 0u) {
        net_if_ipv4_set_gw(iface, &none);
    }
}

bool crux_network_second_port_running(crux_network_settings_t *settings)
{
    drop_gateway();
    return running_on(second_interface(), settings);
}

#if defined(CRUX_NETWORK_SETTINGS_DHCP)

bool crux_network_second_port_dhcp_start(void)
{
    return start_client(second_interface());
}

void crux_network_second_port_dhcp_stop(void)
{
    stop_client(second_interface());
}

void crux_network_second_port_dhcp_lease(crux_network_lease_t *lease)
{
    drop_gateway();
    lease_on(second_interface(), lease);
}

#endif
#endif
