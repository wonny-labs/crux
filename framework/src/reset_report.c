/* SPDX-License-Identifier: Apache-2.0 */

#include "reset_report.h"

#include <stdint.h>
#include <stdio.h>

#include <crux/logging.h>
#include <crux/security_event.h>

#include "framework_events.h"
#include "framework_status.h"
#include "reset_port.h"
#include "reset_record.h"

#define LOG_TAG "framework"
#define POLL_MS 20u

/* The record as the check found it. Written once, in the step, before the threads that read it for
 * the status start. */
static reset_record_t found;
static reset_verdict_t verdict;

static void say(crux_log_level_t level, const char *text)
{
    (void)crux_log_write(level, LOG_TAG, text);
}

static const char *operation_name(void)
{
    return found.operation == RESET_OPERATION_ERASE ? "erase" : "reset";
}

static const char *source_name(void)
{
    switch (found.source) {
    case RESET_SOURCE_INPUT:
        return "input";
    case RESET_SOURCE_COMMAND:
        return "command";
    default:
        return "unknown";
    }
}

static const char *result_name(void)
{
    if (found.state == RESET_STATE_REQUESTED) {
        return "open";
    }
    if (found.state == RESET_STATE_STARTED) {
        return "not-finished";
    }
    return found.result == RESET_RESULT_DONE ? "done" : "failed";
}

void crux_framework_status_reset(char *text, size_t size)
{
    if (verdict == RESET_VERDICT_DAMAGED || verdict == RESET_VERDICT_UNREAD) {
        (void)snprintf(text, size, "damaged");
    } else if (verdict == RESET_VERDICT_UNSETTLED) {
        (void)snprintf(text, size, "older copy not replaced");
    } else if (found.state == RESET_STATE_PREPARED) {
        (void)snprintf(text, size, "prepared");
    } else if (found.state == RESET_STATE_NONE) {
        (void)snprintf(text, size, "none");
    } else {
        (void)snprintf(text, size, "%s %lu by %s %s", operation_name(),
                       (unsigned long)found.number, source_name(), result_name());
    }
}

/* An operation that ended, or was cut, and that no event has told yet. */
static bool to_report(void)
{
    return verdict == RESET_VERDICT_CLOSED && !found.reported;
}

int crux_framework_reset_record_step(void)
{
    char text[CRUX_LOG_TEXT_MAX];
    char last[64];
    bool repaired = false;

    verdict = crux_framework_reset_check(&repaired);
    crux_framework_reset_get(&found);
    switch (verdict) {
    case RESET_VERDICT_CLOSED:
        break;
    case RESET_VERDICT_OPEN:
        say(CRUX_LOG_ERROR, "a full erase is open and this image cannot do it: volume not mounted");
        return -1;
    case RESET_VERDICT_UNSETTLED:
        say(CRUX_LOG_ERROR,
            "the older copy of the reset record cannot be replaced, service needed: "
            "volume not mounted");
        return -1;
    default:
        say(CRUX_LOG_ERROR, "reset record damaged, service needed: volume not mounted");
        return -1;
    }
    if (!repaired) {
        say(CRUX_LOG_ERROR, "one copy of the reset record cannot be written");
    }
    if (to_report()) {
        crux_framework_status_reset(last, sizeof last);
        (void)snprintf(text, sizeof text, "last operation: %s", last);
        say(CRUX_LOG_WARN, text);
    }
    return 0;
}

storage_port_status_t crux_framework_reset_mount(storage_port_policy_t policy)
{
    if (crux_framework_reset_verdict() != RESET_VERDICT_CLOSED) {
        return STORAGE_PORT_ERR_RECORD;
    }
    const storage_port_status_t status =
        crux_framework_storage_port_mount(STORAGE_PORT_KEEP_VOLUME);

    if (status != STORAGE_PORT_ERR_MOUNT || policy != STORAGE_PORT_FORMAT_ON_FAILED_MOUNT) {
        return status;
    }
    if (!crux_framework_reset_prepare()) {
        say(CRUX_LOG_ERROR, "the reset record cannot be written: volume not formatted");
        return STORAGE_PORT_ERR_RECORD;
    }
    return crux_framework_storage_port_mount(policy);
}

/* Whether Crux has handed the events up to this count to the log. A report of lost records counts
 * as handed on too. The counts wrap. */
static bool handed_on(uint32_t emitted)
{
    crux_security_event_stats_t stats;

    return crux_security_event_get_stats(&stats) == CRUX_OK &&
           (int32_t)(stats.delivered + stats.log_errors - emitted) >= 0;
}

void crux_framework_reset_report(void)
{
    char subject[CRUX_SECURITY_EVENT_SUBJECT_SIZE];
    crux_security_event_stats_t before;
    crux_security_event_stats_t after;

    if (!to_report()) {
        return;
    }
    (void)snprintf(subject, sizeof subject, "%s:%s:%s", operation_name(), source_name(),
                   result_name());
    const crux_security_event_t event = {
        .id = (crux_security_event_id_t)FRAMEWORK_EVENT_RESET_REPORTED,
        .result = found.result == RESET_RESULT_DONE ? CRUX_SECURITY_EVENT_OK
                                                    : CRUX_SECURITY_EVENT_FAILED,
        .subject = subject,
    };

    if (crux_security_event_get_stats(&before) != CRUX_OK) {
        return;
    }
    crux_security_event_emit(&event);
    if (crux_security_event_get_stats(&after) != CRUX_OK || after.dropped != before.dropped) {
        return; /* the next start repeats it */
    }
    for (uint32_t waited = 0u; !handed_on(after.emitted); waited += POLL_MS) {
        if (waited >= RESET_REPORT_WAIT_MS) {
            return;
        }
        crux_framework_reset_port_msleep(POLL_MS);
    }
    if (!crux_framework_reset_reported()) {
        say(CRUX_LOG_ERROR, "reset record not marked as reported: the next start repeats it");
    }
}
