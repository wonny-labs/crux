/* SPDX-License-Identifier: Apache-2.0 */
/* A record file for a module with one command that does nothing. */
#ifndef TEST_ONE_COMMAND_H
#define TEST_ONE_COMMAND_H

#include <crux/cli_zephyr.h>

#define ONE_COMMAND_MODULE(id, name)                                                               \
    static crux_cli_result_t run(crux_cli_call_t *call, size_t argc, const char *const *argv,      \
                                 void *context)                                                    \
    {                                                                                              \
        (void)call;                                                                                \
        (void)argc;                                                                                \
        (void)argv;                                                                                \
        (void)context;                                                                             \
        return CRUX_CLI_OK;                                                                        \
    }                                                                                              \
    static const crux_cli_command_t commands[] = {                                                 \
        CRUX_CLI_COMMAND(name, "do nothing", CRUX_CLI_PERMISSION("app.read"), 0, 0,                \
                         CRUX_CLI_CHANNEL_SERIAL, run, NULL),                                      \
    };                                                                                             \
    CRUX_CLI_MODULE(id, commands)

#endif
