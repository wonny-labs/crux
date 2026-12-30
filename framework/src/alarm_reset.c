/* SPDX-License-Identifier: Apache-2.0 */

#include "alarm_reset.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <crux/logging.h>

#include "service_alarm.h"

#define LOG_TAG "framework"

/* Written before the two threads run. */
static uint32_t delay;
static bool spaced;

/* The supervisor thread's own: when it first saw each alarm that is still raised. */
static struct {
    bool late;
    uint64_t since_ms;
} seen[SERVICE_ALARM_COUNT];

/* The alarm that has lasted, as its number plus one, or 0. The supervisor thread writes it. */
static atomic_uint due;

/* The reboot thread's own. */
static struct {
    unsigned int alarm; /* the value of due that this pass carries out */
    bool begun;         /* the application has been stopped for it */
    uint64_t next_ms;   /* no try before this uptime */
    const char *said;   /* the reason in the last line, or NULL */
} work;

/* What the record of the restart and the log name. */
static const char *const names[SERVICE_ALARM_COUNT] = {"alarm time", "alarm ssh"};
_Static_assert(SERVICE_ALARM_COUNT == 2, "names lists every service");
_Static_assert(sizeof "alarm time" <= BOOT_NAME_SIZE, "a name fits the record");

/* Why the reset waits, or NULL when it starts. */
static void say(const char *held)
{
    char text[CRUX_LOG_TEXT_MAX];

    (void)snprintf(text, sizeof text, "%s: %s%s", crux_framework_alarm_reset_name(),
                   held != NULL ? "the reset waits: " : "it lasts, so the device resets",
                   held != NULL ? held : "");
    (void)crux_log_write(CRUX_LOG_WARN, LOG_TAG, text);
}

void crux_framework_alarm_reset_init(uint32_t delay_ms, bool after_own_reset)
{
    delay = delay_ms;
    spaced = after_own_reset;
    memset(seen, 0, sizeof seen);
    memset(&work, 0, sizeof work);
    atomic_store(&due, 0u);
}

bool crux_framework_alarm_reset_after_own(const alarm_reset_boot_t *boot)
{
    const uint32_t causes = boot->cause_captured ? boot->causes : 0u;
    /* A POR bit that an earlier start could not clear stays latched. */
    const bool old_por =
        (causes & BOOT_CAUSE_POR) != 0u &&
        (boot->region_valid ||
         (causes & (BOOT_CAUSE_SOFTWARE | BOOT_CAUSE_WATCHDOG | BOOT_CAUSE_CPU_LOCKUP)) != 0u);
    const bool told = boot->region_valid ||
                      (boot->cause_captured && (boot->supported & BOOT_CAUSE_SOFTWARE) != 0u);

    return !told || old_por || boot->boot_class == BOOT_CLASS_RESTART ||
           boot->boot_class == BOOT_CLASS_FAULT;
}

void crux_framework_alarm_reset_watch(uint64_t now_ms)
{
    unsigned int lasting = 0u;

    for (unsigned int alarm = 0u; alarm < (unsigned int)SERVICE_ALARM_COUNT; alarm++) {
        const bool late = crux_framework_alarm_late((service_alarm_t)alarm);

        if (late && !seen[alarm].late) {
            seen[alarm].since_ms = now_ms;
        }
        seen[alarm].late = late;
        if (late && lasting == 0u && now_ms - seen[alarm].since_ms >= delay) {
            lasting = alarm + 1u;
        }
    }
    atomic_store(&due, lasting);
}

/* Before the application has been stopped for the reset. */
static const char *not_yet(uint64_t now_ms, const alarm_reset_checks_t *checks)
{
    if (work.alarm == 0u || atomic_load(&due) != work.alarm) {
        return "the alarm has ended";
    }
    if (spaced && now_ms < ALARM_RESET_SPACING_MS) {
        return "the device has restarted by itself less than a day ago";
    }
    if (checks->app_stopped()) {
        return "the application has been stopped";
    }
    return NULL;
}

const char *crux_framework_alarm_reset_hold(uint64_t now_ms, const alarm_reset_checks_t *checks)
{
    const char *held = work.begun ? NULL : not_yet(now_ms, checks);

    if (held != NULL) {
        return held;
    }
    if (checks->faulted()) {
        return "a fault resets the device";
    }
    if (checks->saving()) {
        return "the network settings are being saved";
    }
    return checks->update != NULL ? checks->update() : NULL;
}

const char *crux_framework_alarm_reset_name(void)
{
    return work.alarm == 0u ? "alarm" : names[work.alarm - 1u];
}

void crux_framework_alarm_reset_begin(void)
{
    if (!work.begun) {
        work.begun = true;
        say(NULL);
    }
}

void crux_framework_alarm_reset_pass(const alarm_reset_port_t *port)
{
    const unsigned int alarm = work.begun ? work.alarm : atomic_load(&due);
    const uint64_t now_ms = port->uptime_ms();

    if (alarm != work.alarm) {
        work.alarm = alarm;
        work.said = NULL;
    }
    if (alarm == 0u || now_ms < work.next_ms) {
        return;
    }
    const char *reason = port->reset();

    work.next_ms = now_ms + ALARM_RESET_RETRY_MS;
    if (work.said == NULL || strcmp(work.said, reason) != 0) {
        work.said = reason;
        say(reason);
    }
}
