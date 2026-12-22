/* SPDX-License-Identifier: Apache-2.0 */
/*
 * A portable consumer of the service header, as C: it includes only that header and links only
 * crux::update_agent_service. tests/build/test_update_agent_service.py builds it. It is linked into
 * no test: the usage requirement is what is checked.
 */
#include <crux/update_agent_service.h>

bool update_agent_service_consumer_c(const crux_update_source_t *release, uint32_t minimum,
                                     uint32_t *stored)
{
    const crux_update_recovery_request_t request = {
        .authenticated = true, .minimum_known = true, .minimum = minimum};
    if (crux_update_counter_provision() == CRUX_UPDATE_OK) {
        return true;
    }
    return crux_update_counter_recovery_check(&request, release) == CRUX_UPDATE_RECOVERY_OK &&
           crux_update_counter_recovery_finish(&request, stored) == CRUX_UPDATE_RECOVERY_OK;
}
