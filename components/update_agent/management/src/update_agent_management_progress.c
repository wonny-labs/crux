/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The progress port of the update agent in an image with the update commands. Each call reports the
 * update to the product's supervisor. A serial command also blocks the console thread, whose loop
 * then reports nothing itself, so the call reports that thread too. An SSH command does not: a
 * report for the console would hide a console thread that hangs. An image without the commands
 * builds components/update_agent/ports/zephyr/update_agent_progress.c instead.
 */
#include "service_priority.h"
#include "update_agent_management_port.h"
#include "update_agent_port.h"

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in update_agent_port.h
void crux_update_port_progress(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)phase;
    (void)done;
    (void)total;
    crux_service_progress_report(CRUX_SERVICE_THREAD_UPDATE);
    if (crux_update_management_on_console()) {
        crux_service_progress_report(CRUX_SERVICE_THREAD_CLI_CONSOLE);
    }
}
