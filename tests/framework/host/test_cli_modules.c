/* SPDX-License-Identifier: Apache-2.0 */

/* The choice of the command modules (specification section 3.2): platform before application, one
 * refused module dropped alone, the rules of a product's commands, and which command the guard
 * judges. The check of the registry is a fake that knows only one rule, a name used twice, and
 * records what it was asked. CONFIG_CRUX_FRAMEWORK_CLI_MODULES_MAX is 4 here. */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "cli_modules.h"

#include <crux/app_management.h>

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

static crux_cli_result_t handler(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                 void *context)
{
    (void)call;
    (void)argc;
    (void)argv;
    (void)context;
    return CRUX_CLI_OK;
}

#define COMMAND(name, permission, flags)                                                           \
    CRUX_CLI_COMMAND((name), "test", CRUX_CLI_PERMISSION(permission), 0u, 0u, (flags), handler,    \
                     NULL)
#define SERIAL CRUX_CLI_CHANNEL_SERIAL
#define READS CRUX_APP_PERMISSION_READ
#define WRITES CRUX_APP_PERMISSION_WRITE

static const crux_cli_command_t status[] = {
    COMMAND("status", "status.read", SERIAL),
    COMMAND("reboot", "system.reboot", SERIAL | CRUX_CLI_CHANNEL_SSH),
};
static const crux_cli_command_t network[] = {
    COMMAND("network show", "network.read", SERIAL),
};
static const crux_cli_command_t pump[] = {
    COMMAND("pump show", READS, SERIAL),
    COMMAND("pump start", WRITES, SERIAL),
};
static const crux_cli_command_t valve[] = {COMMAND("valve show", READS, SERIAL)};
/* Takes the name of a platform command. */
static const crux_cli_command_t thief[] = {COMMAND("status", READS, SERIAL)};

/* The records of the image. */
static cli_module_t records[6];
static size_t record_count;
static char refused[128];

static void image(const cli_module_t *modules, size_t count)
{
    memset(records, 0, sizeof records);
    memcpy(records, modules, count * sizeof *modules);
    record_count = count;
    refused[0] = '\0';
}

static bool at(size_t index, cli_module_t *module)
{
    if (index >= record_count) {
        return false;
    }
    *module = records[index];
    return true;
}

static void note_refused(const char *id)
{
    const size_t length = strlen(refused);

    (void)snprintf(&refused[length], sizeof refused - length, "%s ", id != NULL ? id : "-");
}

static bool name_used_before(const crux_cli_command_t *const *tables, const size_t *counts,
                             size_t table, const char *name)
{
    for (size_t earlier = 0; earlier < table; earlier++) {
        for (size_t index = 0; index < counts[earlier]; index++) {
            if (strcmp(tables[earlier][index].name, name) == 0) {
                return true;
            }
        }
    }
    return false;
}

static crux_cli_result_t check(const crux_cli_command_t *const *tables, const size_t *counts,
                               size_t table_count, size_t *failed_table)
{
    for (size_t table = 0; table < table_count; table++) {
        for (size_t index = 0; index < counts[table]; index++) {
            if (name_used_before(tables, counts, table, tables[table][index].name)) {
                *failed_table = table;
                return CRUX_CLI_ERR_INVALID_ARGUMENT;
            }
        }
    }
    return CRUX_CLI_OK;
}

static const cli_modules_port_t serial_only = {at, check, note_refused, false};
static const cli_modules_port_t with_ssh = {at, check, note_refused, true};

static void test_the_platform_joins_before_the_application(void)
{
    static const cli_module_t modules[] = {
        {"alarm", valve, 1u},
        {"crux_framework", status, 2u},
        {"crux_network_settings", network, 1u},
        {"pump", pump, 2u},
    };
    cli_module_set_t set;

    image(modules, 4u);
    CHECK(crux_framework_cli_modules_select(&serial_only, &set) == 0u);
    CHECK(strcmp(refused, "") == 0);
    CHECK(set.count == 4u && set.first_application == 2u);
    if (set.count == 4u) {
        CHECK(set.tables[0] == status && set.counts[0] == 2u);
        CHECK(set.tables[1] == network && set.counts[1] == 1u);
        CHECK(set.tables[2] == valve && set.counts[2] == 1u);
        CHECK(set.tables[3] == pump && set.counts[3] == 2u);
    }
    CHECK(crux_framework_cli_modules_have_app(&serial_only));
    image(&modules[1], 2u);
    CHECK(!crux_framework_cli_modules_have_app(&serial_only));
    CHECK(crux_framework_cli_modules_select(&serial_only, &set) == 0u);
    CHECK(set.count == 2u && set.first_application == 2u);
    image(modules, 0u);
    CHECK(!crux_framework_cli_modules_have_app(&serial_only));
    CHECK(crux_framework_cli_modules_select(&serial_only, &set) == 0u);
    CHECK(set.count == 0u && set.first_application == 0u);
}

/* "a_thief" links before "crux_framework", and loses all the same. */
static void test_a_clash_drops_the_application_module_alone(void)
{
    static const cli_module_t modules[] = {
        {"a_thief", thief, 1u},
        {"crux_framework", status, 2u},
        {"pump", pump, 2u},
    };
    cli_module_set_t set;

    image(modules, 3u);
    CHECK(crux_framework_cli_modules_select(&serial_only, &set) == 1u);
    CHECK(strcmp(refused, "a_thief ") == 0);
    CHECK(set.count == 2u && set.first_application == 1u);
    if (set.count == 2u) {
        CHECK(set.tables[0] == status && set.tables[1] == pump);
    }
}

static void test_a_refused_platform_module_leaves_the_rest(void)
{
    static const cli_module_t modules[] = {
        {"crux_framework", status, 2u},
        {"crux_other", status, 2u},
        {"pump", pump, 2u},
    };
    cli_module_set_t set;

    image(modules, 3u);
    CHECK(crux_framework_cli_modules_select(&serial_only, &set) == 1u);
    CHECK(strcmp(refused, "crux_other ") == 0);
    CHECK(set.count == 2u && set.first_application == 1u);
}

/* Only "crux_" with the underscore makes a platform module. */
static void test_the_prefix_decides_the_group(void)
{
    static const cli_module_t modules[] = {{"cruxpump", pump, 2u}};
    static const cli_module_t bad[] = {{NULL, pump, 2u}, {"empty", pump, 0u}, {"none", NULL, 1u}};
    cli_module_set_t set;

    image(modules, 1u);
    CHECK(crux_framework_cli_modules_have_app(&serial_only));
    CHECK(crux_framework_cli_modules_select(&serial_only, &set) == 0u);
    CHECK(set.count == 1u && set.first_application == 0u);

    image(bad, 3u);
    CHECK(crux_framework_cli_modules_select(&serial_only, &set) == 3u);
    CHECK(set.count == 0u);
}

static void test_a_module_beyond_the_most_is_dropped(void)
{
    static const crux_cli_command_t last[] = {COMMAND("last", READS, SERIAL)};
    static const cli_module_t modules[] = {
        {"a_last", last, 1u},           {"a_pump", pump, 2u},          {"b_valve", valve, 1u},
        {"crux_framework", status, 2u}, {"crux_network", network, 1u},
    };
    cli_module_set_t set;

    image(modules, 5u);
    CHECK(crux_framework_cli_modules_select(&serial_only, &set) == 1u);
    /* The platform modules have their place, although they link last. */
    CHECK(strcmp(refused, "b_valve ") == 0);
    CHECK(set.count == 4u && set.first_application == 2u);
}

/* One command that breaks a product rule drops its whole module, and the others stay. */
static bool dropped(const cli_modules_port_t *port, const crux_cli_command_t *command)
{
    const cli_module_t modules[] = {{"bad", command, 1u}, {"pump", pump, 2u}};
    cli_module_set_t set;

    image(modules, 2u);
    const size_t count = crux_framework_cli_modules_select(port, &set);

    CHECK(set.count == 2u - count);
    return count == 1u && strcmp(refused, "bad ") == 0;
}

static void test_the_rules_of_an_application_command(void)
{
    static const crux_cli_command_t session =
        CRUX_CLI_COMMAND("x", "test", CRUX_CLI_SESSION_ONLY, 0u, 0u, SERIAL, handler, NULL);
    static const crux_cli_command_t other = COMMAND("x", "access.manage", SERIAL);
    static const crux_cli_command_t longer = COMMAND("x", "app.reader", SERIAL);
    static const crux_cli_command_t forced =
        COMMAND("x", READS, SERIAL | CRUX_CLI_FLAG_FORCED_CHANGE_OK);
    static const crux_cli_command_t ssh = COMMAND("x", READS, SERIAL | CRUX_CLI_CHANNEL_SSH);
    static const crux_cli_command_t good = COMMAND("x", WRITES, SERIAL | CRUX_CLI_FLAG_INTERACTIVE);

    CHECK(dropped(&with_ssh, &session));
    CHECK(dropped(&with_ssh, &other));
    CHECK(dropped(&with_ssh, &longer));
    CHECK(dropped(&with_ssh, &forced));
    CHECK(dropped(&serial_only, &ssh));
    CHECK(!dropped(&with_ssh, &ssh));
    CHECK(!dropped(&serial_only, &good));
}

static bool answer;
static unsigned asked;
static app_command_access_t asked_access;

static bool decide(app_command_access_t access)
{
    asked++;
    asked_access = access;
    return answer;
}

/* True when the guard asked the framework about this access and gave its answer. */
static bool judged_as(const cli_module_set_t *set, const crux_cli_command_t *command,
                      app_command_access_t access)
{
    const unsigned before = asked;

    answer = true;
    const bool allowed = crux_framework_cli_modules_allow(set, command, decide);

    answer = false;
    const bool refused = !crux_framework_cli_modules_allow(set, command, decide);

    return allowed && refused && asked == before + 2u && asked_access == access;
}

/* True when the guard let the command run without asking. */
static bool passed_by(const cli_module_set_t *set, const crux_cli_command_t *command)
{
    const unsigned before = asked;

    answer = false;
    return crux_framework_cli_modules_allow(set, command, decide) && asked == before;
}

/* The guard judges a command by its table address, so a platform command or a built-in one with the
 * same name and permission is not judged. */
static void test_the_guard_judges_the_application_commands_and_no_other(void)
{
    static const cli_module_t modules[] = {{"crux_framework", status, 2u}, {"pump", pump, 2u}};
    static const crux_cli_command_t same = COMMAND("pump show", READS, SERIAL);
    cli_module_set_t set;

    image(modules, 2u);
    CHECK(crux_framework_cli_modules_select(&serial_only, &set) == 0u);
    CHECK(judged_as(&set, &pump[0], APP_COMMAND_READ));
    CHECK(judged_as(&set, &pump[1], APP_COMMAND_WRITE));
    CHECK(passed_by(&set, &status[0]));
    CHECK(passed_by(&set, &status[1]));
    CHECK(passed_by(&set, &same));
}

/* An image without health supervision has no application contract, so nothing can say yes. */
static void test_without_a_decision_every_application_command_is_refused(void)
{
    static const cli_module_t modules[] = {{"crux_framework", status, 2u}, {"pump", pump, 2u}};
    cli_module_set_t set;

    image(modules, 2u);
    CHECK(crux_framework_cli_modules_select(&serial_only, &set) == 0u);
    CHECK(!crux_framework_cli_modules_allow(&set, &pump[0], NULL));
    CHECK(!crux_framework_cli_modules_allow(&set, &pump[1], NULL));
    CHECK(crux_framework_cli_modules_allow(&set, &status[0], NULL));
}

int main(void)
{
    test_the_platform_joins_before_the_application();
    test_a_clash_drops_the_application_module_alone();
    test_a_refused_platform_module_leaves_the_rest();
    test_the_prefix_decides_the_group();
    test_a_module_beyond_the_most_is_dropped();
    test_the_rules_of_an_application_command();
    test_the_guard_judges_the_application_commands_and_no_other();
    test_without_a_decision_every_application_command_is_refused();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
