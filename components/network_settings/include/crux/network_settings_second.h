/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file
 * @brief The IPv4 choice of a second network interface: an address of its own, static or by DHCP.
 *
 * Status: Experimental (ADR-0001 decision 4). A change is listed in the release notes. Only an
 * image that is built with it has these functions: CONFIG_CRUX_NETWORK_SETTINGS_SECOND in the
 * Zephyr module, the definition CRUX_NETWORK_SETTINGS_SECOND on Host. The first interface keeps
 * <crux/network_settings.h>, its five parameters and its stored form.
 *
 * Thread context only. The two interfaces share the permissions, the worker, the locks and the
 * types of the service, and each is saved and recovered on its own. The second one differs in this:
 *
 * - It is stored as one parameter, a text: empty for nothing saved, an address with its prefix
 *   length such as `192.0.2.10/24`, or `dhcp`. One record is written whole or not at all, so it
 *   needs no check key and no flag.
 * - It has no gateway. Only the first interface has one, and a DHCP server's router is not used.
 * - The two networks must differ, because a sender chooses its interface by the network. A request
 *   for either interface is refused with CRUX_NETWORK_PROBLEM_SUBNET_IN_USE while the static
 *   network that the other one gets at the next boot overlaps it. If a boot still finds an
 *   overlap, the first interface keeps its address (CRUX_NETWORK_BOOT_OVERLAP). A lease is checked
 *   while the device runs, by crux_network_second_check_leases().
 *
 * Boot order: crux_network_settings_boot(), crux_network_second_boot(),
 * crux_config_service_start() with the entries of both in the table, then
 * crux_network_settings_start(), which needs both boot calls.
 */
#ifndef CRUX_NETWORK_SETTINGS_SECOND_H
#define CRUX_NETWORK_SETTINGS_SECOND_H

#include <crux/network_settings.h>

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Entries that crux_network_second_entries() returns. */
#define CRUX_NETWORK_SECOND_ENTRY_COUNT 1u

/** The Configuration key, for tests and status text. It is not a client's name. */
#define CRUX_NETWORK_SECOND_KEY "net.port2"

/** How long crux_network_second_check_leases() leaves DHCP stopped after it refused a lease. */
#define CRUX_NETWORK_SECOND_RETRY_MS 300000u

/** The interface whose lease a check refused. */
typedef enum {
    CRUX_NETWORK_REFUSED_NONE = 0,
    CRUX_NETWORK_REFUSED_FIRST = 1,
    CRUX_NETWORK_REFUSED_SECOND = 2
} crux_network_refused_t;

/**
 * The Configuration entry of the second interface, for the composition's table, with the private
 * permission of the first one's five. It points at storage that this component owns.
 *
 * @param[out] count CRUX_NETWORK_SECOND_ENTRY_COUNT. May be NULL.
 */
const crux_config_service_entry_t *crux_network_second_entries(size_t *count);

/**
 * Load the parameter, decide, and apply through the product's port
 * (<crux/network_settings_second_port.h>), or start DHCP when that is what was saved.
 *
 * After crux_network_settings_boot(), on the same thread. The saved address applies if it is
 * usable and its network does not overlap the static one of the first interface, and the defaults
 * otherwise. When they overlap too, nothing applies: the interface has no address.
 *
 * @param config The defaults of this interface: no gateway, and a network that does not overlap
 * the defaults of the first interface.
 * @param[out] report What was decided and applied. May be NULL.
 * @retval CRUX_NETWORK_OK Decided. Check report->applied to see whether anything applied.
 * @retval CRUX_NETWORK_ERR_INVALID_ARGUMENT The config is missing or not usable.
 * @retval CRUX_NETWORK_ERR_NOT_READY crux_network_settings_boot() has not run.
 */
crux_network_result_t crux_network_second_boot(const crux_network_settings_config_t *config,
                                               crux_network_boot_report_t *report);

/** The state of the second interface. The rules and results of crux_network_settings_get(). */
crux_network_result_t crux_network_second_get(crux_access_session_t session,
                                              crux_network_state_t *state);

/**
 * Validate an address and queue its save for the worker. The rules, the permission, the results and
 * the events of crux_network_settings_request().
 *
 * @retval CRUX_NETWORK_ERR_INVALID_ARGUMENT The settings are missing or have a gateway.
 */
crux_network_result_t crux_network_second_request(crux_access_session_t session,
                                                  const crux_network_settings_t *settings,
                                                  crux_network_findings_t *findings);

/** Queue the choice of DHCP. As crux_network_settings_request_dhcp(). */
crux_network_result_t crux_network_second_request_dhcp(crux_access_session_t session);

/**
 * Stop the next boot from using what is saved, by saving the empty text. The rules and results of
 * crux_network_settings_recover(). It is never refused for an overlap.
 */
crux_network_result_t crux_network_second_recover(crux_access_session_t session);

/** The lease of the second interface now. As crux_network_settings_lease(). */
void crux_network_second_lease(crux_network_lease_t *lease);

/**
 * Compare the networks that the two interfaces have now, which a DHCP server may have made
 * overlap. The interface with DHCP then gives up its lease, the second one when both have DHCP: its
 * client is stopped, its address is gone and its lease reads CRUX_NETWORK_LEASE_REFUSED. The client
 * starts again after CRUX_NETWORK_SECOND_RETRY_MS. A lease whose netmask has no prefix length has
 * no network to compare, and the interface that holds it gives it up in the same way. Until then
 * its state reads CRUX_NETWORK_LEASE_SEARCHING.
 *
 * The composition calls it periodically, on one thread, once both boot calls have returned. An
 * overlap can last until the next call. It takes no lock and never waits on storage.
 *
 * @param now_ms Time since boot in milliseconds.
 * @return The interface whose lease this call refused. When both leases have such a netmask, the
 * next call refuses the second one.
 */
crux_network_refused_t crux_network_second_check_leases(uint64_t now_ms);

#ifdef __cplusplus
}
#endif

#endif
