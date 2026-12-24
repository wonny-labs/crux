/* SPDX-License-Identifier: Apache-2.0 */

#include "log_file_commands.h"

#include "framework_events.h"
#include "log_file_start.h"
#include "management_policy.h"

#include <crux/access.h>
#include <crux/file.h>
#include <crux/security_event.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LINE_SIZE 96u
#define FILES_MAX_BYTES                                                                            \
    ((unsigned long)CONFIG_CRUX_LOG_FILE_FILES * (unsigned long)CONFIG_CRUX_LOG_FILE_FILE_BYTES)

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

/* log status */

static const char *state_name(crux_log_file_state_t state)
{
    switch (state) {
    case CRUX_LOG_FILE_WAITING:
        return "waiting";
    case CRUX_LOG_FILE_RUNNING:
        return "running";
    case CRUX_LOG_FILE_FAILED:
        return "failed";
    case CRUX_LOG_FILE_OFF:
    default:
        return "off";
    }
}

/* The errors that an operator can do something about, in words; the others by their number. */
static const char *error_name(crux_file_result_t error)
{
    switch (error) {
    case CRUX_FILE_OK:
        return "none";
    case CRUX_FILE_PARTIAL:
    case CRUX_FILE_ERR_NO_SPACE:
        return "volume full";
    case CRUX_FILE_ERR_INVALID_STATE:
        return "a log file is in use";
    case CRUX_FILE_ERR_NO_RESOURCES:
        return "too many open files";
    case CRUX_FILE_ERR_NOT_READY:
        return "files not available";
    default:
        return NULL;
    }
}

static const struct {
    const char *name;
    crux_log_level_t level;
} levels[] = {{"error", CRUX_LOG_ERROR},
              {"warn", CRUX_LOG_WARN},
              {"info", CRUX_LOG_INFO},
              {"debug", CRUX_LOG_DEBUG}};

#define LEVELS (sizeof levels / sizeof levels[0])

static const char *level_name(crux_log_level_t level)
{
    for (size_t index = 0u; index < LEVELS; index++) {
        if (levels[index].level == level) {
            return levels[index].name;
        }
    }
    return "unknown";
}

static crux_cli_result_t say_state(crux_cli_call_t *call, const log_file_state_t *state)
{
    const char *const reason = state->obstacle != NULL ? state->obstacle
                               : !state->enabled       ? "turned off"
                                                       : NULL;
    const char *const error = error_name(state->log.error);
    char line[LINE_SIZE];

    if (state->log.state == CRUX_LOG_FILE_OFF && reason != NULL) {
        (void)snprintf(line, sizeof line, "file log: off, %s\n", reason);
    } else {
        (void)snprintf(line, sizeof line, "file log: %s\n", state_name(state->log.state));
    }
    crux_cli_result_t result = say(call, line);

    if (result != CRUX_CLI_OK) {
        return result;
    }
    if (error != NULL) {
        (void)snprintf(line, sizeof line, "last error: %s\n", error);
    } else {
        (void)snprintf(line, sizeof line, "last error: read or write failed (%d)\n",
                       (int)state->log.error);
    }
    result = say(call, line);
    if (result != CRUX_CLI_OK) {
        return result;
    }
    (void)snprintf(line, sizeof line, "level: %s\nmessages written: %lu\nmessages dropped: %lu\n",
                   level_name(state->level), (unsigned long)state->log.messages_written,
                   (unsigned long)state->log.messages_dropped);
    result = say(call, line);
    if (result != CRUX_CLI_OK) {
        return result;
    }
    (void)snprintf(line, sizeof line, "waiting: %lu of %lu bytes\nlast progress: %lu s ago\n",
                   (unsigned long)state->log.queued_bytes,
                   (unsigned long)CONFIG_CRUX_LOG_FILE_QUEUE_BYTES,
                   (unsigned long)(state->log.progress_age_ms / 1000u));
    return say(call, line);
}

static crux_cli_result_t status(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                void *context)
{
    log_file_state_t state;
    unsigned int files = 0u;
    uint64_t bytes = 0u;
    char line[LINE_SIZE];

    (void)argc;
    (void)argv;
    (void)context;
    crux_framework_log_file_state(&state);

    const crux_cli_result_t result = say_state(call, &state);

    if (result != CRUX_CLI_OK) {
        return result;
    }
    /* Last, because the listing waits with a file system that hangs. */
    if (!crux_framework_log_file_usage(&files, &bytes)) {
        return say(call, "files: not readable\n");
    }
    (void)snprintf(line, sizeof line, "files: %u, %lu of %lu bytes\n", files, (unsigned long)bytes,
                   FILES_MAX_BYTES);
    return say(call, line);
}

/* log file */

/* A security event in the name of the session. */
static void record(crux_cli_call_t *call, uint16_t id, bool succeeded, const char *subject)
{
    const crux_access_session_t session = crux_cli_session(call);
    char user[CRUX_ACCESS_NAME_SIZE] = "";
    crux_security_event_t event = {
        .id = (crux_security_event_id_t)id,
        .result = succeeded ? CRUX_SECURITY_EVENT_OK : CRUX_SECURITY_EVENT_FAILED,
        .subject = subject,
    };

    if (crux_access_session_user(session, user, sizeof user) == CRUX_ACCESS_OK) {
        event.user = user;
    }
    (void)crux_access_session_origin(session, &event.channel, event.source, &event.source_length);
    crux_security_event_emit(&event);
}

/* A change of a setting: its key and the word of the new value for the event, and the answer. */
typedef struct {
    const char *key;
    const char *value;
    const char *done;
} change_t;

/* Record a change of a setting, and say what came of it. */
static crux_cli_result_t changed(crux_cli_call_t *call, log_file_result_t result, change_t change)
{
    char subject[LINE_SIZE];

    if (result == LOG_FILE_BUSY) {
        return refuse(call, "busy, try again\n");
    }
    (void)snprintf(subject, sizeof subject, "%s:%s", change.key, change.value);
    record(call, FRAMEWORK_EVENT_LOG_CHANGED, result == LOG_FILE_DONE, subject);
    if (result == LOG_FILE_DONE) {
        return say(call, change.done);
    }
    if (result == LOG_FILE_NOT_SAVED) {
        return refuse(call, "changed, but not saved: a restart brings the old setting back\n");
    }
    return CRUX_CLI_ERR_FAILED;
}

static crux_cli_result_t enable(crux_cli_call_t *call, bool enabled)
{
    const log_file_result_t result = crux_framework_log_file_enable(enabled);
    char done[LINE_SIZE] = "file log off\n";
    log_file_state_t state;

    if (enabled) {
        crux_framework_log_file_state(&state);
        if (state.obstacle != NULL) {
            (void)snprintf(done, sizeof done, "file log on, but it cannot run: %s\n",
                           state.obstacle);
        } else {
            (void)snprintf(done, sizeof done, "file log on\n");
        }
    }
    return changed(call, result,
                   (change_t){
                       .key = LOG_FILE_KEY_ENABLED,
                       .value = enabled ? "on" : "off",
                       .done = done,
                   });
}

static crux_cli_result_t set_level(crux_cli_call_t *call, const char *name)
{
    char done[LINE_SIZE];

    for (size_t index = 0u; index < LEVELS; index++) {
        if (strcmp(name, levels[index].name) == 0) {
            (void)snprintf(done, sizeof done, "file log level %s\n", levels[index].name);
            return changed(call, crux_framework_log_file_level(levels[index].level),
                           (change_t){
                               .key = LOG_FILE_KEY_LEVEL,
                               .value = levels[index].name,
                               .done = done,
                           });
        }
    }
    return CRUX_CLI_ERR_USAGE;
}

static crux_cli_result_t clear(crux_cli_call_t *call)
{
    log_file_cleared_t cleared;
    char line[LINE_SIZE];
    const log_file_result_t result = crux_framework_log_file_clear(&cleared);

    if (result == LOG_FILE_BUSY) {
        return refuse(call, "busy, try again\n");
    }
    record(call, FRAMEWORK_EVENT_LOG_CLEARED, result == LOG_FILE_DONE, NULL);
    if (cleared.left > 0u) {
        (void)snprintf(line, sizeof line,
                       "log files removed: %u\nleft: %u, in use or not removable\n",
                       cleared.removed, cleared.left);
    } else {
        (void)snprintf(line, sizeof line, "log files removed: %u\n", cleared.removed);
    }
    return result == LOG_FILE_DONE ? say(call, line) : refuse(call, line);
}

static crux_cli_result_t file(crux_cli_call_t *call, size_t argc, const char *const *argv,
                              void *context)
{
    (void)context;
    if (argc == 2u && strcmp(argv[0], "level") == 0) {
        return set_level(call, argv[1]);
    }
    if (argc == 1u && strcmp(argv[0], "on") == 0) {
        return enable(call, true);
    }
    if (argc == 1u && strcmp(argv[0], "off") == 0) {
        return enable(call, false);
    }
    if (argc == 1u && strcmp(argv[0], "clear") == 0) {
        return clear(call);
    }
    return CRUX_CLI_ERR_USAGE;
}

const crux_cli_command_t crux_framework_log_file_commands[LOG_FILE_COMMAND_COUNT] = {
    CRUX_CLI_COMMAND("log status", "state, losses and sizes of the log files",
                     CRUX_CLI_PERMISSION(MANAGEMENT_PERMISSION_STATUS_READ), 0, 0,
                     CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH, status, NULL),
    CRUX_CLI_COMMAND("log file", "on | off | level <error|warn|info|debug> | clear",
                     CRUX_CLI_PERMISSION(MANAGEMENT_PERMISSION_ACCESS_MANAGE), 1, 2,
                     CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH, file, NULL),
};
