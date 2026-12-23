/* SPDX-License-Identifier: Apache-2.0 */

/* The record that puts the update commands in the image (<crux/cli_zephyr.h>, CRUX_CLI_MODULE()).
 * A composition that starts its command line with the records of the image collects it, so no call
 * names the table. CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT builds this file. */
#include "update_agent_commands.h"

#include <crux/cli_zephyr.h>

CRUX_CLI_MODULE(crux_update_agent, crux_update_agent_commands);
