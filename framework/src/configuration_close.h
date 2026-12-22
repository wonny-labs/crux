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

/*
 * End saving for the whole table that the configuration service started with. One-way until the
 * reset. True: nothing writes a setting any more. False, with a log line: a save did not end within
 * the wait of the service (5 s), or a marked parameter could not be saved, so a later save would
 * still try. It then waited at most that long, plus the writes; the parameters may be withdrawn,
 * and the reset that follows brings them back. On any thread but one that holds the service's lock.
 */
bool crux_framework_configuration_close(const crux_config_service_entry_t *table, size_t count);

#endif
