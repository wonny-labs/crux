/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_NETWORK_SETTINGS_COMMANDS_H
#define CRUX_NETWORK_SETTINGS_COMMANDS_H

/* The one command table of the component, private to it: crux_network_settings_cli_commands()
 * returns it, and the module record of the Zephyr port names it. The record needs its size. */

#include <crux/cli.h>

#define NETWORK_SETTINGS_COMMAND_COUNT 3u

extern const crux_cli_command_t crux_network_settings_commands[NETWORK_SETTINGS_COMMAND_COUNT];

#endif
