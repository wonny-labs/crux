/* SPDX-License-Identifier: Apache-2.0 */
/* Private to the service and its Host tests: the waits, the pure decision of the boot, and what the
 * service and the second interface give each other. */
#ifndef CRUX_NETWORK_SETTINGS_INTERNAL_H
#define CRUX_NETWORK_SETTINGS_INTERNAL_H

#include <crux/configuration.h>
#include <crux/network_settings.h>

#ifndef CRUX_NETWORK_SETTINGS_LOCK_WAIT_MS
/* The longest a server-thread call waits for the state's lock, which is held only to copy. */
#define CRUX_NETWORK_SETTINGS_LOCK_WAIT_MS 20u
#endif
#ifndef CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS
/* How long the worker waits for its signal, and for the operation lock when it needs it. */
#define CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS 1000u
#endif
#ifndef CRUX_NETWORK_SETTINGS_OP_WAIT_MS
/* How long a recovery waits for the save that holds the operation lock. */
#define CRUX_NETWORK_SETTINGS_OP_WAIT_MS 15000u
#endif

/* What the five loads returned, and what the parameters then held. */
typedef struct {
    crux_config_result_t address_load;
    crux_config_result_t prefix_load;
    crux_config_result_t gateway_load;
    crux_config_result_t check_load;
    crux_config_result_t flag_load;
    uint32_t address;
    uint32_t prefix_length;
    uint32_t gateway;
    uint32_t check;
    bool use_saved;
} network_stored_t;

/*
 * Decides whether the stored set may apply. Returns CRUX_NETWORK_BOOT_SAVED and fills `values`
 * only when it may, CRUX_NETWORK_BOOT_SAVED_DHCP when it is the choice of DHCP and the image is
 * built with it, and otherwise the reason it may not.
 */
crux_network_boot_reason_t network_decide(const network_stored_t *stored,
                                          crux_network_settings_t *values);

/*
 * The check key of the choice of DHCP, which is stored with an address, a prefix length and a
 * gateway of zero. Part of the stored format: it never changes.
 */
uint32_t network_dhcp_check_key(void);

#ifdef CRUX_NETWORK_SETTINGS_TESTING
/*
 * What a reboot would decide on the store as it now is. It loads five scratch parameters with the
 * code that boot runs, applies nothing and leaves the service as it is.
 */
crux_network_boot_reason_t network_test_reboot(crux_network_settings_t *values);
/* The same for the record of the second interface, before the networks are compared. */
crux_network_boot_reason_t network_second_test_reboot(crux_network_settings_t *values);
#endif

#ifdef CRUX_NETWORK_SETTINGS_SECOND
/* The second interface (network_settings_second.c) and the service around it
 * (network_settings.c), which owns the two locks, the worker and the way to storage. */

#include <crux/config_service.h>

/* What the service gives. */
bool network_booted(void);
bool network_started(void);
crux_network_result_t network_check_permission(crux_access_session_t session,
                                               const char *permission);
bool network_lock(uint32_t wait_ms);
void network_unlock(void);
bool network_op_lock(uint32_t wait_ms);
void network_op_unlock(void);
void network_wake_worker(void);
/* Under the operation lock. An update waits out another session's save, and a save writes every
 * mark. */
void network_set_worker_saves(bool on_worker);
crux_config_service_result_t network_update(const char *key, const crux_config_value_t *candidate);
crux_network_failure_t network_save_marks(void);
crux_network_failure_t network_failure_of_update(crux_config_service_result_t result);

/* The first interface: whether this boot runs DHCP on it, and, under the state lock, the static
 * address that it gets at the next boot, false with DHCP. */
bool network_first_dhcp(void);
bool network_first_default_overlaps(const crux_network_settings_t *settings);
bool network_first_next(crux_network_settings_t *next);

/* What the second interface gives the service. The parameter is in the table. */
bool network_second_ready(void);
/* Under the state lock: a save or a recovery is queued or running, and whether a static address of
 * the first interface would overlap the one that the second gets at the next boot. */
bool network_second_pending(void);
bool network_second_overlaps(const crux_network_settings_t *first);
bool network_second_save_once(bool on_worker);
/* The first interface's lease was refused, and its client is stopped. */
bool network_first_refused(void);
/* Turns a lease whose netmask has no prefix length into one that is still being looked for, because
 * it has no values that a reader could use. The check refuses it. */
void network_hide_no_network(crux_network_lease_t *lease);

/* Whether the networks of two usable addresses have an address in common. */
bool network_overlap(const crux_network_settings_t *a, const crux_network_settings_t *b);
/* The one finding of a refused overlap. The findings may be NULL. */
void network_report_in_use(crux_network_findings_t *findings);
#endif

#endif
