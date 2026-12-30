/* SPDX-License-Identifier: Apache-2.0 */
/* The fake port of the second interface. See net_test.h. */
#include "net_test.h"

#include <crux/network_settings_second_port.h>

net_second_port_t net_second_port;
const crux_network_settings_t *net_second_leased;

bool crux_network_second_port_apply(const crux_network_settings_t *settings)
{
    ++net_second_port.applies;
    net_second_port.applied = *settings;
    if (net_second_port.refuse_apply) {
        return false;
    }
    net_second_port.running = *settings;
    net_second_port.has_running = true;
    return true;
}

bool crux_network_second_port_running(crux_network_settings_t *settings)
{
    if (net_second_port.has_running) {
        *settings = net_second_port.running;
    }
    return net_second_port.has_running;
}

#ifdef CRUX_NETWORK_SETTINGS_DHCP
bool crux_network_second_port_dhcp_start(void)
{
    ++net_second_port.client_starts;
    if (net_second_port.refuse_client) {
        return false;
    }
    net_second_port.client_runs = true;
    net_second_port.has_running = net_second_leased != NULL;
    if (net_second_leased != NULL) {
        net_second_port.running = *net_second_leased;
    }
    return true;
}

void crux_network_second_port_dhcp_stop(void)
{
    ++net_second_port.client_stops;
    net_second_port.client_runs = false;
    net_second_port.has_running = false;
    net_second_port.no_prefix = false;
}

void crux_network_second_port_dhcp_lease(crux_network_lease_t *lease)
{
    *lease = (crux_network_lease_t){.state = CRUX_NETWORK_LEASE_NONE};
    if (net_second_port.client_runs) {
        const bool held = net_second_port.has_running || net_second_port.no_prefix;

        lease->state = held ? CRUX_NETWORK_LEASE_HELD : CRUX_NETWORK_LEASE_SEARCHING;
        lease->remaining_s = held ? 60u : 0u;
        lease->values = net_second_port.running;
    }
}
#endif
