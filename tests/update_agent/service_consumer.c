/* SPDX-License-Identifier: Apache-2.0 */
/*
 * A portable consumer of the service header, as a C program: it includes only that header and links
 * only crux::update_agent_service. tests/build/test_update_agent_service.py links it with fakes of
 * the agent's ports and runs it. The agent is not started, so every function refuses.
 */
#include <crux/update_agent_service.h>

int main(void)
{
    const crux_update_counter_recovery_request_t request = {
        .authenticated = true, .minimum_known = true, .minimum = 1};
    const crux_update_source_t release = {0};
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
