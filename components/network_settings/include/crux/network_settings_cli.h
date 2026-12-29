/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file
 * @brief The commands of the network settings service, for the command line registry.
 *
 * `network show` prints the running and saved address, and whether a restart is needed, with
 * `network.read`, on serial and SSH. `network set <address>/<prefix length> [<gateway>]` validates
 * and queues a save with the rules of PUT /api/v1/network, with `network.write`, on serial and SSH.
 * Nothing applies until the next boot, so a set never cuts off the session that made it. In an
 * image with DHCP, `network set dhcp` saves that choice in the same way, and `network show` also
 * prints the mode and the lease.
 *
 * `network recover` saves the `use_saved` flag as false, so that the next boot uses the
 * composition's default address and not the saved one. It is for a device whose saved address makes
 * it unreachable, and it needs a console on the serial channel, so a composition without one needs
 * another way to recover. The command exists on the serial channel only, in no form on SSH, and it
 * needs `network.write`.
 *
 * On Zephyr, CONFIG_CRUX_NETWORK_SETTINGS_CLI puts the commands in the image as a module record,
 * and a composition that gives the records to crux_cli_init() needs nothing from this header. Any
 * other composition puts this table in crux_cli_init() beside its own, with that symbol off: the
 * registry refuses a command that is there twice. docs/network-settings-service.md states the
 * output of each.
 */
#ifndef CRUX_NETWORK_SETTINGS_CLI_H
#define CRUX_NETWORK_SETTINGS_CLI_H

#include <crux/cli.h>

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The command table, borrowed for the program's life.
 *
 * @param[out] count Number of commands in the table.
 * @return The table, valid for crux_cli_init().
 */
const crux_cli_command_t *crux_network_settings_cli_commands(size_t *count);

#ifdef __cplusplus
}
#endif

#endif
