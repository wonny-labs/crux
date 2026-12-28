/* SPDX-License-Identifier: Apache-2.0 */

/* The record that puts the network commands in the image (<crux/cli_zephyr.h>, CRUX_CLI_MODULE()).
 * A composition that starts its command line with the records of the image collects it, so no call
 * names the table. CONFIG_CRUX_NETWORK_SETTINGS_CLI builds this file. */
#include "network_settings_commands.h"

#include <crux/cli_zephyr.h>

CRUX_CLI_MODULE(crux_network_settings, crux_network_settings_commands);
