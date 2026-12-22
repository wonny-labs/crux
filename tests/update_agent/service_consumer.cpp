/* SPDX-License-Identifier: Apache-2.0 */
// A portable consumer of the service header, as C++17. See service_consumer.c.
#include <crux/update_agent_service.h>

static_assert(CRUX_UPDATE_RECOVERY_OK == 0, "the header must be usable from C++");

extern "C" bool update_agent_service_consumer_cpp(const crux_update_source_t *release,
                                                  uint32_t *stored)
{
    crux_update_recovery_request_t request{};
    request.authenticated = true;
    return crux_update_counter_provision() == CRUX_UPDATE_OK ||
           (crux_update_counter_recovery_check(&request, release) == CRUX_UPDATE_RECOVERY_OK &&
            crux_update_counter_recovery_finish(&request, stored) == CRUX_UPDATE_RECOVERY_OK);
}
