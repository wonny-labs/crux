/* SPDX-License-Identifier: Apache-2.0 */

#include "app_commands.h"

#include <stddef.h>

static bool read_allowed(const app_command_conditions_t *conditions)
{
    return conditions->initialised && !conditions->released && !conditions->safe_mode &&
           !conditions->fault_latched;
}

bool crux_framework_app_command_allowed(app_command_access_t access,
                                        const app_command_conditions_t *conditions)
{
    if (conditions == NULL || !read_allowed(conditions)) {
        return false;
    }
    switch (access) {
    case APP_COMMAND_READ:
        return true;
    case APP_COMMAND_WRITE:
        return conditions->state == APP_RUNNING && !conditions->stopping;
    default:
        return false;
    }
}
