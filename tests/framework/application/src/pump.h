/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PUMP_H
#define PUMP_H

/*
 * The pump module of the commands scenario: a test-only module of a product that adds two commands
 * to the command line. pump.c is portable and holds the table; pump_record.c puts it into the
 * image.
 */

#include <crux/cli.h>

#define PUMP_COMMAND_COUNT 2

/* pump show (app.read) and pump start (app.write). The size is part of the declaration, because the
 * record needs it at compile time. */
extern const crux_cli_command_t pump_commands[PUMP_COMMAND_COUNT];

/* How many times the handler of pump start ran in this boot. */
unsigned pump_start_requests(void);

#endif
