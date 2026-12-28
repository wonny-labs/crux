/* SPDX-License-Identifier: Apache-2.0 */

#include "crash_commands.h"

#include "crash_store.h"
#include "framework_events.h"
#include "management_policy.h"

#include <crux/access.h>
#include <crux/security_event.h>

#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define LINE_SIZE 96u

static crux_cli_result_t say(crux_cli_call_t *call, const char *text)
{
    return crux_cli_write(call, text, strlen(text));
}

/* What happened, and then the failure line of the registry. */
static crux_cli_result_t refuse(crux_cli_call_t *call, const char *text)
{
    const crux_cli_result_t result = say(call, text);

    return result == CRUX_CLI_OK ? CRUX_CLI_ERR_FAILED : result;
}

/* Each record in turn. The store is free between two of them, so a session that reads slowly holds
 * up neither the storage worker nor a clear. */
static crux_cli_result_t say_records(crux_cli_call_t *call, crash_store_entry_t *entry)
{
    char line[LINE_SIZE];
    unsigned long after = 0u;

    for (;;) {
        const crash_store_result_t next = crux_framework_crash_store_next(after, entry);

        if (next == CRASH_STORE_BUSY) {
            return refuse(call, "busy, try again\n");
        }
        if (next != CRASH_STORE_DONE) {
            return refuse(call, "crash records not readable\n");
        }
        if (entry->number == 0u) {
            return after == 0u ? say(call, "no crash records\n") : CRUX_CLI_OK;
        }
        after = entry->number;
        (void)snprintf(line, sizeof line, "crash-%lu.bin %lu bytes\n", after,
                       (unsigned long)entry->bytes);
        crux_cli_result_t result = say(call, line);

        if (result == CRUX_CLI_OK) {
            result = say(call, entry->text);
        }
        if (result != CRUX_CLI_OK) {
            return result;
        }
    }
}

static crux_cli_result_t list(crux_cli_call_t *call, size_t argc, const char *const *argv,
                              void *context)
{
    static crash_store_entry_t entry; /* large for the stack of a command line */
    static atomic_flag in_use = ATOMIC_FLAG_INIT;

    (void)argc;
    (void)argv;
    (void)context;
    if (atomic_flag_test_and_set(&in_use)) {
        return refuse(call, "busy, try again\n");
    }
    const crux_cli_result_t result = say_records(call, &entry);

    atomic_flag_clear(&in_use);
    return result;
}

/* A security event in the name of the session. */
static void record_clear(crux_cli_call_t *call, bool succeeded)
{
    const crux_access_session_t session = crux_cli_session(call);
    char user[CRUX_ACCESS_NAME_SIZE] = "";
    crux_security_event_t event = {
        .id = (crux_security_event_id_t)FRAMEWORK_EVENT_CRASH_CLEARED,
        .result = succeeded ? CRUX_SECURITY_EVENT_OK : CRUX_SECURITY_EVENT_FAILED,
    };

    if (crux_access_session_user(session, user, sizeof user) == CRUX_ACCESS_OK) {
        event.user = user;
    }
    (void)crux_access_session_origin(session, &event.channel, event.source, &event.source_length);
    crux_security_event_emit(&event);
}

static crux_cli_result_t clear(crux_cli_call_t *call, size_t argc, const char *const *argv,
                               void *context)
{
    crash_store_cleared_t cleared;
    char line[LINE_SIZE];
    const crash_store_result_t result = crux_framework_crash_store_clear(&cleared);

    (void)argc;
    (void)argv;
    (void)context;
    if (result == CRASH_STORE_BUSY) {
        return refuse(call, "busy, try again\n");
    }
    record_clear(call, result == CRASH_STORE_DONE);
    if (cleared.left > 0u) {
        (void)snprintf(line, sizeof line,
                       "crash files removed: %u\nleft: %u, in use or not removable\n",
                       cleared.removed, cleared.left);
    } else {
        (void)snprintf(line, sizeof line, "crash files removed: %u\n%s", cleared.removed,
                       result == CRASH_STORE_INCOMPLETE ? "more are left, repeat it\n"
                       : result == CRASH_STORE_FAILED   ? "not complete, repeat it\n"
                                                        : "");
    }
    return result == CRASH_STORE_DONE ? say(call, line) : refuse(call, line);
}

const crux_cli_command_t crux_framework_crash_commands[CRASH_COMMAND_COUNT] = {
    CRUX_CLI_COMMAND("crash list", "the stored crash records",
                     CRUX_CLI_PERMISSION(MANAGEMENT_PERMISSION_ACCESS_MANAGE), 0, 0,
                     CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH, list, NULL),
    CRUX_CLI_COMMAND("crash clear", "remove the crash records, also the one in RAM",
                     CRUX_CLI_PERMISSION(MANAGEMENT_PERMISSION_ACCESS_MANAGE), 0, 0,
                     CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH, clear, NULL),
};
