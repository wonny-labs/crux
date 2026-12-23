/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_UPDATE_AGENT_COMMANDS_H
#define CRUX_UPDATE_AGENT_COMMANDS_H

/* The one table of the update commands, private to the component: crux_update_agent_cli_commands()
 * returns it, and the module record of the Zephyr port names it. The record needs its size. */

#include <crux/cli.h>

#define UPDATE_AGENT_COMMAND_COUNT 5u

extern const crux_cli_command_t crux_update_agent_commands[UPDATE_AGENT_COMMAND_COUNT];

#endif /* CRUX_UPDATE_AGENT_COMMANDS_H */
