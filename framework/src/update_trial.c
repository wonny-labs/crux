/* SPDX-License-Identifier: Apache-2.0 */

#include "update_trial.h"

#include "image_state_port.h"

#include <crux/image_state.h>
#include <crux/logging.h>
#include <crux/security_event.h>
#include <crux/update_agent.h>

#include <stddef.h>
#include <stdio.h>

#define LOG_TAG "update"

/* Set before the reboot thread runs; then only that thread uses them. */
static const update_trial_port_t *port;
static image_trial_t trial;
/* What this pass works with. */
static image_health_inputs_t inputs;
static uint64_t now_ms;
static crux_update_state_t agent_state; /* the last one that could be read */

static bool begun; /* the state of the image was read */
static bool ended;
static uint64_t confirm_at_ms;
static uint64_t reset_at_ms;
/* The content of the previous image, once it was read. */
static enum {
    PREVIOUS_NOT_CHECKED,
    PREVIOUS_FAILED_ONCE, /* checked once more from recheck_at_ms on */
    PREVIOUS_VERIFIED,
    PREVIOUS_REFUSED,
} previous;
static uint64_t recheck_at_ms;
/* Said and recorded once in a boot. */
static bool confirm_failure_said;
static bool deadline_said;
static const char *reset_refusal_said;

static void say(crux_log_level_t level, const char *text)
{
    (void)crux_log_write(level, LOG_TAG, text);
}

/* It names no user, because nobody asked for it. */
static void record(crux_security_event_id_t id, crux_security_event_result_t result,
                   const char *subject)
{
    const crux_security_event_t event = {.id = id, .result = result, .subject = subject};

    crux_security_event_emit(&event);
}

void crux_framework_update_trial_start(const image_trial_config_t *config,
                                       const update_trial_port_t *image_port)
{
    port = image_port;
    (void)crux_framework_image_trial_init(&trial, config);
    begun = false;
    ended = false;
    confirm_at_ms = 0u;
    reset_at_ms = 0u;
    previous = PREVIOUS_NOT_CHECKED;
    recheck_at_ms = 0u;
    confirm_failure_said = false;
    deadline_said = false;
    reset_refusal_said = NULL;
}

bool crux_framework_update_trial_wanted(void)
{
    crux_update_status_t status;

    return crux_update_status_get(&status) == CRUX_UPDATE_OK &&
           status.state == CRUX_UPDATE_STATE_TESTING;
}

void crux_framework_update_trial_kept(void)
{
    say(CRUX_LOG_WARN, "the running image was confirmed while the reset was prepared: the restart "
                       "keeps it");
}

/* --- the image state port, over the update agent --- */

image_state_t crux_framework_image_port_read(void)
{
    if (agent_state == CRUX_UPDATE_STATE_NOT_STARTED ||
        agent_state == CRUX_UPDATE_STATE_UNAVAILABLE) {
        return IMAGE_STATE_UNKNOWN;
    }
    return agent_state == CRUX_UPDATE_STATE_TESTING ? IMAGE_STATE_TEST : IMAGE_STATE_CONFIRMED;
}

bool crux_framework_image_port_confirm(void)
{
    if (now_ms < confirm_at_ms) {
        return false;
    }
    const crux_update_result_t result = crux_update_confirm();

    if (result == CRUX_UPDATE_OK) {
        record(CRUX_SECURITY_EVENT_ID_UPDATE_CONFIRMED, CRUX_SECURITY_EVENT_OK, NULL);
        say(CRUX_LOG_INFO, "the running image is healthy: confirmed");
        return true;
    }
    /* Busy: a command or a restart has the agent. The next pass looks again, and it also sees an
     * image that a command confirmed. */
    if (result == CRUX_UPDATE_ERR_BUSY || result == CRUX_UPDATE_ERR_STATE) {
        return false;
    }
    confirm_at_ms = now_ms + UPDATE_TRIAL_RETRY_MS;
    if (!confirm_failure_said) {
        char text[CRUX_LOG_TEXT_MAX];

        confirm_failure_said = true;
        record(CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "confirm");
        (void)snprintf(text, sizeof text,
                       "the running image is healthy, but its confirmation failed result=%d: "
                       "trying again",
                       (int)result);
        say(CRUX_LOG_ERROR, text);
    }
    return false;
}

/* Read and verify the previous image. One failure can be a read that went wrong, so only a second
 * one counts. The answer then holds for the rest of the boot, because nothing writes that slot
 * while the running image is on trial. */
static void verify_previous(void)
{
    const crux_update_result_t result = crux_update_previous_verify();

    if (result == CRUX_UPDATE_OK) {
        previous = PREVIOUS_VERIFIED;
        say(CRUX_LOG_INFO, "the previous image was read and verifies");
    } else if (result == CRUX_UPDATE_ERR_VERIFY && previous == PREVIOUS_NOT_CHECKED) {
        previous = PREVIOUS_FAILED_ONCE;
        recheck_at_ms = now_ms + UPDATE_TRIAL_RETRY_MS;
        say(CRUX_LOG_WARN, "the previous image did not verify: checking once more");
    } else if (result == CRUX_UPDATE_ERR_VERIFY) {
        previous = PREVIOUS_REFUSED;
        record(CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "previous_image");
        say(CRUX_LOG_ERROR, "the previous image cannot be read or does not verify: no reset, the "
                            "running image goes on");
    }
    /* Otherwise an operation has the agent, or a command confirmed the image. */
}

/* The first check failed, and the second one is not due yet. */
static bool waits_for_recheck(void)
{
    return previous == PREVIOUS_FAILED_ONCE && now_ms < recheck_at_ms;
}

image_return_t crux_framework_image_port_can_return(void)
{
    crux_image_boot_record_t boot;
    crux_image_slot_info_t slot;

    if (crux_image_boot_record_get(&boot) != CRUX_IMAGE_OK ||
        crux_image_slot_get(boot.inactive_slot, &slot) != CRUX_IMAGE_OK ||
        slot.state != CRUX_IMAGE_SLOT_STANDBY_CONFIRMED) {
        return IMAGE_RETURN_IMPOSSIBLE;
    }
    if (previous == PREVIOUS_NOT_CHECKED ||
        (previous == PREVIOUS_FAILED_ONCE && !waits_for_recheck())) {
        verify_previous();
    }
    if (previous == PREVIOUS_VERIFIED) {
        return IMAGE_RETURN_POSSIBLE;
    }
    return previous == PREVIOUS_REFUSED ? IMAGE_RETURN_IMPOSSIBLE : IMAGE_RETURN_UNKNOWN;
}

static void say_deadline(void)
{
    const char *unmet = crux_framework_image_trial_unmet(&trial, &inputs, now_ms);
    char text[CRUX_LOG_TEXT_MAX];

    deadline_said = true;
    if (unmet == NULL && trial.deadline_missed) {
        record(CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "not_healthy");
        say(CRUX_LOG_ERROR, "the running image became healthy only after the trial deadline");
        return;
    }
    if (unmet == NULL) {
        /* The failed confirmation has its event, or the agent was busy to the end. */
        say(CRUX_LOG_ERROR, "the running image could not be confirmed until the trial deadline");
        return;
    }
    record(CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "not_healthy");
    (void)snprintf(text, sizeof text, "the running image is not healthy at the trial deadline: %s",
                   unmet);
    say(CRUX_LOG_ERROR, text);
}

bool crux_framework_image_port_request_reset(void)
{
    const char *refused;
    char text[CRUX_LOG_TEXT_MAX];

    /* A command may have confirmed the image since the start of this pass. The next pass sees it.
     */
    if (now_ms < reset_at_ms || !crux_framework_update_trial_wanted()) {
        return false;
    }
    if (!deadline_said) {
        say_deadline();
    }
    /* Before the reset stops the application, which must run on when there is no return. */
    const image_return_t can_return = crux_framework_image_port_can_return();

    if (can_return == IMAGE_RETURN_POSSIBLE) {
        refused = port->reset();
    } else if (can_return == IMAGE_RETURN_UNKNOWN && waits_for_recheck()) {
        refused = reset_refusal_said; /* verify_previous() said it */
    } else if (can_return == IMAGE_RETURN_UNKNOWN) {
        refused = "the previous image could not be checked while the update agent is busy";
    } else if (previous == PREVIOUS_REFUSED) {
        refused = reset_refusal_said; /* verify_previous() said it */
    } else {
        refused = "no confirmed previous image";
    }
    reset_at_ms = now_ms + UPDATE_TRIAL_RETRY_MS;
    if (refused != reset_refusal_said) {
        reset_refusal_said = refused;
        (void)snprintf(text, sizeof text, "no return to the previous image yet: %s", refused);
        say(CRUX_LOG_ERROR, text);
    }
    /* No reset happened, so the check goes on. */
    return false;
}

/* --- the check --- */

static void begin(void)
{
    begun = true;
    if (crux_framework_image_port_read() == IMAGE_STATE_UNKNOWN) {
        ended = true;
        say(CRUX_LOG_ERROR, "the state of the running image is not known: no health check");
    }
}

void crux_framework_update_trial_pass(void)
{
    crux_update_status_t status;

    if (port == NULL || ended) {
        return;
    }
    if (crux_update_status_get(&status) == CRUX_UPDATE_OK) {
        agent_state = status.state;
        if (!begun) {
            begin();
        } else if (agent_state != CRUX_UPDATE_STATE_TESTING) {
            ended = true;
            say(CRUX_LOG_INFO, "the running image was confirmed by a command");
        }
    }
    if (!begun || ended) {
        return;
    }
    now_ms = port->uptime_ms();
    port->health(&inputs);
    ended = crux_framework_image_trial_poll(&trial, &inputs, now_ms) != IMAGE_TRIAL_WAITING;
}
