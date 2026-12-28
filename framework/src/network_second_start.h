/* SPDX-License-Identifier: Apache-2.0 */
#ifndef NETWORK_SECOND_START_H
#define NETWORK_SECOND_START_H

/*
 * The second network interface in the framework (CONFIG_CRUX_NETWORK_SETTINGS_SECOND with
 * CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS): what its boot decided as a log line, and its leases.
 * Every line of it starts with "port 2". Its entry in the configuration table and the listen
 * address are in network_settings_start.h. ISO C and the public Crux headers only.
 *
 * The health of the network is the first interface's alone, so nothing here can hold the
 * application's start.
 *
 * Order, on the start function's thread: each call follows its counterpart for the first interface
 * (network_settings_start.h). With CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_FILTER a boot call first
 * refuses the connections to HTTPS management and SSH that come in on the second interface.
 */

#include "network_settings_start.h"

#include <stdint.h>

/* Decide between the saved and the default address, apply it to the interface and log it. Once. The
 * gateway text of the defaults is empty. */
void crux_framework_network_second_boot(const network_defaults_t *texts);

/* The same after a failed core part, when no saved settings can be read: the default address. */
void crux_framework_network_second_boot_default(const network_defaults_t *texts);

/* Refuse a lease of either interface whose network is the other one's, and log it, then log a lease
 * of the second interface that came, changed or went. Does nothing before a successful boot call.
 * The supervisor's thread only, before crux_framework_network_follow_lease(). */
void crux_framework_network_second_follow(uint64_t now_ms);

#endif
