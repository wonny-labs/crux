/* SPDX-License-Identifier: Apache-2.0 */
#ifndef LOG_FILE_COMMANDS_H
#define LOG_FILE_COMMANDS_H

/*
 * The commands of the file log, for the serial console and SSH: "log status" for a session that
 * reads the status, and "log file on|off|level|clear" for one that manages accounts. Each change
 * leaves a security event (framework_events.h). The composition zone puts the table into the image
 * (framework/compose/log_file_record.c).
 */

#include <crux/cli.h>

#define LOG_FILE_COMMAND_COUNT 2

/* The size is part of the declaration, because the record needs it at compile time. */
extern const crux_cli_command_t crux_framework_log_file_commands[LOG_FILE_COMMAND_COUNT];

#endif
