/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The composition zone of the serial command line: the one place that collects the command modules
 * of the image and starts the Crux serial console. It implements the port that framework/src
 * declares (cli_port.h) with the public header <crux/cli.h> and the console composition interface
 * <crux/cli_zephyr.h>, which binds the console to the UART of the devicetree alias crux-serial0.
 * This file names no Zephyr header: the devicetree chooses the UART, and Crux opens it.
 *
 * Each module, of Crux, of this framework or of the product, states its command table with one
 * record (CRUX_CLI_MODULE()), and the linker collects the records. The registry gets the built-in
 * commands of Crux (help, logout, passwd and the account commands) and the tables of the modules
 * that framework/src/cli_modules.h chooses. A module that is refused is left out alone, so that
 * login, reboot and recovery stay reachable. Before each call the guard asks whether a command of
 * an application module may run now (framework/src/framework_control.h). The console makes the
 * first account itself when a person types !setup at the login prompt and no account exists; this
 * file makes no account and holds no password.
 */

#include "../src/cli_modules.h"
#include "../src/cli_port.h"

#include <crux/cli.h>
#include <crux/cli_zephyr.h>
#include <crux/logging.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
#include "../src/framework_control.h"
#endif

#define LOG_TAG "cli"

/* One start per program: the registry is made ready once and the console thread never ends. */
static bool started;

/* The settings that the console borrows for the program's life. */
static crux_cli_serial_config_t console;

/* The modules that joined. The registry borrows the arrays, and the guard reads them on the threads
 * of the sessions; nothing changes them after the start. */
static cli_module_set_t modules;

/* True once the registry holds the command tables (cli_port.h). */
static bool registry_ready;

/* True when a module was left out (cli_port.h). */
static bool modules_refused;

bool crux_framework_cli_port_registry_ready(void)
{
    return registry_ready;
}

bool crux_framework_cli_port_modules_refused(void)
{
    return modules_refused;
}

/* The record with this index, copied into the type of the portable choice. */
static bool record_at(size_t index, cli_module_t *module)
{
    size_t count = 0u;
    const crux_cli_module_t *records = crux_cli_zephyr_modules(&count);

    if (index >= count) {
        return false;
    }
    module->id = records[index].id;
    module->table = records[index].table;
    module->count = records[index].count;
    return true;
}

static void note_refused(const char *id)
{
    char text[CRUX_LOG_TEXT_MAX];

    (void)snprintf(text, sizeof text, "command module %s refused", id != NULL ? id : "without id");
    (void)crux_log_write(CRUX_LOG_ERROR, LOG_TAG, text);
}

/* Without the command line over SSH, the channel of a command changes nothing. With it, only the
 * option lets a command of the product have that channel. */
#if defined(CONFIG_CRUX_SSH_CLI) && !defined(CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH)
#define APP_COMMANDS_SSH false
#else
#define APP_COMMANDS_SSH true
#endif

static const cli_modules_port_t modules_port = {
    .at = record_at,
    .check = crux_cli_check,
    .refused = note_refused,
    .app_commands_ssh = APP_COMMANDS_SSH,
};

bool crux_framework_cli_port_application_commands(void)
{
    return crux_framework_cli_modules_have_app(&modules_port);
}

/* Called for every command, on the thread of its session: a few comparisons and atomic loads.
 * Without health supervision there is no application contract, so no application command may run.
 */
static bool guard(const crux_cli_command_t *command)
{
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    return crux_framework_cli_modules_allow(&modules, command, crux_framework_control_app_command);
#else
    return crux_framework_cli_modules_allow(&modules, command, NULL);
#endif
}

static cli_port_status_t failed(const char *step, int result)
{
    char text[CRUX_LOG_TEXT_MAX];

    (void)snprintf(text, sizeof text, "command line start refused at %s result=%d", step, result);
    (void)crux_log_write(CRUX_LOG_ERROR, LOG_TAG, text);
    return CLI_PORT_ERR_STEP_FAILED;
}

cli_port_status_t crux_framework_cli_port_start(const cli_port_config_t *config)
{
    if (started) {
        return CLI_PORT_ERR_ALREADY_STARTED;
    }
    if (config == NULL || config->setup_role == NULL || config->setup_role[0] == '\0') {
        return CLI_PORT_ERR_INVALID_ARGUMENT;
    }
    started = true;

    modules_refused = crux_framework_cli_modules_select(&modules_port, &modules) > 0u;
    /* Before the registry is ready, so that no session ever runs a command without the guard. */
    const crux_cli_result_t guarded = crux_cli_set_guard(guard);
    if (guarded != CRUX_CLI_OK) {
        return failed("command guard", (int)guarded);
    }
    const crux_cli_result_t registry =
        crux_cli_init(modules.count > 0u ? modules.tables : NULL,
                      modules.count > 0u ? modules.counts : NULL, modules.count);
    if (registry != CRUX_CLI_OK) {
        return failed("command tables", (int)registry);
    }
    registry_ready = true;
    console.setup_role = config->setup_role;
    const crux_cli_result_t serial = crux_cli_serial_start(&console);
    if (serial != CRUX_CLI_OK) {
        return failed("serial console", (int)serial);
    }
    (void)crux_log_write(CRUX_LOG_INFO, LOG_TAG, "serial command line started on crux-serial0");
    if (config->console_started != NULL) {
        config->console_started();
    }
    return CLI_PORT_OK;
}
