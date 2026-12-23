/* SPDX-License-Identifier: Apache-2.0 */
/* The commands: portable code that names no other file. Only the record refers to the table. */
#include "pump.h"

static crux_cli_result_t pump_show(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                   void *context)
{
    const char text[] = {'s', 'p', 'e', 'e', 'd', ' ', (char)('0' + (pump_speed() % 10u)), '\n'};
    (void)argc;
    (void)argv;
    (void)context;
    return crux_cli_write(call, text, sizeof(text));
}

static crux_cli_result_t pump_stop(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                   void *context)
{
    (void)call;
    (void)argc;
    (void)argv;
    (void)context;
    pump_set_speed(0u);
    return CRUX_CLI_OK;
}

const crux_cli_command_t pump_commands[PUMP_COMMAND_COUNT] = {
    CRUX_CLI_COMMAND("pump show", "show the pump speed", CRUX_CLI_PERMISSION("app.read"), 0, 0,
                     CRUX_CLI_CHANNEL_SERIAL, pump_show, NULL),
    CRUX_CLI_COMMAND("pump stop", "stop the pump", CRUX_CLI_PERMISSION("app.write"), 0, 0,
                     CRUX_CLI_CHANNEL_SERIAL, pump_stop, NULL),
};
