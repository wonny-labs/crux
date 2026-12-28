/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CLI_MODULES_H
#define CLI_MODULES_H

/*
 * The choice of the command modules that join the command line (specification section 3.2). Each
 * module of the image registers its command table at build time with one record, and the
 * composition zone (framework/compose/cli_start.c) gives the records here, because their type
 * belongs to a composition interface of Crux. Portable, with the public command table of Crux only
 * (tests/framework/host/test_cli_modules.c).
 *
 * An id that starts with "crux_" is a platform module, of Crux or of this framework; every other id
 * is an application module, of the product. The build refuses a product record with a platform id
 * and applies the rules below as well, so a refusal here means that the build check did not run or
 * missed something. The start then goes on without that module.
 */

#include <stdbool.h>
#include <stddef.h>

#include <crux/cli.h>

#include "app_commands.h"

/* One record: the id, and the table, borrowed for the program's life. */
typedef struct {
    const char *id;
    const crux_cli_command_t *table;
    size_t count;
} cli_module_t;

/* What the choice needs from the composition zone. */
typedef struct {
    /* The record with this index, in link order. False past the last one. */
    bool (*at)(size_t index, cli_module_t *module);
    /* crux_cli_check() of <crux/cli.h>: whether the registry would take these tables. */
    crux_cli_result_t (*check)(const crux_cli_command_t *const *tables, const size_t *counts,
                               size_t table_count, size_t *failed_table);
    /* Called for each module that is left out. */
    void (*refused)(const char *id);
    /* False: a command of an application module may not have the SSH channel. */
    bool app_commands_ssh;
} cli_modules_port_t;

/* The modules that joined, in the arrays that crux_cli_init() borrows for the program's life. */
typedef struct {
    const crux_cli_command_t *tables[CONFIG_CRUX_FRAMEWORK_CLI_MODULES_MAX];
    size_t counts[CONFIG_CRUX_FRAMEWORK_CLI_MODULES_MAX];
    size_t count;
    /* The tables from this index on belong to application modules. */
    size_t first_application;
} cli_module_set_t;

/*
 * Choose the modules, one at a time: the platform modules first and then the application modules,
 * each group in link order, so that a product's module can never displace a platform command.
 * A module is left out when the set is full, when the registry would refuse its table beside those
 * that joined already, or, for an application module, when one of its commands breaks a product
 * rule: it needs the permission app.read or app.write, may not run during a forced password change,
 * and may have the SSH channel only when the port allows it. Returns how many were left out.
 */
size_t crux_framework_cli_modules_select(const cli_modules_port_t *port, cli_module_set_t *set);

/* True when the image has a record of an application module, whether or not it joins. */
bool crux_framework_cli_modules_have_app(const cli_modules_port_t *port);

/*
 * The guard of the command line: whether this command may run now. Only an entry of an application
 * module's table in the set is judged, by its address and not by its name; every other command, the
 * built-in ones of Crux included, may run. decide() answers for the access that the command's
 * permission names (framework_control.h); NULL refuses every application command.
 */
bool crux_framework_cli_modules_allow(const cli_module_set_t *set,
                                      const crux_cli_command_t *command,
                                      bool (*decide)(app_command_access_t access));

#endif
