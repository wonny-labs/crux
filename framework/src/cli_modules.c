/* SPDX-License-Identifier: Apache-2.0 */

#include "cli_modules.h"

#include <stdint.h>
#include <string.h>

#include <crux/app_management.h>

#define PLATFORM_PREFIX "crux_"

static bool is_platform(const char *id)
{
    return id != NULL && strncmp(id, PLATFORM_PREFIX, sizeof PLATFORM_PREFIX - 1u) == 0;
}

/* What an application command does, by its permission. False for any other permission and for a
 * command without one. */
static bool access_of(const crux_cli_command_t *command, app_command_access_t *access)
{
    if (command->access_class != CRUX_CLI_ACCESS_PERMISSION || command->permission == NULL) {
        return false;
    }
    if (strcmp(command->permission, CRUX_APP_PERMISSION_READ) == 0) {
        *access = APP_COMMAND_READ;
        return true;
    }
    if (strcmp(command->permission, CRUX_APP_PERMISSION_WRITE) == 0) {
        *access = APP_COMMAND_WRITE;
        return true;
    }
    return false;
}

/* The rules that only a product's command has. */
static bool product_rules_hold(const cli_module_t *module, bool ssh_allowed)
{
    const unsigned refused_flags =
        CRUX_CLI_FLAG_FORCED_CHANGE_OK | (ssh_allowed ? 0u : (unsigned)CRUX_CLI_CHANNEL_SSH);

    for (size_t index = 0; index < module->count; index++) {
        app_command_access_t access = APP_COMMAND_READ;

        if (!access_of(&module->table[index], &access) ||
            (module->table[index].flags & refused_flags) != 0u) {
            return false;
        }
    }
    return true;
}

/* Add the module's table when there is room and the registry would take it beside the others. */
static bool join(const cli_modules_port_t *port, const cli_module_t *module, cli_module_set_t *set)
{
    size_t failed_table = 0u;

    if (module->id == NULL || module->table == NULL || module->count == 0u ||
        set->count == CONFIG_CRUX_FRAMEWORK_CLI_MODULES_MAX) {
        return false;
    }
    if (!is_platform(module->id) && !product_rules_hold(module, port->app_commands_ssh)) {
        return false;
    }
    set->tables[set->count] = module->table;
    set->counts[set->count] = module->count;
    if (port->check(set->tables, set->counts, set->count + 1u, &failed_table) != CRUX_CLI_OK) {
        return false;
    }
    set->count++;
    return true;
}

/* One pass over the records for one of the two groups. */
static size_t join_group(const cli_modules_port_t *port, bool platform, cli_module_set_t *set)
{
    cli_module_t module = {NULL, NULL, 0u};
    size_t left_out = 0u;

    for (size_t index = 0; port->at(index, &module); index++) {
        if (is_platform(module.id) == platform && !join(port, &module, set)) {
            left_out++;
            port->refused(module.id);
        }
    }
    return left_out;
}

size_t crux_framework_cli_modules_select(const cli_modules_port_t *port, cli_module_set_t *set)
{
    memset(set, 0, sizeof *set);
    const size_t platform = join_group(port, true, set);

    set->first_application = set->count;
    return platform + join_group(port, false, set);
}

bool crux_framework_cli_modules_have_app(const cli_modules_port_t *port)
{
    cli_module_t module = {NULL, NULL, 0u};

    for (size_t index = 0; port->at(index, &module); index++) {
        if (!is_platform(module.id)) {
            return true;
        }
    }
    return false;
}

static bool is_application_command(const cli_module_set_t *set, const crux_cli_command_t *command)
{
    /* Integers, because comparing pointers into different tables is not defined in C. */
    const uintptr_t address = (uintptr_t)command;

    for (size_t table = set->first_application; table < set->count; table++) {
        const uintptr_t first = (uintptr_t)set->tables[table];

        if (address >= first && address < first + set->counts[table] * sizeof *command) {
            return true;
        }
    }
    return false;
}

bool crux_framework_cli_modules_allow(const cli_module_set_t *set,
                                      const crux_cli_command_t *command,
                                      bool (*decide)(app_command_access_t access))
{
    app_command_access_t access = APP_COMMAND_WRITE;

    if (!is_application_command(set, command)) {
        return true;
    }
    return decide != NULL && access_of(command, &access) && decide(access);
}
