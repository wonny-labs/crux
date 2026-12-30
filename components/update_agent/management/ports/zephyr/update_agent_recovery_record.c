/* SPDX-License-Identifier: Apache-2.0 */

/* The record that puts the command `update recovery` in the image, beside
 * update_agent_cli_record.c. CONFIG_CRUX_UPDATE_AGENT_RECOVERY_REQUEST builds this file. */
#include "update_agent_recovery.h"

#include <crux/cli_zephyr.h>

CRUX_CLI_MODULE(crux_update_recovery, crux_update_recovery_commands);
