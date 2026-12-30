/* SPDX-License-Identifier: Apache-2.0 */

#include "update_start.h"

#include <crux/image_state.h>
#include <crux/logging.h>
#include <crux/security_event.h>
#include <crux/time.h>

#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>

#define LOG_TAG "update"

/* Of at most 63 bytes: the operator who asked for the restart reads it. */
#define REFUSAL "an update is running"

const management_grant_t crux_framework_update_grants[UPDATE_GRANTS] = {
    {MANAGEMENT_PERMISSION_STATUS_READ, UPDATE_PERMISSION_READ},
    {MANAGEMENT_PERMISSION_ACCESS_MANAGE, UPDATE_PERMISSION_READ},
    {MANAGEMENT_PERMISSION_ACCESS_MANAGE, UPDATE_PERMISSION_INSTALL},
};

/* Written once, on the start function's thread, before the reboot thread and the commands run. */
static uint32_t stall_limit_ms;
static crux_monotonic_time_t started_at;

/* The last report of the agent: when, in milliseconds since started_at, and how many there were. 0
 * is none. The time wraps after 49 days, and only differences count. The reporting thread writes
 * the time and then the number; a reader takes them in the other order. */
static atomic_uint report_ms;
static atomic_uint reports;
/* The number of the report after which the last request for a restart found a stall, 0 for none.
 * The thread of a request writes it and the reboot thread reads it. */
static atomic_uint stalled_report;

/* Only the reboot thread uses these two, from the last check to the release. */
static bool reserved;
static bool over_stall;

static void say(crux_log_level_t level, const char *text)
{
    (void)crux_log_write(level, LOG_TAG, text);
}

static void record_outcome(crux_security_event_result_t result, const char *outcome)
{
    /* It names no user, because nobody asked for this start. */
    const crux_security_event_t event = {
        .id = CRUX_SECURITY_EVENT_ID_UPDATE_OUTCOME,
        .result = result,
        .subject = outcome,
    };

    crux_security_event_emit(&event);
}

/* What became of the last update (docs/security-event-contract.md, "From the update agent port"). A
 * running image that is on trial says so also when no attempt record names it. */
static void report_outcome(void)
{
    crux_update_status_t status;

    if (crux_update_status_get(&status) != CRUX_UPDATE_OK) {
        say(CRUX_LOG_ERROR, "the outcome of the last update could not be read");
        return;
    }
    if (status.record_lost) {
        say(CRUX_LOG_WARN, "the attempt record was not readable: an outcome may be lost");
    }
    if (status.state == CRUX_UPDATE_STATE_TESTING) {
        record_outcome(CRUX_SECURITY_EVENT_OK, "testing");
        say(CRUX_LOG_WARN, "the running image is on trial: until it is confirmed the next reset "
                           "returns to the previous one");
    } else if (status.state == CRUX_UPDATE_STATE_OUTCOME &&
               status.outcome == CRUX_IMAGE_OUTCOME_NOT_BOOTED) {
        record_outcome(CRUX_SECURITY_EVENT_FAILED, "not_booted");
        say(CRUX_LOG_WARN, "the image of the last update was not booted");
    } else if (status.state == CRUX_UPDATE_STATE_OUTCOME &&
               status.outcome == CRUX_IMAGE_OUTCOME_REVERTED) {
        record_outcome(CRUX_SECURITY_EVENT_FAILED, "reverted");
        say(CRUX_LOG_WARN, "the last update was reverted: the previous image runs");
    }
}

void crux_framework_update_start(const crux_update_config_t *config, uint32_t stall_ms)
{
    stall_limit_ms = stall_ms;
    (void)crux_monotonic_now(&started_at);
    atomic_store(&reports, 0u);
    atomic_store(&stalled_report, 0u);

    const crux_update_result_t result = crux_update_start(config);

    if (result != CRUX_UPDATE_OK) {
        char text[CRUX_LOG_TEXT_MAX];

        (void)snprintf(text, sizeof text,
                       "update agent not started result=%d: the update commands answer that it is "
                       "not ready",
                       (int)result);
        say(CRUX_LOG_ERROR, text);
        return;
    }
    say(CRUX_LOG_INFO, "update agent started");
    report_outcome();
}

/* Milliseconds since the start, wrapped. False when the clock did not answer. */
static bool now_ms(uint32_t *now)
{
    crux_monotonic_time_t time;

    if (crux_monotonic_now(&time) != CRUX_OK) {
        return false;
    }
    *now = (uint32_t)crux_duration_to_ms_floor(crux_monotonic_diff(time, started_at));
    return true;
}

void crux_framework_update_progress(void)
{
    uint32_t now = 0u;

    if (now_ms(&now)) {
        atomic_store_explicit(&report_ms, now, memory_order_relaxed);
        (void)atomic_fetch_add_explicit(&reports, 1u, memory_order_release);
    }
}

/* The number of the last report when it is older than the limit, or 0. A report that comes while
 * this looks ends the stall. */
static unsigned stalled_since(void)
{
    const unsigned report = atomic_load_explicit(&reports, memory_order_acquire);
    const uint32_t reported_ms = atomic_load_explicit(&report_ms, memory_order_relaxed);
    uint32_t now = 0u;

    if (stall_limit_ms == 0u || report == 0u || !now_ms(&now) ||
        now - reported_ms < stall_limit_ms || atomic_load(&reports) != report) {
        return 0u;
    }
    return report;
}

const char *crux_framework_update_reset_reserve(bool last)
{
    if (crux_update_reset_prepare() == CRUX_UPDATE_OK) {
        if (last) {
            reserved = true;
        } else {
            crux_update_reset_abandon();
            atomic_store(&stalled_report, 0u);
        }
        return NULL;
    }
    const unsigned report = stalled_since();

    if (!last) {
        atomic_store(&stalled_report, report);
        return report != 0u ? NULL : REFUSAL;
    }
    over_stall = report != 0u && report == atomic_load(&stalled_report);
    if (!over_stall) {
        return REFUSAL;
    }
    say(CRUX_LOG_WARN, "an update hangs: the restart goes on over it");
    return NULL;
}

void crux_framework_update_reset_release(void)
{
    if (reserved) {
        crux_update_reset_abandon();
    }
    reserved = false;
    over_stall = false;
}

bool crux_framework_update_refuses_erase(void)
{
    if (over_stall) {
        say(CRUX_LOG_ERROR, "factory reset: an update hangs, nothing was removed; repeat the "
                            "factory reset after the restart");
    }
    return over_stall;
}

const char *crux_framework_update_holds_reset(void)
{
    crux_update_status_t status;

    if (crux_update_status_get(&status) != CRUX_UPDATE_OK) {
        return "the state of an update cannot be read";
    }
    if (status.state == CRUX_UPDATE_STATE_NOT_STARTED ||
        status.state == CRUX_UPDATE_STATE_UNAVAILABLE) {
        return "the state of the running image is not known";
    }
    if (status.state == CRUX_UPDATE_STATE_TESTING) {
        return "a new image is on trial";
    }
    if (status.state == CRUX_UPDATE_STATE_WAITING_RESET) {
        return "an installed update waits for a restart";
    }
    return NULL;
}
