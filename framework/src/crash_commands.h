/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRASH_COMMANDS_H
#define CRASH_COMMANDS_H

/*
 * The commands of the stored crash records (crash_store.h), for the serial console and SSH:
 * "crash list" and "crash clear", both for a session that manages accounts, because a record can
 * hold any data of the thread that failed. A clear leaves a security event (framework_events.h).
 * The records themselves are read over SFTP, in the area "crashes" (file_area_port.h). The
 * composition zone puts the table into the image (framework/compose/crash_commands_record.c).
 */

#include <crux/cli.h>

#define CRASH_COMMAND_COUNT 2

/* The size is part of the declaration, because the record needs it at compile time. */
extern const crux_cli_command_t crux_framework_crash_commands[CRASH_COMMAND_COUNT];

#endif
