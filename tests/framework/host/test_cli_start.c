/* SPDX-License-Identifier: Apache-2.0 */

/* The start of the serial command line (framework/compose/cli_start.c) over the records of an
 * image, against fakes of the Crux command line, its console and Logging. The start runs once per
 * program, so one start shows the whole rule: the modules are collected, a module that clashes and
 * one that breaks a product rule are left out alone and named in the log, the guard is set before
 * the registry takes the tables, the console starts with the rest, and the start says that it is
 * not complete. CMakeLists.txt builds the test for an image without SSH, for one with the command
 * line over SSH, and for one that also lets product commands run over it. */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "app_commands.h"
#include "cli_port.h"
#include "framework_control.h"

#include <crux/app_management.h>
#include <crux/cli.h>
#include <crux/cli_zephyr.h>
#include <crux/logging.h>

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

/* The records of the image, in link order. */

static crux_cli_result_t handler(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                 void *context)
{
    (void)call;
    (void)argc;
    (void)argv;
    (void)context;
    return CRUX_CLI_OK;
}

#define COMMAND(name, permission, channels)                                                        \
    CRUX_CLI_COMMAND((name), "test", CRUX_CLI_PERMISSION(permission), 0u, 0u, (channels), handler, \
                     NULL)
#define SERIAL CRUX_CLI_CHANNEL_SERIAL

static const crux_cli_command_t alarm_commands[] = {
    COMMAND("status", CRUX_APP_PERMISSION_READ, SERIAL),
};
static const crux_cli_command_t platform_commands[] = {
    COMMAND("status", "status.read", SERIAL),
};
static const crux_cli_command_t pump_commands[] = {
    COMMAND("pump show", CRUX_APP_PERMISSION_READ, SERIAL),
    COMMAND("pump start", CRUX_APP_PERMISSION_WRITE, SERIAL),
};
static const crux_cli_command_t remote_commands[] = {
    COMMAND("remote show", CRUX_APP_PERMISSION_READ, SERIAL | CRUX_CLI_CHANNEL_SSH),
};

static const crux_cli_module_t records[] = {
    {"alarm", alarm_commands, 1u},
    {"crux_framework", platform_commands, 1u},
    {"pump", pump_commands, 2u},
    {"remote", remote_commands, 1u},
};

const crux_cli_module_t *crux_cli_zephyr_modules(size_t *count)
{
    *count = sizeof records / sizeof records[0];
    return records;
}

/* The fakes. calls holds the order of the calls that change something. */

static char calls[64];
static char logged[512];
static crux_cli_guard_t guard;
static const crux_cli_command_t *const *joined;
static const size_t *joined_counts;
static size_t joined_count;
static bool answer;
static app_command_access_t asked;

static void called(const char *name)
{
    const size_t length = strlen(calls);

    (void)snprintf(&calls[length], sizeof calls - length, "%s ", name);
}

crux_cli_result_t crux_cli_check(const crux_cli_command_t *const *tables, const size_t *counts,
                                 size_t table_count, size_t *failed_table)
{
    for (size_t table = 1; table < table_count; table++) {
        for (size_t earlier = 0; earlier < table; earlier++) {
            if (counts[table] > 0u && strcmp(tables[table][0].name, tables[earlier][0].name) == 0) {
                *failed_table = table;
                return CRUX_CLI_ERR_INVALID_ARGUMENT;
            }
        }
    }
    return CRUX_CLI_OK;
}

crux_cli_result_t crux_cli_set_guard(crux_cli_guard_t given)
{
    called("guard");
    guard = given;
    return CRUX_CLI_OK;
}

crux_cli_result_t crux_cli_init(const crux_cli_command_t *const *tables, const size_t *counts,
                                size_t table_count)
{
    called("init");
    joined = tables;
    joined_counts = counts;
    joined_count = table_count;
    return CRUX_CLI_OK;
}

crux_cli_result_t crux_cli_serial_start(const crux_cli_serial_config_t *config)
{
    called("console");
    CHECK(strcmp(config->setup_role, "administrator") == 0);
    return CRUX_CLI_OK;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the contract fixes this signature.
crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    const size_t length = strlen(logged);

    (void)tag;
    (void)snprintf(&logged[length], sizeof logged - length, "%d %s\n", (int)level, text);
    return CRUX_OK;
}

bool crux_framework_control_app_command(app_command_access_t access)
{
    asked = access;
    return answer;
}

static bool logged_as_error(const char *text)
{
    char line[128];

    (void)snprintf(line, sizeof line, "%d %s\n", (int)CRUX_LOG_ERROR, text);
    return strstr(logged, line) != NULL;
}

int main(void)
{
    const cli_port_config_t config = {.setup_role = "administrator"};
#if defined(CONFIG_CRUX_SSH_CLI) && !defined(CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH)
    const bool remote_joins = false;
#else
    const bool remote_joins = true;
#endif

    /* Asked before the start, when the roles get their permissions. */
    CHECK(crux_framework_cli_port_app_commands());
    CHECK(strcmp(calls, "") == 0);

    CHECK(crux_framework_cli_port_start(&config) == CLI_PORT_OK);
    CHECK(strcmp(calls, "guard init console ") == 0);
    CHECK(crux_framework_cli_port_registry_ready());

    CHECK(joined_count == (remote_joins ? 3u : 2u));
    if (joined_count >= 2u) {
        CHECK(joined[0] == platform_commands && joined_counts[0] == 1u);
        CHECK(joined[1] == pump_commands && joined_counts[1] == 2u);
    }
    CHECK(joined_count < 3u || joined[2] == remote_commands);
    CHECK(crux_framework_cli_port_modules_refused());
    CHECK(logged_as_error("command module alarm refused"));
    CHECK(logged_as_error("command module remote refused") == !remote_joins);
    CHECK(strstr(logged, "module pump") == NULL && strstr(logged, "module crux_framework") == NULL);

    CHECK(guard != NULL);
    if (guard != NULL) {
        answer = false;
        CHECK(guard(&platform_commands[0]));
        CHECK(!guard(&pump_commands[0]) && asked == APP_COMMAND_READ);
        CHECK(!guard(&pump_commands[1]) && asked == APP_COMMAND_WRITE);
        answer = true;
        CHECK(guard(&pump_commands[0]) && guard(&pump_commands[1]));
    }
    CHECK(crux_framework_cli_port_start(&config) == CLI_PORT_ERR_ALREADY_STARTED);
    CHECK(strcmp(calls, "guard init console ") == 0);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
