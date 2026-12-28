/* SPDX-License-Identifier: Apache-2.0 */

#include "image_trial.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "device_state.h"
#include "image_state_port.h"

/* The device management services of section 4.7. */
static const service_id_t management_services[] = {SERVICE_WEB, SERVICE_COMMAND_LINE};

bool crux_framework_image_trial_init(image_trial_t *trial, const image_trial_config_t *config)
{
    if (trial == NULL || config == NULL) {
        return false;
    }
    memset(trial, 0, sizeof *trial);
    trial->config = *config;
    trial->phase = IMAGE_TRIAL_NONE;
    return true;
}

static bool prerequisites_healthy(const image_health_inputs_t *inputs)
{
    for (int service = 0; service < SERVICE_COUNT; service++) {
        if ((inputs->prerequisites & (1u << service)) != 0u &&
            inputs->health[service] != SERVICE_HEALTHY) {
            return false;
        }
    }
    return true;
}

static bool management_started(const image_health_inputs_t *inputs)
{
    for (size_t i = 0; i < sizeof management_services / sizeof management_services[0]; i++) {
        service_health_t health = inputs->health[management_services[i]];

        /* A service that the build leaves out has nothing to start. */
        if (health != SERVICE_ABSENT && health != SERVICE_HEALTHY && health != SERVICE_DEGRADED) {
            return false;
        }
    }
    return !inputs->management_step_failed;
}

/* Follow the run of the application, so that a stop starts its stable period again, also one that
 * no poll saw. */
static void track_application(image_trial_t *trial, const image_health_inputs_t *inputs,
                              uint64_t now_ms)
{
    if (inputs->application != APP_RUNNING) {
        trial->running = false;
    } else if (!trial->running || trial->run != inputs->application_starts) {
        trial->running = true;
        trial->run = inputs->application_starts;
        trial->running_since = now_ms;
    }
}

static bool application_stable(const image_trial_t *trial, app_state_t application, uint64_t now_ms)
{
    if (application == APP_ABSENT) {
        return true;
    }
    /* A clock that reads earlier than the start of the run counts as no time passed. */
    return application == APP_RUNNING && trial->running && now_ms >= trial->running_since &&
           now_ms - trial->running_since >= trial->config.stable_period_ms;
}

const char *crux_framework_image_trial_unmet(const image_trial_t *trial,
                                             const image_health_inputs_t *inputs, uint64_t now_ms)
{
    if (inputs != NULL && inputs->fault_latched) {
        return "latched fault";
    }
    if (trial == NULL || inputs == NULL || inputs->device != CRUX_FRAMEWORK_DEVICE_OPERATIONAL) {
        return "device state";
    }
    if (!prerequisites_healthy(inputs)) {
        return "start prerequisite";
    }
    if (!management_started(inputs)) {
        return "device management";
    }
    if (!inputs->configuration_compatible) {
        return "configuration";
    }
    if (inputs->application_stopping) {
        return "application stopping";
    }
    return application_stable(trial, inputs->application, now_ms) ? NULL : "application";
}

bool crux_framework_image_trial_verdict(image_trial_t *trial, const image_health_inputs_t *inputs,
                                        uint64_t now_ms)
{
    if (trial == NULL || inputs == NULL) {
        return false;
    }
    /* First, so that every poll sees a stop of the application. */
    track_application(trial, inputs, now_ms);
    return crux_framework_image_trial_unmet(trial, inputs, now_ms) == NULL;
}

/* The verdict of this poll and, from the deadline on, whether the image was not healthy in time. An
 * image that was healthy at the deadline, or at the last poll before it, and that is healthy now,
 * was in time. */
static bool poll_verdict(image_trial_t *trial, const image_health_inputs_t *inputs, uint64_t now_ms)
{
    const bool healthy_before = trial->healthy;
    const bool healthy = crux_framework_image_trial_verdict(trial, inputs, now_ms);

    trial->healthy = healthy;
    if (now_ms >= trial->config.deadline_ms &&
        !(healthy && (healthy_before || now_ms == trial->config.deadline_ms))) {
        trial->deadline_missed = true;
    }
    return healthy;
}

image_trial_phase_t crux_framework_image_trial_poll(image_trial_t *trial,
                                                    const image_health_inputs_t *inputs,
                                                    uint64_t now_ms)
{
    if (trial == NULL || inputs == NULL) {
        return IMAGE_TRIAL_NONE;
    }
    if (!trial->state_read) {
        trial->state_read = true;
        trial->phase = crux_framework_image_port_read() == IMAGE_STATE_TEST ? IMAGE_TRIAL_WAITING
                                                                            : IMAGE_TRIAL_NONE;
    }
    if (trial->phase != IMAGE_TRIAL_WAITING) {
        return trial->phase;
    }
    const bool healthy = poll_verdict(trial, inputs, now_ms);

    /* Too late counts unless there is certainly no image to return to. */
    if (healthy &&
        (!trial->deadline_missed ||
         crux_framework_image_port_can_return() == IMAGE_RETURN_IMPOSSIBLE) &&
        crux_framework_image_port_confirm()) {
        trial->phase = IMAGE_TRIAL_CONFIRMED;
    } else if (now_ms >= trial->config.deadline_ms && crux_framework_image_port_request_reset()) {
        trial->phase = IMAGE_TRIAL_RESET_REQUESTED;
    }
    return trial->phase;
}

const char *crux_framework_image_trial_phase_name(image_trial_phase_t phase)
{
    switch (phase) {
    case IMAGE_TRIAL_NONE:
        return "none";
    case IMAGE_TRIAL_WAITING:
        return "waiting";
    case IMAGE_TRIAL_CONFIRMED:
        return "confirmed";
    case IMAGE_TRIAL_RESET_REQUESTED:
        return "reset-requested";
    default:
        return "unknown";
    }
}
