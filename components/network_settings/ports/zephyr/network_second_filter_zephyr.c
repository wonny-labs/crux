/* SPDX-License-Identifier: Apache-2.0 */

/* The filter of the second network interface, <crux/network_settings_second_filter.h>, on Zephyr's
 * packet filter, <zephyr/net/net_pkt_filter.h>. An empty list of rules accepts everything and one
 * without a match drops, so the first rule of a list also needs Zephyr's default rule behind it. */
#include <crux/network_settings_second_filter.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_pkt.h>
#include <zephyr/net/net_pkt_filter.h>
#include <zephyr/sys/slist.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

BUILD_ASSERT(DT_HAS_CHOSEN(crux_network_port2),
             "CONFIG_CRUX_NETWORK_SETTINGS_SECOND needs the chosen node crux,network-port2");

LOG_MODULE_REGISTER(crux_network_filter, LOG_LEVEL_ERR);

static struct {
    const uint16_t *ports;
    size_t count;
} refused;

static bool is_refused(uint16_t port)
{
    for (size_t index = 0u; index < refused.count; ++index) {
        if (refused.ports[index] == port) {
            return true;
        }
    }
    return false;
}

/* Runs with the lock of the rule list held, on the thread that receives. */
static bool to_refused(struct npf_test *test, struct net_pkt *pkt)
{
    struct net_pkt_cursor before;
    uint16_t port = 0u;
    bool read;

    (void)test;
    if (net_pkt_family(pkt) != NET_AF_INET || NET_IPV4_HDR(pkt)->proto != NET_IPPROTO_TCP) {
        return false;
    }
    net_pkt_cursor_backup(pkt, &before);
    net_pkt_cursor_init(pkt);
    read = net_pkt_skip(pkt, (size_t)net_pkt_ip_hdr_len(pkt) + net_pkt_ipv4_opts_len(pkt) +
                                 offsetof(struct net_tcp_hdr, dst_port)) == 0 &&
           net_pkt_read_be16(pkt, &port) == 0;
    net_pkt_cursor_restore(pkt, &before);
    return !read || is_refused(port);
}

static NPF_IFACE_MATCH(on_second, NULL);
static struct {
    struct npf_test test;
} for_refused = {.test = {.fn = to_refused}};
static NPF_RULE(refuse, NET_DROP, on_second, for_refused);

void crux_network_second_refuse_tcp(const uint16_t *ports, size_t count)
{
    static bool installed;

    if (installed) {
        return;
    }
    installed = true;
    refused.ports = ports;
    refused.count = count;
    on_second.iface = net_if_lookup_by_dev(DEVICE_DT_GET(DT_CHOSEN(crux_network_port2)));
    if (on_second.iface == NULL) {
        LOG_ERR("the chosen node crux,network-port2 has no network interface: nothing is filtered");
    }
    if (sys_slist_is_empty(&npf_local_in_recv_rules.rule_head)) {
        npf_insert_local_in_recv_rule(&npf_default_ok);
    }
    npf_insert_local_in_recv_rule(&refuse);
}
