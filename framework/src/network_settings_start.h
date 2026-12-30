/* SPDX-License-Identifier: Apache-2.0 */
#ifndef NETWORK_SETTINGS_START_H
#define NETWORK_SETTINGS_START_H

/*
 * Crux's network settings service in the framework (CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS): the
 * defaults from the build, what the boot decided as a log line, a health and a listen address, the
 * service's entries in the configuration table, its permissions, and the start of the service with
 * its worker. ISO C and the public Crux headers only, so host tests run it against a fake service.
 *
 * Order, on the start function's thread (<crux/network_settings.h>, "Boot order"):
 * crux_framework_network_boot() after a successful core part, or
 * crux_framework_network_boot_default() after a failed one, before the application's init,
 * crux_framework_network_table() before the configuration service starts, then
 * crux_framework_network_start() once it has and the security event thread runs.
 *
 * No failure here refuses a step or the start: the device then runs on the default address, or on
 * what the interface has, and the log and the network's health say so.
 */

#include "device_state.h"
#include "management_policy.h"

#include <crux/config_service.h>
#include <crux/network_settings.h>
#ifdef CONFIG_CRUX_NETWORK_SETTINGS_SECOND
#include <crux/network_settings_second.h>
#endif

#include <stdbool.h>
#include <stddef.h>

/* The static address of the build as Zephyr's network configuration takes it: dotted texts, with an
 * empty gateway text for none. */
typedef struct {
    const char *address;
    const char *netmask;
    const char *gateway;
} network_defaults_t;

/* What the image adds to the roles, by what a role holds already: a role that reads the status
 * reads the network settings, and one that manages accounts also saves and recovers them. No role
 * gets the permission of the five stored parameters. */
#define NETWORK_SETTINGS_GRANTS 3u
extern const management_grant_t crux_framework_network_grants[NETWORK_SETTINGS_GRANTS];

/* Read the defaults. False when a text is not an address or the netmask has a gap; whether a device
 * can use the result is the service's check, at the boot call. */
bool crux_framework_network_defaults(const network_defaults_t *texts,
                                     crux_network_settings_t *settings);

/* Decide between the saved and the default address, apply it to the interface and log it. Once. */
void crux_framework_network_boot(const network_defaults_t *texts);

/* The same after a failed core part, when no saved settings can be read. Zephyr's network
 * configuration has set the default address before main() and, in an image with DHCP, has started
 * the client, whose lease would replace that address. So such an image applies the default address,
 * which ends the client. An image with a second interface applies it too, because the apply port
 * then also makes the gateway Zephyr's default router. An image with neither has nothing to do, and
 * nothing happens. */
void crux_framework_network_boot_default(const network_defaults_t *texts);

/* With DHCP, look at the lease: log a lease that came, changed or went, once each, and keep the
 * result for the health. Does nothing when the boot applied a static address. The supervisor's
 * thread only. */
void crux_framework_network_follow_lease(void);

/* The network's health (specification section 4.7): the worse of the interface's own,
 * SERVICE_ABSENT in an image without Crux NetIf, and the settings' part. That part is healthy when
 * the interface got the address that was asked for, or has a lease, degraded when saved settings
 * were not usable or could not be read, DHCP has no lease or the service does not run, and failed
 * when no address was applied; before the boot call it says nothing. Any thread. */
service_health_t crux_framework_network_health(service_health_t interface);

/* The address that the boot applied, as text, for a listener that takes one address; NULL when none
 * was applied, and 0.0.0.0, every address, with DHCP, whose address comes later and can change, and
 * in an image with management on a second interface.
 * Valid for the program's life, on the start function's thread. */
const char *crux_framework_network_listen_address(void);

/* Why the saved settings of an interface did not run, or NULL when the boot did what it was asked
 * for. */
const char *crux_framework_network_fallback(crux_network_boot_reason_t reason);

/* The application's entries followed by the five of the service, and by the one of a second
 * interface in an image that has it, for crux_config_service_start().
 * Borrowed for the program's life. More entries than the service takes give false, and nothing of
 * them; the application's registration has checked them against NETWORK_SETTINGS_TABLE_ROOM. */
#ifdef CONFIG_CRUX_NETWORK_SETTINGS_SECOND
#define NETWORK_SETTINGS_TABLE_ENTRIES                                                             \
    ((size_t)CRUX_NETWORK_SETTINGS_ENTRY_COUNT + (size_t)CRUX_NETWORK_SECOND_ENTRY_COUNT)
#else
#define NETWORK_SETTINGS_TABLE_ENTRIES ((size_t)CRUX_NETWORK_SETTINGS_ENTRY_COUNT)
#endif
#define NETWORK_SETTINGS_TABLE_ROOM                                                                \
    ((size_t)CRUX_CONFIG_SERVICE_MAX - NETWORK_SETTINGS_TABLE_ENTRIES)
bool crux_framework_network_table(const crux_config_service_entry_t *application, size_t count,
                                  const crux_config_service_entry_t **table, size_t *table_count);

/* Start the service and its worker. True when the worker runs, which then needs its task watchdog
 * channel; false after a failure, which is logged. */
bool crux_framework_network_start(void);

/* True while the worker has a save to finish, or a recovery is being saved: a wait source of Crux
 * Reboot (crux_reboot_wait_source_t). False without a worker, because nothing would ever finish a
 * queued save and a restart would wait for ever. Any thread. */
bool crux_framework_network_save_pending(void *context);

#endif
