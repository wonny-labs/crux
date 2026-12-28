/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Not a CMake target. The UpdateAgent.service_nodiscard test compiles it directly and expects one
 * error for each ignored result.
 */
#include <crux/update_agent_service.h>

void update_agent_service_nodiscard_probe(const crux_update_counter_recovery_request_t *request,
                                          const crux_update_source_t *release, uint32_t *stored)
{
    crux_update_counter_provision();
    crux_update_counter_recovery_check(request, release);
    crux_update_counter_recovery_finish(request, stored);
}
