/* SPDX-License-Identifier: Apache-2.0 */
/* A product module with run-time state and its commands. */
#ifndef TEST_PUMP_H
#define TEST_PUMP_H

#include <crux/cli.h>

#define PUMP_COMMAND_COUNT 2

unsigned pump_speed(void);
void pump_set_speed(unsigned speed);

extern const crux_cli_command_t pump_commands[PUMP_COMMAND_COUNT];

#endif
