/* SPDX-License-Identifier: Apache-2.0 */

#include "reboot_policy.h"

#include <stdatomic.h>
#include <stddef.h>

#define INCOMPLETE "The restart policy is not complete"

/* True from a marker write on the reboot thread until that thread clears it after the call. */
static atomic_bool marker_left;
/* True while the reboot thread is in work_once(). Only that thread writes or reads it. */
static bool carrying_out;

static bool port_complete(const reboot_policy_port_t *port)
{
    return port != NULL && port->on_reboot_thread != NULL && port->restart_allowed != NULL &&
           port->planned_reset != NULL && port->marker_write != NULL &&
           port->serve_requests != NULL && port->work_once != NULL && port->request_ended != NULL &&
           /* The three members of an update are all there or all left out. */
           (port->reset_reserve != NULL) == (port->reset_release != NULL) &&
           (port->reset_reserve != NULL) == (port->refused_late != NULL);
}

/* Why the restart may not go on, or NULL. An update is asked last, because just before the reset
 * its answer reserves the update agent. */
static const char *refusal(const reboot_policy_port_t *port, bool last)
{
    if (!port_complete(port)) {
        return INCOMPLETE;
    }
    if (!port->restart_allowed()) {
        return "Application startup has not ended";
    }
    return port->reset_reserve != NULL ? port->reset_reserve(last) : NULL;
}

bool crux_framework_reboot_policy_allow(const reboot_policy_port_t *port, const char **reason)
{
    const bool last = port_complete(port) && port->on_reboot_thread() && carrying_out;
    const char *refused = refusal(port, last);

    if (refused != NULL) {
        if (last && port->refused_late != NULL) {
            port->refused_late(refused);
        }
        if (reason != NULL) {
            *reason = refused;
        }
        return false;
    }
    if (last) {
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
    if (port->reset_release != NULL) {
        port->reset_release();
    }
    /* The request, and every request that joined it, ended without a reset: what was marked for
     * that reset must not apply to a later one. */
    if (ended) {
        port->request_ended();
    }
}

const char *crux_framework_reboot_policy_trial_reset(const reboot_policy_port_t *port,
                                                     const reboot_trial_reset_t *trial)
{
    if (!port_complete(port) || port->reset_reserve == NULL) {
        return INCOMPLETE;
    }
    const char *refused = refusal(port, false);

    if (refused != NULL) {
        return refused;
    }
    trial->settle();
    refused = refusal(port, true);
    if (refused == NULL && !trial->wanted()) {
        refused = "The image is no longer on trial";
    }
    if (refused == NULL) {
        port->planned_reset();
        /* The answer stays true while the agent is reserved. Over an operation that hangs it is not
         * reserved, and a confirmation can go on during the stop. The restart is then harmless,
         * because the bootloader keeps a confirmed image, and it starts the application again. The
         * same holds for a confirmation that ends after this question. */
        if (!trial->wanted()) {
            trial->kept();
            trial->settle();
        }
        trial->reset();
        refused = "The reset did not happen";
    }
    port->reset_release();
    return refused;
}

const char *crux_framework_reboot_alarm_reset(const reboot_policy_port_t *port,
                                              const reboot_alarm_reset_t *alarm)
{
    if (!port_complete(port)) {
        return INCOMPLETE;
    }
    const char *refused = alarm->hold();

    if (refused == NULL) {
        refused = refusal(port, false);
    }
    if (refused != NULL) {
        return refused;
    }
    alarm->settle();
    refused = refusal(port, true);
    if (refused == NULL) {
        refused = alarm->hold();
    }
    if (refused == NULL) {
        alarm->begin();
        port->planned_reset();
        port->marker_write(true);
        alarm->reset();
        /* It returned: the marker must not mark a later reset. */
        port->marker_write(false);
        refused = "The reset did not happen";
    }
    if (port->reset_release != NULL) {
        port->reset_release();
    }
    return refused;
}
