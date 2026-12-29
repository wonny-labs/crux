/* SPDX-License-Identifier: Apache-2.0 */

/* The framework on native_sim with DHCP as a choice, whose credential store cannot start: Crux's
 * credential store start is wrapped to answer CRUX_CREDENTIAL_ERR_UNUSABLE, so the core part of
 * Access fails and no saved network settings are read. Zephyr's network configuration starts its
 * DHCP client before main(), and the server at the other end of the interface answers
 * (tests/framework/common/dhcp_server.c). A client that still ran would replace the static default
 * address with its lease within 10 s (RFC 2131, section 4.4.1).
 *
 * What this scenario cannot show: a damaged store on a medium (the wrap stands in for it), or a
 * real server. */

#include <crux/credential_store.h>
#include <crux/framework.h>
/* Before net_if.h, which compares its log level with a value of this header. */
#include <zephyr/logging/log.h>

#include <zephyr/kernel.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "dhcp_server.h"
#include "scenario.h"

#define DEFAULT_ADDRESS DHCP_SERVER_IPV4(192, 0, 2, 1)
#define LEASE_WAIT_S 30

static unsigned store_starts;

// NOLINTBEGIN(bugprone-reserved-identifier): the name that GNU ld's --wrap gives.
crux_credential_result_t __wrap_crux_credential_start(crux_file_root_t slot_a,
                                                      crux_file_root_t slot_b);

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the wrapped function's signature.
crux_credential_result_t __wrap_crux_credential_start(crux_file_root_t slot_a,
                                                      crux_file_root_t slot_b)
{
    (void)slot_a;
    (void)slot_b;
    store_starts++;
    return CRUX_CREDENTIAL_ERR_UNUSABLE;
}
// NOLINTEND(bugprone-reserved-identifier)

static bool interface_has(uint32_t host_order)
{
    struct net_in_addr address = {.s_addr = net_htonl(host_order)};
    struct net_if_addr *found = net_if_ipv4_addr_lookup_by_iface(net_if_get_default(), &address);

    return found != NULL && found->is_added;
}

int main(void)
{
    char text[160];

    scenario_forward_log();
    if (crux_framework_start(NULL) != CRUX_FRAMEWORK_OK || store_starts != 1u) {
        scenario_say("network scenario FAILED: the start, or the store that cannot start");
        return 0;
    }
    atomic_set(&dhcp_server_discovers, 0);
    atomic_set(&dhcp_server_requests, 0);
    k_sleep(K_SECONDS(LEASE_WAIT_S));

    const long asked =
        (long)(atomic_get(&dhcp_server_discovers) + atomic_get(&dhcp_server_requests));
    const bool kept = interface_has(DEFAULT_ADDRESS);
    const bool leased = interface_has(dhcp_server.address);

    if (kept && !leased && asked == 0) {
        scenario_say("network scenario: the default address stays, and the client asks nobody");
    } else {
        (void)snprintf(text, sizeof text,
                       "network scenario FAILED: default address %s, leased address %s, "
                       "%ld messages to the server",
                       kept ? "kept" : "gone", leased ? "taken" : "not taken", asked);
        scenario_say(text);
    }
    for (;;) {
        k_sleep(K_FOREVER);
    }
    return 0;
}
