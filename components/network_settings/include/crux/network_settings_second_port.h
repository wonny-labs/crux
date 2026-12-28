/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file
 * @brief The port of the second network interface: functions that the product implements.
 *
 * Status: Experimental (ADR-0001 decision 4). Only an image that is built with the second interface
 * (<crux/network_settings_second.h>) needs them. Each does for the second interface what the
 * function of the same name does for the first, with the same rules
 * (<crux/network_settings_apply_port.h>, <crux/network_settings_dhcp_port.h>), and with these
 * differences: the settings never have a gateway, and the interface must never get one, from DHCP
 * either.
 *
 * With CONFIG_CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR Crux implements them on the interface of the
 * devicetree chosen node `crux,network-port2`. This header names no native type.
 */
#ifndef CRUX_NETWORK_SETTINGS_SECOND_PORT_H
#define CRUX_NETWORK_SETTINGS_SECOND_PORT_H

#include <crux/network_settings.h>

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** As crux_network_settings_port_apply(). Only crux_network_second_boot() calls it. */
bool crux_network_second_port_apply(const crux_network_settings_t *settings);

/** As crux_network_settings_port_running(). */
bool crux_network_second_port_running(crux_network_settings_t *settings);

/**
 * As crux_network_settings_port_dhcp_start(), in an image with DHCP.
 * crux_network_second_check_leases() calls it again after it stopped the client.
 */
bool crux_network_second_port_dhcp_start(void);

/** Stop the client and remove the address of its lease. In an image with DHCP. */
void crux_network_second_port_dhcp_stop(void);

/** As crux_network_settings_port_dhcp_lease(), in an image with DHCP. */
void crux_network_second_port_dhcp_lease(crux_network_lease_t *lease);

#ifdef __cplusplus
}
#endif

#endif
