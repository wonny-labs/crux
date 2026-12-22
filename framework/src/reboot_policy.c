/* SPDX-License-Identifier: Apache-2.0 */

#include "reboot_policy.h"

#include <stdatomic.h>
#include <stddef.h>

/* True from a marker write on the reboot thread until that thread clears it after the call. */
static atomic_bool marker_left;
/* True while the reboot thread is in work_once(). Only that thread writes or reads it. */
static bool carrying_out;

static bool port_complete(const reboot_policy_port_t *port)
{
    return port != NULL && port->on_reboot_thread != NULL && port->restart_allowed != NULL &&
           port->planned_reset != NULL && port->marker_write != NULL &&
           port->serve_requests != NULL && port->work_once != NULL && port->request_ended != NULL;
}

bool crux_framework_reboot_policy_allow(const reboot_policy_port_t *port)
{
    if (!port_complete(port) || !port->restart_allowed()) {
        return false;
    }
    if (port->on_reboot_thread() && carrying_out) {
        port->planned_reset();
        port->marker_write(true);
        atomic_store(&marker_left, true);
    }
    return true;
}

void crux_framework_reboot_policy_pass(const reboot_policy_port_t *port)
{
    if (!port_complete(port)) {
        return;
    }
    port->serve_requests();
    carrying_out = true;

    const bool ended = port->work_once();

    carrying_out = false;

    /* The call returned, so no reset happened: the marker must not mark a later reset. */
    if (atomic_exchange(&marker_left, false)) {
        port->marker_write(false);
    }
    /* The request, and every request that joined it, ended without a reset: what was marked for
     * that reset must not apply to a later one. */
    if (ended) {
        port->request_ended();
    }
}
