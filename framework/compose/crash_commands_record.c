/* SPDX-License-Identifier: Apache-2.0 */

/* The record of the commands of the stored crash records (framework/src/crash_commands.h). Where it
 * is compiled, and why, is in supervision_record.c. */

#include "../src/crash_commands.h"

#include <crux/cli_zephyr.h>

CRUX_CLI_MODULE(crux_framework_crash, crux_framework_crash_commands);
