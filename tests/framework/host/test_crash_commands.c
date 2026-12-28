/* SPDX-License-Identifier: Apache-2.0 */

/* The commands of the stored crash records (framework/src/crash_commands.h): who may run them, what
 * they answer, and the security event of a clear. The store is a fake of
 * framework/src/crash_store.h; the registry, which checks the permission and the number of
 * arguments before a handler runs, is Crux's own and not in this program. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "crash_commands.h"
#include "crash_store.h"
#include "framework_events.h"

#include <crux/access.h>
#include <crux/cli.h>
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

static crux_cli_result_t type(const char *name);

static struct {
    crash_store_result_t result;
    unsigned long last; /* records 1 to last are stored */
    unsigned long fails_after;
    bool list_again; /* another session lists while this one does */
    unsigned removed;
    unsigned left;
    int clears;
    int listed;
    crux_cli_result_t write_result;
    char output[2048];
    int events;
    crux_security_event_t event;
    char event_user[CRUX_ACCESS_NAME_SIZE];
} fake;

crash_store_result_t crux_framework_crash_store_clear(crash_store_cleared_t *cleared)
{
    fake.clears++;
    *cleared = (crash_store_cleared_t){fake.removed, fake.left};
    return fake.result;
}

crash_store_result_t crux_framework_crash_store_next(unsigned long after,
                                                     crash_store_entry_t *entry)
{
    fake.listed++;
    entry->number = 0u;
    if (fake.fails_after != 0u && after >= fake.fails_after) {
        return CRASH_STORE_FAILED;
    }
    if (fake.result != CRASH_STORE_DONE || after >= fake.last) {
        return fake.result;
    }
    entry->number = after + 1u;
    entry->bytes = 1000u + after;
    (void)snprintf(entry->text, sizeof entry->text, "crux crash record 1\nreason=%lu\nend\n",
                   after);
    return CRASH_STORE_DONE;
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
    if (fake.list_again) {
        fake.list_again = false;
        CHECK(type("crash list") == CRUX_CLI_ERR_FAILED);
        CHECK(strstr(fake.output, "busy, try again\n") != NULL);
    }
    (void)snprintf(&fake.output[used], sizeof fake.output - used, "%.*s", (int)length,
                   (const char *)data);
    return fake.write_result;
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
    (void)snprintf(name, size, "operator");
    return CRUX_ACCESS_OK;
}

void crux_security_event_emit(const crux_security_event_t *event)
{
    fake.events++;
    fake.event = *event;
    (void)snprintf(fake.event_user, sizeof fake.event_user, "%s", event->user);
}

static const crux_cli_command_t *command(const char *name)
{
    for (size_t index = 0; index < CRASH_COMMAND_COUNT; index++) {
        if (strcmp(crux_framework_crash_commands[index].name, name) == 0) {
            return &crux_framework_crash_commands[index];
        }
    }
    CHECK(false);
    return &crux_framework_crash_commands[0];
}

static crux_cli_result_t type(const char *name)
{
    const crux_cli_command_t *found = command(name);

    fake.output[0] = '\0';
    fake.events = 0;
    return found->handler(NULL, 0u, NULL, found->context);
}

static void only_who_manages_accounts_may_run_them(void)
{
    static const char *const names[] = {"crash list", "crash clear"};

    for (size_t index = 0; index < sizeof names / sizeof names[0]; index++) {
        const crux_cli_command_t *found = command(names[index]);

        CHECK(found->access_class == CRUX_CLI_ACCESS_PERMISSION);
        CHECK(found->permission != NULL && strcmp(found->permission, "access.manage") == 0);
        CHECK(found->min_args == 0u && found->max_args == 0u);
        CHECK(found->flags == (CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH));
    }
}

static void a_list_shows_each_record(void)
{
    memset(&fake, 0, sizeof fake);
    CHECK(type("crash list") == CRUX_CLI_OK);
    CHECK(strcmp(fake.output, "no crash records\n") == 0);
    fake.last = 2u;
    CHECK(type("crash list") == CRUX_CLI_OK && fake.events == 0);
    CHECK(strcmp(fake.output, "crash-1.bin 1000 bytes\ncrux crash record 1\nreason=0\nend\n"
                              "crash-2.bin 1001 bytes\ncrux crash record 1\nreason=1\nend\n") == 0);
}

static void a_list_that_cannot_go_on_fails(void)
{
    memset(&fake, 0, sizeof fake);
    fake.result = CRASH_STORE_BUSY;
    CHECK(type("crash list") == CRUX_CLI_ERR_FAILED);
    CHECK(strcmp(fake.output, "busy, try again\n") == 0);
    fake.result = CRASH_STORE_DONE;
    fake.last = 2u;
    fake.fails_after = 1u;
    CHECK(type("crash list") == CRUX_CLI_ERR_FAILED);
    CHECK(strstr(fake.output, "crash-1.bin") != NULL);
    CHECK(strstr(fake.output, "crash records not readable\n") != NULL);
    /* A session that has ended gets nothing more. */
    fake.fails_after = 0u;
    fake.write_result = CRUX_CLI_ERR_FAILED;
    fake.listed = 0;
    CHECK(type("crash list") == CRUX_CLI_ERR_FAILED && fake.listed == 1);
    /* The next one is served. */
    fake.write_result = CRUX_CLI_OK;
    CHECK(type("crash list") == CRUX_CLI_OK);
}

static void two_lists_do_not_mix(void)
{
    memset(&fake, 0, sizeof fake);
    fake.last = 2u;
    fake.list_again = true;
    CHECK(type("crash list") == CRUX_CLI_OK && !fake.list_again);
    CHECK(strstr(fake.output, "crash-2.bin 1001 bytes\n") != NULL);
}

static bool event_was(crux_security_event_result_t result)
{
    return fake.events == 1 && fake.event.id == FRAMEWORK_EVENT_CRASH_CLEARED &&
           fake.event.result == result && fake.event.subject == NULL &&
           strcmp(fake.event_user, "operator") == 0 && fake.event.channel == 3u &&
           fake.event.source_length == 4u && fake.event.source[0] == 192u;
}

static void a_clear_says_what_it_removed_and_leaves_an_event(void)
{
    memset(&fake, 0, sizeof fake);
    fake.removed = 4u;
    CHECK(type("crash clear") == CRUX_CLI_OK && fake.clears == 1);
    CHECK(strcmp(fake.output, "crash files removed: 4\n") == 0);
    CHECK(event_was(CRUX_SECURITY_EVENT_OK));
    fake.result = CRASH_STORE_INCOMPLETE;
    fake.removed = 3u;
    fake.left = 1u;
    CHECK(type("crash clear") == CRUX_CLI_ERR_FAILED);
    CHECK(strcmp(fake.output, "crash files removed: 3\nleft: 1, in use or not removable\n") == 0);
    CHECK(event_was(CRUX_SECURITY_EVENT_FAILED));
    fake.left = 0u;
    CHECK(type("crash clear") == CRUX_CLI_ERR_FAILED);
    CHECK(strcmp(fake.output, "crash files removed: 3\nmore are left, repeat it\n") == 0);
    fake.result = CRASH_STORE_FAILED;
    CHECK(type("crash clear") == CRUX_CLI_ERR_FAILED);
    CHECK(strcmp(fake.output, "crash files removed: 3\nnot complete, repeat it\n") == 0);
    CHECK(event_was(CRUX_SECURITY_EVENT_FAILED));
    fake.result = CRASH_STORE_BUSY;
    CHECK(type("crash clear") == CRUX_CLI_ERR_FAILED && fake.events == 0);
    CHECK(strcmp(fake.output, "busy, try again\n") == 0);
}

int main(void)
{
    only_who_manages_accounts_may_run_them();
    a_list_shows_each_record();
    a_list_that_cannot_go_on_fails();
    two_lists_do_not_mix();
    a_clear_says_what_it_removed_and_leaves_an_event();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
