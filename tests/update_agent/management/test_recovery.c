/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The command that asks the bootloader for serial recovery (update_agent_recovery_cli.c), on the
 * real command line registry with its scripted access control. The port that stores the request and
 * the event port are recording fakes here.
 */
#include "cli_session_test.h"
#include "update_agent_management_port.h"
#include "update_agent_recovery.h"

#include <crux/update_agent_cli.h>

#include <string.h>

/* ---- the fakes ------------------------------------------------------------------------------- */

static bool store_works;
static unsigned requests;

bool crux_update_recovery_port_request(void)
{
    ++requests;
    return store_works;
}

static unsigned events;
static crux_update_management_event_t last_event;
static crux_update_management_actor_t last_actor;
static crux_update_result_t last_reason;
static unsigned requests_at_event;

void crux_update_management_port_event(crux_update_management_event_t event,
                                       const crux_update_management_actor_t *actor,
                                       crux_update_result_t reason, const char *area)
{
    ++events;
    last_event = event;
    last_actor = *actor;
    last_reason = reason;
    requests_at_event = requests;
    CHECK(area == NULL);
}

static crux_access_channel_t own_channel;

/* The command line's fake Access has no origin. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): crux/access.h fixes this signature
crux_access_result_t crux_access_session_origin(crux_access_session_t session, uint8_t *channel,
                                                uint8_t source[16], uint8_t *source_length)
{
    CHECK(session.value == CLI_FAKE_ACCESS_SESSION.value);
    memset(source, 0, 16u);
    source[0] = 192u;
    *channel = (uint8_t)own_channel;
    *source_length = 4u;
    return CRUX_ACCESS_OK;
}

/* Runs after the registry's own permission check, and takes the permission away before the command
 * starts. */
static bool withdraw_the_permission(const crux_cli_command_t *command)
{
    (void)command;
    cli_fake_access.check_result = CRUX_ACCESS_ERR_DENIED;
    return true;
}

/* ---- the cases ------------------------------------------------------------------------------- */

static void start(crux_cli_guard_t guard)
{
    static const crux_cli_command_t *tables[1] = {crux_update_recovery_commands};
    static const size_t counts[1] = {UPDATE_RECOVERY_COMMAND_COUNT};

    cli_test_begin();
    if (guard != NULL) {
        CHECK(crux_cli_set_guard(guard) == CRUX_CLI_OK);
    }
    CHECK(crux_cli_init(tables, counts, 1u) == CRUX_CLI_OK);
    own_channel = CRUX_ACCESS_CHANNEL_SSH;
    store_works = true;
    requests = 0u;
    events = 0u;
}

static int run(const char *line)
{
    int status = -1;
    cli_test_output_clear();
    CHECK(cli_test_exec(line, own_channel, &status) == CRUX_CLI_OK);
    return status;
}

static bool said(const char *text)
{
    return strstr(cli_test_output(), text) != NULL;
}

static void without_the_word_yes_nothing_is_requested(void)
{
    static const char *const lines[] = {"update recovery", "update recovery no",
                                        "update recovery YES", "update recovery \"\""};

    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
        start(NULL);
        cli_test_grant(CRUX_UPDATE_PERMISSION_INSTALL);
        CHECK(run(lines[i]) == 1);
        CHECK(said("without a login"));
        CHECK(said("also an older one if the bootloader does not check the security counter"));
        CHECK(said("update recovery yes"));
        CHECK(requests == 0u);
        CHECK(events == 0u);
    }
}

static void a_confirmed_request_is_stored_and_recorded(void)
{
    static const crux_access_channel_t channels[] = {CRUX_ACCESS_CHANNEL_SSH,
                                                     CRUX_ACCESS_CHANNEL_SERIAL};

    for (size_t i = 0; i < sizeof(channels) / sizeof(channels[0]); ++i) {
        start(NULL);
        own_channel = channels[i];
        cli_test_grant(CRUX_UPDATE_PERMISSION_INSTALL);
        CHECK(run("update recovery yes") == 0);
        CHECK(said("serial recovery requested: it opens at the next restart"));
        CHECK(requests == 1u);
        CHECK(events == 1u);
        CHECK(requests_at_event == 1u);
        CHECK(last_event == CRUX_UPDATE_MANAGEMENT_EVENT_RECOVERY_REQUESTED);
        CHECK(last_reason == CRUX_UPDATE_OK);
        CHECK_TEXT(last_actor.user, "alice");
        CHECK(last_actor.channel == (uint8_t)channels[i]);
        CHECK(last_actor.address_length == 4u && last_actor.address[0] == 192u);
    }
}

static void a_request_that_cannot_be_stored_fails_and_is_recorded(void)
{
    start(NULL);
    cli_test_grant(CRUX_UPDATE_PERMISSION_INSTALL);
    store_works = false;
    CHECK(run("update recovery yes") == 1);
    CHECK(said("failed: the request could not be stored"));
    CHECK(!said("serial recovery requested"));
    CHECK(events == 1u);
    CHECK(last_event == CRUX_UPDATE_MANAGEMENT_EVENT_RECOVERY_REQUESTED);
    CHECK(last_reason == CRUX_UPDATE_ERR_IO);
    CHECK_TEXT(last_actor.user, "alice");
}

static void only_a_session_that_may_install_can_ask(void)
{
    start(NULL);
    cli_test_grant(CRUX_UPDATE_PERMISSION_READ);
    CHECK(run("update recovery yes") != 0);
    CHECK(!said("recovery requested"));
    CHECK(requests == 0u);
    CHECK(events == 0u);
}

static void the_command_checks_the_permission_itself(void)
{
    static const char *const lines[] = {"update recovery", "update recovery yes"};

    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
        start(withdraw_the_permission);
        cli_test_grant(CRUX_UPDATE_PERMISSION_INSTALL);
        CHECK(run(lines[i]) == 1);
        CHECK(said("permission denied"));
        CHECK(!said("without a login"));
        CHECK(cli_fake_access.check_calls == 2u);
        CHECK(requests == 0u);
        CHECK(events == 0u);
    }
}

int main(void)
{
    without_the_word_yes_nothing_is_requested();
    a_confirmed_request_is_stored_and_recorded();
    a_request_that_cannot_be_stored_fails_and_is_recorded();
    only_a_session_that_may_install_can_ask();
    the_command_checks_the_permission_itself();
    return cli_test_finish("the request for serial recovery");
}
