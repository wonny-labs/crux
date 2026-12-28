/* SPDX-License-Identifier: Apache-2.0 */

/* The record of the commands of the log files (framework/src/log_file_commands.h). Where it is
 * compiled, and why, is in supervision_record.c. */

#include "../src/log_file_commands.h"

#include <crux/cli_zephyr.h>

CRUX_CLI_MODULE(crux_framework_log, crux_framework_log_file_commands);
