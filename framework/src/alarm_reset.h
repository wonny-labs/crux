/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ALARM_RESET_H
#define ALARM_RESET_H

/*
 * The reset after an alarm that lasts (CONFIG_CRUX_FRAMEWORK_ALARM_RESET, off by default;
 * specification section 4.3). An alarm of service_alarm.h never resets by itself. With this option
 * the device restarts when one alarm has lasted for the configured time. ISO C and Logging only
 * (tests/framework/host/test_alarm_reset.c).
 *
 * The supervisor thread finds that the time is over, and the framework's reboot thread carries the
 * reset out (crux_framework_reboot_alarm_reset() of reboot_policy.h), because it stops the
 * application first and that can take seconds. The hung thread is left as it is: nothing here joins
 * or stops it, so a hang cannot hold the reset back. A step that hangs all the same expires the
 * reboot thread's own watchdog channel.
 *
 * No reset loop: a hang that comes back at every start would otherwise restart the device again and
 * again, and each run would be long enough to count as a successful boot. So a start that follows a
 * reset of the device's own waits until it has run for ALARM_RESET_SPACING_MS. The restart does not
 * count towards safe mode, which would take the application away because of a service that the
 * device can do without.
 *
 * Label: a reset as an optional, graded reaction to a supervision fault is documented practice
 * (AUTOSAR Watchdog Manager; systemd StartLimitAction=reboot, default none). The time, the spacing
 * and what holds the reset back are project-specific.
 */

#include <stdbool.h>
#include <stdint.h>

#include "boot_record.h"

/* The least uptime of a start that follows a reset of the device's own: one day. */
#define ALARM_RESET_SPACING_MS ((uint64_t)86400000u)
/* The pause before a reset that was held back is tried again. */
#define ALARM_RESET_RETRY_MS ((uint64_t)10000u)

/* Before the supervisor and the reboot thread run. after_own_reset is the answer of
 * crux_framework_alarm_reset_after_own(). */
void crux_framework_alarm_reset_init(uint32_t delay_ms, bool after_own_reset);

/* True when the last boot may have ended with a reset of the device's own: a restart that no
 * operator asked for, or a fault. told is false when neither the retained region nor the reset
 * cause could show such a reset; the answer is then always true. */
bool crux_framework_alarm_reset_after_own(boot_class_t boot_class, bool told);

/* On the supervisor thread, once per period after crux_framework_alarm_check(). */
void crux_framework_alarm_reset_watch(uint64_t now_ms);

/* What the pass needs. */
typedef struct {
    uint64_t (*uptime_ms)(void);
    /* Reset the device. It returns only when no reset happened, with the reason, whose text stays
     * valid. It asks crux_framework_alarm_reset_hold() just before it stops the application. */
    const char *(*reset)(void);
} alarm_reset_port_t;

/* On the reboot thread, once per pass: carry out a reset that is due, and log once why it waits. */
void crux_framework_alarm_reset_pass(const alarm_reset_port_t *port);

/* On the reboot thread: why this module holds the reset back now, or NULL. app_stopped is true
 * while the application is stopped: an operator stopped it, and a reset would start it again. */
const char *crux_framework_alarm_reset_hold(uint64_t now_ms, bool app_stopped);

/* On the reboot thread, when nothing holds the reset back any more and just before the application
 * stops: log it. Only the reset starts the application again, so from here on this module holds
 * nothing back, and it tries again until the reset comes, also when the alarm ends. */
void crux_framework_alarm_reset_begin(void);

/* On the reboot thread, in the reset: the name for the record and the log, such as "alarm ssh". */
const char *crux_framework_alarm_reset_name(void);

#endif
