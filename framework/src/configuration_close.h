/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CONFIGURATION_CLOSE_H
#define CONFIGURATION_CLOSE_H

/*
 * The end of saving in this boot, before a factory reset removes the settings file (specification
 * section 5.3). ISO C and the public Crux headers only, so a host test runs it against the real
 * configuration service (tests/framework/host/test_configuration_close.c).
 *
 * Every save of an image goes through the configuration service: the one of a web session, config
 * save on a command line and the network settings worker. It writes only parameters that an update
 * has marked. So the function first withdraws every parameter of the table, after which no update
 * marks one, and then saves what is marked already, which also waits for a save that runs. From
 * then on a save writes nothing, and what this last one wrote goes with the settings file.
 */

#include <crux/config_service.h>

#include <stdbool.h>
#include <stddef.h>

/* The longest that one save waits for another one (CRUX_CONFIG_SERVICE_SAVE_WAIT_MS of the
 * configuration service, which is private; the host test compares the two). */
#define CONFIGURATION_CLOSE_SAVE_WAIT_MS 5000u
/* The longest that the function waits in all: a round starts only while one more wait fits. The
 * watchdog channel of the reboot thread counts this total (reboot_zephyr.c). */
#define CONFIGURATION_CLOSE_WAIT_MS (2u * CONFIGURATION_CLOSE_SAVE_WAIT_MS)

/*
 * End saving for the whole table that the configuration service started with. One-way until the
 * reset. True: nothing writes a setting any more. False, with a log line: saves of others did not
 * end, or a marked parameter could not be saved, so a later save would still try. The waits add up
 * to at most CONFIGURATION_CLOSE_WAIT_MS, and the writes of the last save come on top. When it
 * returns false, some or all of the marked parameters may have been saved, because a save writes
 * them in the order of the table and stops at the first failure; and the parameters may be
 * withdrawn until the reset that follows. store_ready: false when the store did not become ready in
 * this boot, so that no save can write, and a marked parameter does not make the call fail. On any
 * thread but one that holds the service's lock.
 */
bool crux_framework_configuration_close(const crux_config_service_entry_t *table, size_t count,
                                        bool store_ready);

#endif
