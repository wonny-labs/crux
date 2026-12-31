/* SPDX-License-Identifier: Apache-2.0 */

/* The commands of the file log (framework/src/log_file_commands.h): who may run them, what they
 * ask for, what they answer, and the security event of each change. What they ask is a fake of
 * framework/src/log_file_start.h; the registry, which checks the permission and the number of
 * arguments before a handler runs, is Crux's own and not in this program. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "framework_events.h"
#include "log_file_commands.h"
#include "log_file_start.h"

#include <crux/access.h>
#include <crux/cli.h>
#include <crux/logging.h>
#include <crux/security_event.h>

static int failures;
static int checks;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

static struct {
    log_file_result_t result;
    log_file_state_t state;
    int enables;
    bool enabled;
    int levels;
    crux_log_level_t level;
    int clears;
    unsigned int removed;
    unsigned int left;
    char output[1024];
    int events;
    crux_security_event_t event;
    char event_user[CRUX_ACCESS_NAME_SIZE];
    char event_subject[64];
    int lines;
    int lines_at_enable;
    crux_log_level_t line_level;
    char line[CRUX_LOG_TEXT_MAX + 1];
    bool no_user;
} fake;

log_file_result_t crux_framework_log_file_enable(bool enabled)
{
    fake.enables++;
    fake.lines_at_enable = fake.lines;
    fake.enabled = enabled;
    return fake.result;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the contract fixes this signature.
crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    CHECK(strcmp(tag, "framework") == 0);
    fake.lines++;
    fake.line_level = level;
    (void)snprintf(fake.line, sizeof fake.line, "%s", text);
    return CRUX_OK;
}

log_file_result_t crux_framework_log_file_level(crux_log_level_t level)
{
    fake.levels++;
    fake.level = level;
    return fake.result;
}

log_file_result_t crux_framework_log_file_clear(log_file_cleared_t *cleared)
{
    fake.clears++;
    cleared->removed = fake.removed;
    cleared->left = fake.left;
    return fake.result;
}

void crux_framework_log_file_state(log_file_state_t *state)
{
    *state = fake.state;
}

crux_access_session_t crux_cli_session(const crux_cli_call_t *call)
{
    (void)call;
    return (crux_access_session_t){7u};
}

crux_cli_result_t crux_cli_write(crux_cli_call_t *call, const void *data, size_t length)
{
    const size_t used = strlen(fake.output);

    (void)call;
    (void)snprintf(&fake.output[used], sizeof fake.output - used, "%.*s", (int)length,
                   (const char *)data);
    return CRUX_CLI_OK;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the contract fixes this signature.
crux_access_result_t crux_access_session_origin(crux_access_session_t session, uint8_t *channel,
                                                uint8_t source[16], uint8_t *source_length)
{
    CHECK(session.value == 7u);
    *channel = 3u;
    source[0] = 192u;
    *source_length = 4u;
    return CRUX_ACCESS_OK;
}

crux_access_result_t crux_access_session_user(crux_access_session_t session, char *name,
                                              size_t size)
{
    CHECK(session.value == 7u);
    if (fake.no_user) {
        return CRUX_ACCESS_ERR_SESSION_INVALID;
    }
    (void)snprintf(name, size, "operator");
    return CRUX_ACCESS_OK;
}

void crux_security_event_emit(const crux_security_event_t *event)
{
    fake.events++;
    fake.event = *event;
    (void)snprintf(fake.event_user, sizeof fake.event_user, "%s", event->user);
    (void)snprintf(fake.event_subject, sizeof fake.event_subject, "%s",
                   event->subject != NULL ? event->subject : "");
}

static const crux_cli_command_t *command(const char *name)
{
    for (size_t index = 0; index < LOG_FILE_COMMAND_COUNT; index++) {
        if (strcmp(crux_framework_log_file_commands[index].name, name) == 0) {
            return &crux_framework_log_file_commands[index];
        }
    }
    CHECK(false);
    return &crux_framework_log_file_commands[0];
}

static crux_cli_result_t type(const char *name, const char *first, const char *second)
{
    const char *const arguments[] = {first, second};
    const size_t count = first == NULL ? 0u : second == NULL ? 1u : 2u;
    const crux_cli_command_t *found = command(name);

    fake.output[0] = '\0';
    fake.events = 0;
    return found->handler(NULL, count, arguments, found->context);
}

static crux_cli_result_t log_file(const char *first, const char *second)
{
    return type("log file", first, second);
}

static bool event_was(uint16_t id, crux_security_event_result_t result, const char *subject)
{
    return fake.events == 1 && fake.event.id == id && fake.event.result == result &&
           strcmp(fake.event_subject, subject) == 0 && strcmp(fake.event_user, "operator") == 0 &&
           fake.event.channel == 3u && fake.event.source_length == 4u &&
           fake.event.source[0] == 192u;
}

static void each_command_has_its_permission_on_both_command_lines(void)
{
    const uint8_t both = CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH;
    const crux_cli_command_t *status = command("log status");
    const crux_cli_command_t *file = command("log file");

    CHECK(status->access_class == CRUX_CLI_ACCESS_PERMISSION);
    CHECK(status->permission != NULL && strcmp(status->permission, "status.read") == 0);
    CHECK(status->min_args == 0u && status->max_args == 0u && status->flags == both);
    CHECK(file->access_class == CRUX_CLI_ACCESS_PERMISSION);
    CHECK(file->permission != NULL && strcmp(file->permission, "access.manage") == 0);
    CHECK(file->min_args == 1u && file->max_args == 2u && file->flags == both);
}

static void on_and_off_answer_and_leave_an_event(void)
{
    memset(&fake, 0, sizeof fake);
    CHECK(log_file("off", NULL) == CRUX_CLI_OK && fake.enables == 1 && !fake.enabled);
    CHECK(strcmp(fake.output, "file log off\n") == 0);
    CHECK(event_was(FRAMEWORK_EVENT_LOG_CHANGED, CRUX_SECURITY_EVENT_OK, "log.file.enabled:off"));
    CHECK(log_file("on", NULL) == CRUX_CLI_OK && fake.enables == 2 && fake.enabled);
    CHECK(strcmp(fake.output, "file log on\n") == 0);
    CHECK(event_was(FRAMEWORK_EVENT_LOG_CHANGED, CRUX_SECURITY_EVENT_OK, "log.file.enabled:on"));
}

/* The event comes when the file log has stopped, so the files need a line of their own before. */
static void the_log_says_who_asked_for_off_before_it_stops(void)
{
    memset(&fake, 0, sizeof fake);
    CHECK(log_file("off", NULL) == CRUX_CLI_OK && fake.lines_at_enable == 1 && fake.lines == 1);
    CHECK(fake.line_level == CRUX_LOG_WARN);
    CHECK(strcmp(fake.line, "file log off requested user=operator") == 0);
    CHECK(log_file("on", NULL) == CRUX_CLI_OK && fake.lines == 1);
    fake.no_user = true;
    CHECK(log_file("off", NULL) == CRUX_CLI_OK && fake.lines == 2);
    CHECK(strcmp(fake.line, "file log off requested") == 0);
}

static void on_says_what_is_in_its_way(void)
{
    memset(&fake, 0, sizeof fake);
    fake.state.obstacle = "volume too small";
    CHECK(log_file("on", NULL) == CRUX_CLI_OK);
    CHECK(strcmp(fake.output, "file log on, but it cannot run: volume too small\n") == 0);
}

static void a_level_is_one_of_four_words(void)
{
    static const struct {
        const char *word;
        crux_log_level_t level;
        const char *subject;
    } levels[] = {{"error", CRUX_LOG_ERROR, "log.file.level:error"},
                  {"warn", CRUX_LOG_WARN, "log.file.level:warn"},
                  {"info", CRUX_LOG_INFO, "log.file.level:info"},
                  {"debug", CRUX_LOG_DEBUG, "log.file.level:debug"}};

    memset(&fake, 0, sizeof fake);
    for (size_t index = 0; index < sizeof levels / sizeof levels[0]; index++) {
        CHECK(log_file("level", levels[index].word) == CRUX_CLI_OK);
        CHECK(fake.levels == (int)index + 1 && fake.level == levels[index].level);
        CHECK(
            event_was(FRAMEWORK_EVENT_LOG_CHANGED, CRUX_SECURITY_EVENT_OK, levels[index].subject));
    }
    CHECK(strcmp(fake.output, "file log level debug\n") == 0);
}

static void anything_else_is_a_usage_error_and_changes_nothing(void)
{
    static const char *const wrong[][2] = {
        {"level", NULL}, {"level", "off"}, {"level", "INFO"}, {"level", ""}, {"on", "now"},
        {"off", "now"},  {"clear", "all"}, {"status", NULL},  {"", NULL},    {"info", "level"}};

    memset(&fake, 0, sizeof fake);
    for (size_t index = 0; index < sizeof wrong / sizeof wrong[0]; index++) {
        CHECK(log_file(wrong[index][0], wrong[index][1]) == CRUX_CLI_ERR_USAGE);
        CHECK(fake.events == 0 && fake.output[0] == '\0');
    }
    CHECK(fake.enables == 0 && fake.levels == 0 && fake.clears == 0);
}

static void a_change_that_did_not_happen_or_was_not_saved_fails(void)
{
    memset(&fake, 0, sizeof fake);
    fake.result = LOG_FILE_BUSY;
    CHECK(log_file("off", NULL) == CRUX_CLI_ERR_FAILED);
    CHECK(strcmp(fake.output, "busy, try again\n") == 0 && fake.events == 0);
    fake.result = LOG_FILE_NOT_SAVED;
    CHECK(log_file("off", NULL) == CRUX_CLI_ERR_FAILED);
    CHECK(strcmp(fake.output, "changed, but not saved: a restart brings the old setting back\n") ==
          0);
    CHECK(
        event_was(FRAMEWORK_EVENT_LOG_CHANGED, CRUX_SECURITY_EVENT_FAILED, "log.file.enabled:off"));
    fake.result = LOG_FILE_FAILED;
    CHECK(log_file("level", "warn") == CRUX_CLI_ERR_FAILED && fake.output[0] == '\0');
    CHECK(
        event_was(FRAMEWORK_EVENT_LOG_CHANGED, CRUX_SECURITY_EVENT_FAILED, "log.file.level:warn"));
}

static void a_clear_says_what_it_removed(void)
{
    memset(&fake, 0, sizeof fake);
    fake.removed = 8u;
    CHECK(log_file("clear", NULL) == CRUX_CLI_OK && fake.clears == 1);
    CHECK(strcmp(fake.output, "log files removed: 8\n") == 0);
    CHECK(event_was(FRAMEWORK_EVENT_LOG_CLEARED, CRUX_SECURITY_EVENT_OK, ""));
    fake.result = LOG_FILE_INCOMPLETE;
    fake.removed = 7u;
    fake.left = 1u;
    CHECK(log_file("clear", NULL) == CRUX_CLI_ERR_FAILED);
    CHECK(strcmp(fake.output, "log files removed: 7\nleft: 1, in use or not removable\n") == 0);
    CHECK(event_was(FRAMEWORK_EVENT_LOG_CLEARED, CRUX_SECURITY_EVENT_FAILED, ""));
    fake.result = LOG_FILE_BUSY;
    CHECK(log_file("clear", NULL) == CRUX_CLI_ERR_FAILED && fake.events == 0);
    fake.result = LOG_FILE_INCOMPLETE;
    fake.removed = 64u;
    fake.left = 0u;
    CHECK(log_file("clear", NULL) == CRUX_CLI_ERR_FAILED);
    CHECK(strcmp(fake.output, "log files removed: 64\nmore are left, repeat it\n") == 0);
    fake.result = LOG_FILE_FAILED;
    fake.removed = 0u;
    fake.left = 0u;
    CHECK(log_file("clear", NULL) == CRUX_CLI_ERR_FAILED && fake.events == 1);
}

/* This program has no fake of Crux File, so it links only while the commands ask the volume for
 * nothing. */
static void the_status_shows_the_state_the_losses_and_the_sizes(void)
{
    memset(&fake, 0, sizeof fake);
    fake.state = (log_file_state_t){.enabled = true,
                                    .level = CRUX_LOG_INFO,
                                    .log = {.state = CRUX_LOG_FILE_RUNNING,
                                            .messages_written = 1200u,
                                            .messages_dropped = 7u,
                                            .queued_bytes = 512u,
                                            .progress_age_ms = 3999u}};
    CHECK(type("log status", NULL, NULL) == CRUX_CLI_OK && fake.events == 0);
    CHECK(strcmp(fake.output, "file log: running\n"
                              "last error: none\n"
                              "level: info\n"
                              "messages written: 1200\n"
                              "messages dropped: 7\n"
                              "waiting: 512 of 8192 bytes\n"
                              "last progress: 3 s ago\n"
                              "files: at most 8 of 65536 bytes each\n") == 0);
}

static bool status_has(const char *line)
{
    (void)type("log status", NULL, NULL);
    return strstr(fake.output, line) != NULL;
}

static void the_status_says_why_nothing_is_written(void)
{
    memset(&fake, 0, sizeof fake);
    fake.state.level = CRUX_LOG_WARN;
    CHECK(status_has("file log: off, turned off\n") && status_has("level: warn\n"));
    fake.state.enabled = true;
    CHECK(status_has("file log: off\n"));
    fake.state.obstacle = "storage not available";
    CHECK(status_has("file log: off, storage not available\n"));
    fake.state.obstacle = NULL;
    fake.state.log.state = CRUX_LOG_FILE_WAITING;
    CHECK(status_has("file log: waiting\n") && status_has("last error: none\n"));
    fake.state.log.error = CRUX_FILE_ERR_INVALID_STATE;
    CHECK(status_has("last error: a log file is in use\n"));
    fake.state.log.error = CRUX_FILE_ERR_NO_RESOURCES;
    CHECK(status_has("last error: too many open files\n"));
    fake.state.log.error = CRUX_FILE_ERR_NOT_READY;
    CHECK(status_has("last error: files not available\n"));
    fake.state.log.state = CRUX_LOG_FILE_FAILED;
    fake.state.log.error = CRUX_FILE_ERR_NO_SPACE;
    CHECK(status_has("file log: failed\n") && status_has("last error: volume full\n"));
    fake.state.log.error = CRUX_FILE_PARTIAL;
    CHECK(status_has("last error: volume full\n"));
    fake.state.log.error = CRUX_FILE_ERR_IO;
    CHECK(status_has("last error: read or write failed (-8)\n"));
}

int main(void)
{
    each_command_has_its_permission_on_both_command_lines();
    on_and_off_answer_and_leave_an_event();
    the_log_says_who_asked_for_off_before_it_stops();
    on_says_what_is_in_its_way();
    a_level_is_one_of_four_words();
    anything_else_is_a_usage_error_and_changes_nothing();
    a_change_that_did_not_happen_or_was_not_saved_fails();
    a_clear_says_what_it_removed();
    the_status_shows_the_state_the_losses_and_the_sizes();
    the_status_says_why_nothing_is_written();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
