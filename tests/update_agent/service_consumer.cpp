/* SPDX-License-Identifier: Apache-2.0 */
// A portable consumer of the service header, as a C++17 program. See service_consumer.c.
#include <crux/update_agent_service.h>

static_assert(CRUX_UPDATE_COUNTER_RECOVERY_OK == 0, "the header must be usable from C++");

int main()
{
    crux_update_counter_recovery_request_t request{};
    request.authenticated = true;
    request.minimum_known = true;
    request.minimum = 1;
    const crux_update_source_t release{};
    uint32_t stored = 0;
    if (crux_update_counter_provision() != CRUX_UPDATE_ERR_NOT_READY) {
        return 1;
    }
    if (crux_update_counter_recovery_check(&request, &release) !=
        CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY) {
        return 2;
    }
    if (crux_update_counter_recovery_finish(&request, &stored) !=
        CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY) {
        return 3;
    }
    return 0;
}
