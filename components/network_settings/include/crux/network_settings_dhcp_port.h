/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file
 * @brief The DHCP port of the network settings service: three functions behind the choice of DHCP.
 *
 * Status: Experimental (ADR-0001 decision 4). Only an image whose service is built with DHCP calls
 * them: CONFIG_CRUX_NETWORK_SETTINGS_DHCP in the Zephyr module, the definition
 * CRUX_NETWORK_SETTINGS_DHCP on Host. Any other image needs none of them, and the apply port
 * (<crux/network_settings_apply_port.h>) is the same in both.
 *
 * With CONFIG_CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR Crux implements them over Zephyr's DHCPv4 client
 * on the default interface. A product that implements the apply port itself implements these too.
 * This header names no native type.
 *
 * Thread context only. No function may call back into the network settings service.
 */
#ifndef CRUX_NETWORK_SETTINGS_DHCP_PORT_H
#define CRUX_NETWORK_SETTINGS_DHCP_PORT_H

#include <crux/network_settings.h>

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Take the interface's IPv4 configuration from a DHCP server from now on, in place of every address
 * that the interface has. crux_network_settings_boot() calls it, at most once per boot and before
 * any management channel starts, when the saved choice is DHCP. In an image with a second interface
 * crux_network_second_check_leases() calls it again, after it stopped the client.
 *
 * It starts the client and does not wait for a server. The client then asks until it gets a lease,
 * applies the lease, renews it and removes the address when the lease ends (RFC 2131). It adds no
 * other address while there is no lease.
 *
 * @return false if the client could not be started. The boot then applies the static defaults, so
 * the function must leave no client running.
 */
bool crux_network_settings_port_dhcp_start(void);

/**
 * Stop the client, also one that the system started by itself, and leave every static address as it
 * is. The address of the client's lease goes. crux_network_settings_port_apply() stops the client
 * too, so the service calls this only to refuse a lease (crux_network_second_check_leases()). It is
 * also for a composition that has no usable default to apply, before or in place of
 * crux_network_settings_boot(). Zephyr's network configuration (CONFIG_NET_CONFIG_SETTINGS) starts
 * the client before main(), and a lease would then replace the static address.
 */
void crux_network_settings_port_dhcp_stop(void);

/**
 * Report the lease that the interface has now. May run on the server thread and on a supervising
 * thread at the same time, so it must not wait on storage or on the network.
 *
 * @param[out] lease Set in every case. The values and remaining_s are meaningful with
 * CRUX_NETWORK_LEASE_HELD only. In an image with a second interface the port reports an address
 * whose netmask has no prefix length, such as 255.0.255.0, as held with the address and the
 * prefix_length 0, and crux_network_second_check_leases() refuses it.
 */
void crux_network_settings_port_dhcp_lease(crux_network_lease_t *lease);

#ifdef __cplusplus
}
#endif

#endif
