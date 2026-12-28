/* SPDX-License-Identifier: Apache-2.0 */

/* The pump module (pump.h). A handler runs on the thread of its session, so pump start only stores
 * a request, as <crux/app_management.h> asks. This module has no application thread that would
 * carry it out: the scenario counts the requests. */

#include "pump.h"

#include <stdatomic.h>
#include <stddef.h>
#include <string.h>

#include <crux/app_management.h>

static atomic_uint start_requests;

static crux_cli_result_t say(crux_cli_call_t *call, const char *text)
{
    return crux_cli_write(call, text, strlen(text));
}

static crux_cli_result_t pump_show(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                   void *context)
{
    (void)argc;
    (void)argv;
    (void)context;
    return say(call, "the pump is ready\n");
}

static crux_cli_result_t pump_start(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                    void *context)
{
    (void)argc;
    (void)argv;
    (void)context;
    (void)atomic_fetch_add(&start_requests, 1u);
    return say(call, "the pump will run\n");
}

const crux_cli_command_t pump_commands[PUMP_COMMAND_COUNT] = {
    CRUX_CLI_COMMAND("pump show", "Show the pump", CRUX_CLI_PERMISSION(CRUX_APP_PERMISSION_READ),
                     0u, 0u, CRUX_CLI_CHANNEL_SERIAL, pump_show, NULL),
    CRUX_CLI_COMMAND("pump start", "Start the pump", CRUX_CLI_PERMISSION(CRUX_APP_PERMISSION_WRITE),
                     0u, 0u, CRUX_CLI_CHANNEL_SERIAL, pump_start, NULL),
};

unsigned pump_start_requests(void)
{
    return atomic_load(&start_requests);
}
