/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The request for serial recovery, private to the component: the table of its one command, which
 * the module record of the Zephyr port names, and the port that stores the request. Both are in an
 * image only with CONFIG_CRUX_UPDATE_AGENT_RECOVERY_REQUEST, apart from the other update commands.
 */
#ifndef CRUX_UPDATE_AGENT_RECOVERY_H
#define CRUX_UPDATE_AGENT_RECOVERY_H

#include <crux/cli.h>

#include <stdbool.h>

#define UPDATE_RECOVERY_COMMAND_COUNT 1u

extern const crux_cli_command_t crux_update_recovery_commands[UPDATE_RECOVERY_COMMAND_COUNT];

/**
 * Asks the bootloader to open serial recovery at the next restart. Called on the command's session
 * thread.
 *
 * @return true when the request is stored and reads back.
 */
bool crux_update_recovery_port_request(void);

#endif /* CRUX_UPDATE_AGENT_RECOVERY_H */
