/* SPDX-License-Identifier: Apache-2.0 */
/* crux_cli_set_guard(): one hook that runs after every other check and can only refuse. */
#include "cli_session_test.h"

#define BOTH (CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH)

static unsigned handler_runs;
static unsigned guard_calls;
static unsigned runs_at_guard;
static const crux_cli_command_t *guarded;
static bool allow;

static crux_cli_result_t handler(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                 void *context)
{
    (void)call;
    (void)argc;
    (void)argv;
    (void)context;
    handler_runs += 1;
    return CRUX_CLI_OK;
}

static bool guard(const crux_cli_command_t *command)
{
    guard_calls += 1;
    runs_at_guard = handler_runs;
    guarded = command;
    return allow;
}

static bool other_guard(const crux_cli_command_t *command)
{
    (void)command;
    return true;
}

static const crux_cli_command_t table[] = {
    CRUX_CLI_COMMAND("pump start", "start one pump", CRUX_CLI_PERMISSION("app.write"), 1, 1, BOTH,
                     handler, NULL),
    CRUX_CLI_COMMAND("pump local", "serial only", CRUX_CLI_SESSION_ONLY, 0, 0,
                     CRUX_CLI_CHANNEL_SERIAL, handler, NULL),
    CRUX_CLI_COMMAND("pump ask", "reads a prompt", CRUX_CLI_SESSION_ONLY, 0, 0,
                     BOTH | CRUX_CLI_FLAG_INTERACTIVE, handler, NULL),
};

/* A ready registry behind the guard, and a session with the permission. */
static void begin(void)
{
    static const crux_cli_command_t *const tables[] = {table};
    static const size_t counts[] = {sizeof(table) / sizeof(table[0])};
    cli_test_begin();
    CHECK(crux_cli_set_guard(guard) == CRUX_CLI_OK);
    CHECK(crux_cli_init(tables, counts, 1) == CRUX_CLI_OK);
    cli_test_grant("app.write");
    handler_runs = 0;
    guard_calls = 0;
    runs_at_guard = 99;
    guarded = NULL;
    allow = true;
}

static int exec(const char *line)
{
    int status = -1;
    cli_test_output_clear();
    CHECK(cli_test_exec(line, CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
    return status;
}

static void set_once_and_before_init(void)
{
    cli_test_begin();
    CHECK(crux_cli_set_guard(NULL) == CRUX_CLI_ERR_INVALID_ARGUMENT);
    /* A refused NULL leaves the place free. */
    CHECK(crux_cli_set_guard(guard) == CRUX_CLI_OK);
    CHECK(crux_cli_set_guard(other_guard) == CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(crux_cli_set_guard(guard) == CRUX_CLI_ERR_INVALID_ARGUMENT);

    /* A second set changed nothing: the first guard is asked. */
    begin();
    allow = false;
    CHECK(crux_cli_set_guard(other_guard) == CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(exec("pump start 1") == 1);
    CHECK(guard_calls == 1);

    /* After init it is too late, with or without a guard. */
    cli_test_begin();
    CHECK(crux_cli_init(NULL, NULL, 0) == CRUX_CLI_OK);
    CHECK(crux_cli_set_guard(guard) == CRUX_CLI_ERR_INVALID_ARGUMENT);
}

static void an_allowed_command_runs_after_the_guard(void)
{
    begin();
    CHECK(exec("pump start 1") == 0);
    CHECK(guard_calls == 1);
    CHECK(runs_at_guard == 0);
    CHECK(handler_runs == 1);
    CHECK(guarded == &table[0]);

    /* The built-ins pass through it too, so a guard must allow what it does not know. */
    CHECK(exec("help") == 0);
    CHECK(guard_calls == 2);
    CHECK(guarded == crux_cli_registry_at(0));
}

static void a_refusal_answers_service_unavailable(void)
{
    begin();
    allow = false;
    CHECK(exec("pump start 1") == 1);
    CHECK_TEXT(cli_test_output(), "service unavailable\n");
    CHECK(handler_runs == 0);

    /* The session goes on, and the next call asks again. */
    cli_test_output_clear();
    CHECK(cli_test_session("pump local\n", false, CRUX_ACCESS_CHANNEL_SERIAL) ==
          CRUX_CLI_ERR_OUTPUT);
    CHECK_TEXT(cli_test_output(), "> service unavailable\n> ");
    CHECK(guard_calls == 2);
    allow = true;
    CHECK(exec("pump start 1") == 0);
    CHECK(handler_runs == 1);

    /* help lists a command whatever the guard would say about it. */
    CHECK(exec("help") == 0);
    CHECK(strstr(cli_test_output(), "pump start - start one pump") != NULL);
}

/* The guard sees only a call that every other check let through, so it cannot grant one and its
 * answer cannot reveal a command to a session that may not see it. */
static void every_other_check_comes_first(void)
{
    begin();
    CHECK(exec("pump stop") == 127);
    CHECK(exec("pump local") == 127);
    CHECK_TEXT(cli_test_output(), "unknown command\n");
    CHECK(exec("pump ask") == 2);
    CHECK_TEXT(cli_test_output(), "not available for exec\n");
    CHECK(exec("pump start") == 2);
    CHECK(exec("pump start 1 2") == 2);
    CHECK(guard_calls == 0);

    begin();
    cli_fake_access.must_change = true;
    CHECK(exec("pump start 1") == 127);
    CHECK(guard_calls == 0);

    begin();
    cli_fake_access.grant_count = 0;
    CHECK(exec("pump start 1") == 127);
    CHECK_TEXT(cli_test_output(), "unknown command\n");
    CHECK(guard_calls == 0);
    CHECK(handler_runs == 0);
}

int main(void)
{
    set_once_and_before_init();
    an_allowed_command_runs_after_the_guard();
    a_refusal_answers_service_unavailable();
    every_other_check_comes_first();
    return cli_test_finish("cli guard");
}
