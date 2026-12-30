/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file
 * @brief The update commands of the command line registry: install an image from a file in a File
 *        service area, and show, confirm, acknowledge or cancel an update.
 *
 * Status: Experimental. A change is listed in the release notes. See
 * docs/update-agent-contract.md#update-commands.
 *
 * `update apply <area> <file>` checks the image in the file, stages it and asks the bootloader for
 * a test boot; a restart, through the product's own restart command, then boots it on trial.
 * `update status`, `update confirm`, `update acknowledge` and `update cancel` map to the update
 * agent's calls. No command resets the device.
 *
 * The commands are on the serial and SSH channels. `update status` needs `update.read` and the
 * others need `update.install`. The registry hides a command from a session without its permission,
 * and each command checks the permission again before it calls the agent. `update apply` reads the
 * file through the File service with the caller's session, so the area's read permission applies
 * too.
 *
 * `update apply` runs on the caller's session thread and blocks it for the check, the erase and the
 * writes. Another session can run `update status` and `update cancel` meanwhile. Start the File
 * service and the update agent (crux_file_service_start(), crux_update_start()) before the command
 * line.
 *
 * `update recovery`, which asks for the bootloader's serial recovery at the next restart, is not in
 * the table below. CONFIG_CRUX_UPDATE_AGENT_RECOVERY_REQUEST adds it as a record of its own.
 *
 * On Zephyr the commands are in the image as the module record crux_update_agent, which a
 * composition collects with the other records (crux_cli_zephyr_modules(), <crux/cli_zephyr.h>).
 * Do not also pass the table below to crux_cli_init(): it refuses a command that is there twice.
 * A Host composition has no records and passes the table.
 */
#ifndef CRUX_UPDATE_AGENT_CLI_H
#define CRUX_UPDATE_AGENT_CLI_H

#include <crux/cli.h>

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Permission of `update apply`, `confirm`, `acknowledge`, `cancel` and `recovery`. */
#define CRUX_UPDATE_PERMISSION_INSTALL "update.install"
/** Permission of `update status`. */
#define CRUX_UPDATE_PERMISSION_READ "update.read"

/**
 * The command table, borrowed for the program's life.
 *
 * @param[out] count Number of commands in the table. May be NULL.
 * @return The table, valid for crux_cli_init().
 */
const crux_cli_command_t *crux_update_agent_cli_commands(size_t *count);

#ifdef __cplusplus
}
#endif

#endif /* CRUX_UPDATE_AGENT_CLI_H */
