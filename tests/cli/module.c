/* SPDX-License-Identifier: Apache-2.0 */
/* crux_cli_check(): the answer of crux_cli_init() for a set of tables, with the table at fault and
 * no change to the registry. A composition uses it to drop one refused module and keep the rest. */
#include "cli_session_test.h"

#define BOTH (CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH)
#define UNTOUCHED ((size_t)99)

static crux_cli_result_t handler(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                 void *context)
{
    (void)call;
    (void)argc;
    (void)argv;
    (void)context;
    return CRUX_CLI_OK;
}

static const crux_cli_command_t pump[] = {
    CRUX_CLI_COMMAND("pump show", "show", CRUX_CLI_SESSION_ONLY, 0, 0, BOTH, handler, NULL),
    CRUX_CLI_COMMAND("pump start", "start", CRUX_CLI_SESSION_ONLY, 0, 0, BOTH, handler, NULL),
};
static const crux_cli_command_t valve[] = {
    CRUX_CLI_COMMAND("valve show", "show", CRUX_CLI_SESSION_ONLY, 0, 0, BOTH, handler, NULL),
};
/* Its second command clashes with the pump table. */
static const crux_cli_command_t rival[] = {
    CRUX_CLI_COMMAND("rival", "one", CRUX_CLI_SESSION_ONLY, 0, 0, BOTH, handler, NULL),
    CRUX_CLI_COMMAND("pump show", "two", CRUX_CLI_SESSION_ONLY, 0, 0, BOTH, handler, NULL),
};
static const crux_cli_command_t shadows_builtin[] = {
    CRUX_CLI_COMMAND("account", "s", CRUX_CLI_SESSION_ONLY, 0, 0, BOTH, handler, NULL),
};
static const crux_cli_command_t no_handler[] = {
    CRUX_CLI_COMMAND("broken", "s", CRUX_CLI_SESSION_ONLY, 0, 0, BOTH, NULL, NULL),
};

static void a_clash_names_the_later_table(void)
{
    const crux_cli_command_t *const tables[] = {pump, valve, rival};
    const size_t counts[] = {2, 1, 2};
    size_t failed = UNTOUCHED;
    crux_cli_test_reset();
    CHECK(crux_cli_check(tables, counts, 3, &failed) == CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(failed == 2);
    CHECK(!crux_cli_registry_ready());

    const crux_cli_command_t *const reversed[] = {rival, valve, pump};
    const size_t reversed_counts[] = {2, 1, 2};
    failed = UNTOUCHED;
    CHECK(crux_cli_check(reversed, reversed_counts, 3, &failed) == CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(failed == 2);

    /* Both commands of the pair in one table: that table. */
    const crux_cli_command_t twice[] = {pump[0], pump[0]};
    const crux_cli_command_t *const inside[] = {valve, twice};
    const size_t inside_counts[] = {1, 2};
    failed = UNTOUCHED;
    CHECK(crux_cli_check(inside, inside_counts, 2, &failed) == CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(failed == 1);
}

static void the_first_refused_table_is_named(void)
{
    const crux_cli_command_t *const tables[] = {pump, shadows_builtin, no_handler};
    const size_t counts[] = {2, 1, 1};
    size_t failed = UNTOUCHED;
    CHECK(crux_cli_check(tables, counts, 3, &failed) == CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(failed == 1);

    const crux_cli_command_t *const invalid_first[] = {no_handler, shadows_builtin};
    const size_t invalid_first_counts[] = {1, 1};
    failed = UNTOUCHED;
    CHECK(crux_cli_check(invalid_first, invalid_first_counts, 2, &failed) ==
          CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(failed == 0);

    /* A table that is missing altogether, after one that is wrong and after one that is right. */
    const crux_cli_command_t *const missing[] = {no_handler, NULL};
    const size_t missing_counts[] = {1, 1};
    failed = UNTOUCHED;
    CHECK(crux_cli_check(missing, missing_counts, 2, &failed) == CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(failed == 0);
    const crux_cli_command_t *const missing_alone[] = {pump, NULL};
    const size_t missing_alone_counts[] = {2, 1};
    failed = UNTOUCHED;
    CHECK(crux_cli_check(missing_alone, missing_alone_counts, 2, &failed) ==
          CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(failed == 1);

    /* An empty table before the refused one still counts as a table. */
    const crux_cli_command_t *const after_empty[] = {NULL, pump, no_handler};
    const size_t after_empty_counts[] = {0, 2, 1};
    failed = UNTOUCHED;
    CHECK(crux_cli_check(after_empty, after_empty_counts, 3, &failed) ==
          CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(failed == 2);
}

static void bad_arguments_name_no_table(void)
{
    const crux_cli_command_t *const tables[] = {pump};
    const size_t counts[] = {2};
    size_t failed = UNTOUCHED;
    CHECK(crux_cli_check(NULL, counts, 1, &failed) == CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(failed == 1);
    failed = UNTOUCHED;
    CHECK(crux_cli_check(tables, NULL, 1, &failed) == CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(failed == 1);

    /* A caller that needs only the answer passes no place for the table. */
    const crux_cli_command_t *const refused[] = {no_handler};
    const size_t refused_counts[] = {1};
    CHECK(crux_cli_check(refused, refused_counts, 1, NULL) == CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(crux_cli_check(NULL, counts, 1, NULL) == CRUX_CLI_ERR_INVALID_ARGUMENT);
}

static void an_accepted_set_changes_nothing(void)
{
    const crux_cli_command_t *const tables[] = {pump, valve};
    const size_t counts[] = {2, 1};
    size_t failed = UNTOUCHED;
    int status = -1;
    cli_test_begin();
    CHECK(crux_cli_check(tables, counts, 2, &failed) == CRUX_CLI_OK);
    CHECK(failed == UNTOUCHED);
    CHECK(crux_cli_check(NULL, NULL, 0, &failed) == CRUX_CLI_OK);
    CHECK(!crux_cli_registry_ready());
    CHECK(cli_test_exec("pump show", CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_ERR_NOT_READY);

    /* The same set then initialises, and a check on a ready registry leaves it as it is. */
    CHECK(crux_cli_init(tables, counts, 2) == CRUX_CLI_OK);
    const crux_cli_command_t *const refused[] = {rival, pump};
    const size_t refused_counts[] = {2, 2};
    CHECK(crux_cli_check(refused, refused_counts, 2, &failed) == CRUX_CLI_ERR_INVALID_ARGUMENT);
    CHECK(failed == 1);
    failed = UNTOUCHED;
    /* The registered tables are not part of the set, so the same names pass again. */
    CHECK(crux_cli_check(tables, counts, 2, &failed) == CRUX_CLI_OK);
    CHECK(crux_cli_registry_ready());
    CHECK(cli_test_exec("valve show", CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
    CHECK(status == 0);
    CHECK(cli_test_exec("rival", CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
    CHECK(status == 127);
}

int main(void)
{
    a_clash_names_the_later_table();
    the_first_refused_table_is_named();
    bad_arguments_name_no_table();
    an_accepted_set_changes_nothing();
    return cli_test_finish("cli module check");
}
