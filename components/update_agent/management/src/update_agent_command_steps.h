/* SPDX-License-Identifier: Apache-2.0 */
/* The steps that every update command shares, private to the component. */
#ifndef CRUX_UPDATE_AGENT_COMMAND_STEPS_H
#define CRUX_UPDATE_AGENT_COMMAND_STEPS_H

#include "update_agent_management_port.h"

#include <crux/access.h>
#include <crux/cli.h>

#include <stdbool.h>
#include <string.h>

static inline crux_cli_result_t say(crux_cli_call_t *call, const char *text)
{
    return crux_cli_write(call, text, strlen(text));
}

/* Says @p text, then reports a failed command: exit status 1, and the registry's own line. */
static inline crux_cli_result_t fail(crux_cli_call_t *call, const char *text)
{
    crux_cli_result_t result = say(call, text);
    return result == CRUX_CLI_OK ? CRUX_CLI_ERR_FAILED : result;
}

static inline bool allowed(crux_cli_call_t *call, const char *permission)
{
    return crux_access_check(crux_cli_session(call), permission) == CRUX_ACCESS_OK;
}

/*
 * Copies who runs the command from its session, right after the permission check and before the
 * file or the agent is used, so that a session that ends while the command runs still leaves a
 * named record. A session that has already ended leaves it empty.
 */
static inline void actor_of(crux_cli_call_t *call, crux_update_management_actor_t *actor)
{
    crux_access_session_t session = crux_cli_session(call);
    memset(actor, 0, sizeof(*actor));
    if (crux_access_session_origin(session, &actor->channel, actor->address,
                                   &actor->address_length) != CRUX_ACCESS_OK) {
        actor->channel = 0;
        actor->address_length = 0;
    }
    if (crux_access_session_user(session, actor->user, sizeof(actor->user)) != CRUX_ACCESS_OK) {
        actor->user[0] = '\0';
    }
}

#endif /* CRUX_UPDATE_AGENT_COMMAND_STEPS_H */
