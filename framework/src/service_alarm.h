/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SERVICE_ALARM_H
#define SERVICE_ALARM_H

/*
 * The alarm for a hang that is reported and does not reset the device (specification section 4.3):
 * of time synchronisation, of SSH with file transfer, and of an application thread whose channel is
 * registered as report only. They are the services below. Every other supervised thread has a task
 * watchdog channel, whose expiry resets.
 *
 * A service reports its progress with one atomic store, on any thread. It reads no clock, takes no
 * lock and never waits. The supervisor thread checks each service once per period and stamps the
 * progress that it finds with its own clock, so an age is right to one period. Label: standard,
 * Linux finds a hung task in the same way (kernel/hung_task.c, check_hung_task()).
 */

#include <stdbool.h>
#include <stdint.h>

/* One per channel that an application can register, whatever its kind. */
#define SERVICE_ALARM_CHANNELS 8

/* What an alarm watches: a service by its name below, or a channel as SERVICE_ALARM_CHANNEL plus
 * its registration index. No enumeration type, because most channels have no name here. */
typedef unsigned int service_alarm_t;

enum {
    SERVICE_ALARM_TIME = 0, /* the time synchronisation thread */
    SERVICE_ALARM_SSH,      /* the SSH listener and its live connections, SFTP included */
    SERVICE_ALARM_CHANNEL,  /* the first of the application's channels, by registration index */
    SERVICE_ALARM_COUNT = SERVICE_ALARM_CHANNEL + SERVICE_ALARM_CHANNELS,
};

typedef struct {
    const char *name; /* NULL for a channel, which the application's contract names */
    uint64_t age_ms;  /* since the last progress before this report */
    bool late;        /* true when the hang is found, false when progress returned */
} service_alarm_report_t;

/* Watch the service from now on, with a limit above zero. On any thread. */
void crux_framework_alarm_start(service_alarm_t alarm, uint32_t limit_ms);

/* The service ended or is about to: watch it no longer. On any thread. */
void crux_framework_alarm_stop(service_alarm_t alarm);

/* The service made progress. On any thread. */
void crux_framework_alarm_progress(service_alarm_t alarm);

/* The service may be silent for a known reason, such as an update that holds a connection. This
 * prevents the alarm as progress does, but it never ends one: only progress does. On any thread. */
void crux_framework_alarm_excuse(service_alarm_t alarm);

/* On the supervisor thread only, once per period with a clock that never goes back. True when there
 * is something to report: once when the limit has passed, and once when progress returned. */
bool crux_framework_alarm_check(service_alarm_t alarm, uint64_t now_ms,
                                service_alarm_report_t *report);

/* True from the report of a hang until progress returns or the service stops. On any thread. */
bool crux_framework_alarm_late(service_alarm_t alarm);

#endif
