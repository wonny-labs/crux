/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The command that asks the bootloader for serial recovery. It does not call the update agent, so
 * it also works when the agent is not ready, or while an update runs. It restarts nothing.
 */
#include "update_agent_recovery.h"

#include "update_agent_command_steps.h"

#include <crux/update_agent.h>
#include <crux/update_agent_cli.h>

#include <string.h>

static crux_cli_result_t recovery(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                  void *context)
{
    (void)context;
    if (!allowed(call, CRUX_UPDATE_PERMISSION_INSTALL)) {
        return CRUX_CLI_ERR_DENIED;
    }
    if (argc != 1u || strcmp(argv[0], "yes") != 0) {
        return fail(call, "nothing requested. In serial recovery the application does not run, and "
                          "anyone at the serial port can install a signed image "
                          "without a login, "
                          "also an older one if the bootloader does not check the "
                          "security counter\n"
                          "to request it: update recovery yes\n");
    }
    crux_update_management_actor_t actor;
    actor_of(call, &actor);
    const bool stored = crux_update_recovery_port_request();
    crux_update_management_port_event(CRUX_UPDATE_MANAGEMENT_EVENT_RECOVERY_REQUESTED, &actor,
                                      stored ? CRUX_UPDATE_OK : CRUX_UPDATE_ERR_IO, NULL);
    if (!stored) {
        return fail(call, "failed: the request could not be stored\n");
    }
    return say(call, "serial recovery requested: it opens at the next restart\n");
}

const crux_cli_command_t crux_update_recovery_commands[UPDATE_RECOVERY_COMMAND_COUNT] = {
    CRUX_CLI_COMMAND("update recovery", "open serial recovery at the next restart",
                     CRUX_CLI_PERMISSION(CRUX_UPDATE_PERMISSION_INSTALL), 0, 1,
                     CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH, recovery, NULL),
};
