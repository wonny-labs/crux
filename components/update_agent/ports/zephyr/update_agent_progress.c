/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The progress port of the update agent in an image without the update commands: each call reports
 * the update to the product's supervisor (crux_service_progress_register()), on the thread that
 * called the agent. An image with the commands builds
 * components/update_agent/management/src/update_agent_management_progress.c instead.
 */
#include "service_priority.h"
#include "update_agent_port.h"

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in update_agent_port.h
void crux_update_port_progress(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)phase;
    (void)done;
    (void)total;
    crux_service_progress_report(CRUX_SERVICE_THREAD_UPDATE);
}
