/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SUPERVISION_START_H
#define SUPERVISION_START_H

/*
 * The framework's command table of the command line (supervision_start.c), for its record in
 * supervision_record.c and for nothing else: the command line start collects it from the record. A
 * header of the composition zone: it names a Crux type.
 */

#include <crux/cli.h>

/* status, application stop and application start, and with Crux Reboot also reboot, recovery clear,
 * recovery exit and factory reset. A development image can also have test fault. */
#ifdef CONFIG_CRUX_FRAMEWORK_REBOOT
#define SUPERVISION_BASE_COMMAND_COUNT 7
#else
#define SUPERVISION_BASE_COMMAND_COUNT 3
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND
#define SUPERVISION_COMMAND_COUNT (SUPERVISION_BASE_COMMAND_COUNT + 1)
#else
#define SUPERVISION_COMMAND_COUNT SUPERVISION_BASE_COMMAND_COUNT
#endif

/* The size is part of the declaration, because the record needs it at compile time. */
extern const crux_cli_command_t crux_framework_supervision_commands[SUPERVISION_COMMAND_COUNT];

#endif
