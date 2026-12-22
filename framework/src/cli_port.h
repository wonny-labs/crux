/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CLI_PORT_H
#define CLI_PORT_H

#include <stdbool.h>

/*
 * The port of the serial command line. framework/src declares it and the composition zone
 * (framework/compose/cli_start.c) implements it with the console composition interface of Crux,
 * so this header names no Crux, Zephyr or composition header and is read and tested without them.
 *
 * crux_framework_cli_port_start() collects the command modules of the image, chooses those that
 * join (cli_modules.h), passes their tables to the Crux registry with the guard of the application
 * commands, and then starts the Crux serial console on the UART of the devicetree alias
 * crux-serial0, once, from thread context. Access must have started before the call: web management
 * starts it (management_port.h), and the start function calls this port only after that phase
 * succeeded. The console's first-account setup gives the first account the role named in the
 * configuration, which must exist in the Access policy and hold the permission that manages
 * accounts.
 */

typedef enum {
    CLI_PORT_OK = 0,
    CLI_PORT_ERR_INVALID_ARGUMENT = -1,
    CLI_PORT_ERR_ALREADY_STARTED = -2, /* A second start; nothing changed. */
    CLI_PORT_ERR_STEP_FAILED = -3,     /* The registry or the console refused; no console runs. */
} cli_port_status_t;

typedef struct {
    /* The role of the first account, borrowed for the program's life. */
    const char *setup_role;
    /* Called on the starting thread right after the console thread started, so that the framework
     * gives it its task watchdog channel (gap C8). NULL for none. */
    void (*console_started)(void);
} cli_port_config_t;

/* True when the image has a command record of an application module, so that its roles need the
 * permissions of application commands (<crux/app_management.h>). The records are constant, so it
 * answers before the start as well, on any thread. */
bool crux_framework_cli_port_application_commands(void);

/* Start the serial command line, or refuse and leave it off. */
cli_port_status_t crux_framework_cli_port_start(const cli_port_config_t *config);

/* True once the start passed the command tables to the Crux registry, even when the console
 * itself then failed: the command line over SSH needs the registry and not the console. Read on
 * the starting thread only, after the start returned. */
bool crux_framework_cli_port_registry_ready(void);

/* True when the start left a command module out; the log names it. The command line then runs with
 * the others. Read on the starting thread only, after the start returned. */
bool crux_framework_cli_port_modules_refused(void);

#endif
