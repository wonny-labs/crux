/* SPDX-License-Identifier: Apache-2.0 */

/* What product code must not do: a call of the update agent, past the permission check of the
 * update commands. The build with this source must fail (CRUX_UPDATE_SCENARIO_CALLS_AGENT). */

#include <crux/update_agent.h>

int scenario_refused_call(void);

int scenario_refused_call(void)
{
    return (int)crux_update_confirm();
}
