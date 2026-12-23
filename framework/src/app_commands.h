/* SPDX-License-Identifier: Apache-2.0 */
#ifndef APP_COMMANDS_H
#define APP_COMMANDS_H

/*
 * Whether a command of an application module may run now (specification section 3.2). Plain C with
 * ISO C includes only (tests/framework/host/test_app_commands.c).
 *
 * The command line asks before every call of such a command, on the thread of the session, so the
 * decision takes no lock: the caller copies a few atomics into app_command_conditions_t. The state
 * can change right after the answer. That is why a handler stores a request for an application
 * thread, which stop ends, and never drives an output itself.
 */

#include <stdbool.h>

#include "device_state.h"

/* What a command does, by its permission: app.read or app.write. */
typedef enum {
    APP_COMMAND_READ = 0,
    APP_COMMAND_WRITE,
} app_command_access_t;

typedef struct {
    bool initialised;   /* init succeeded in this boot */
    bool released;      /* the registrations were released */
    bool safe_mode;     /* this boot is in safe mode */
    bool fault_latched; /* the supervisor latched a fault, or a stop hung: a reset follows */
    bool stopping;      /* a stop began and no start succeeded since */
    app_state_t state;
} app_command_conditions_t;

/*
 * A read needs an init that succeeded in this boot, registrations that are not released, no safe
 * mode and no latched fault. A write needs all of that, a running application and no stop that has
 * begun. Anything else, a missing argument or an access out of range included, is refused.
 */
bool crux_framework_app_command_allowed(app_command_access_t access,
                                        const app_command_conditions_t *conditions);

#endif
