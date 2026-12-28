/* SPDX-License-Identifier: Apache-2.0 */

#include "service_alarm.h"

#include <stdatomic.h>

/* Written on any thread. */
static struct {
    atomic_uint limit_ms; /* 0 while the service is not watched */
    atomic_uint starts;   /* so that the supervisor sees a stop and a start between two checks */
    atomic_bool moved;    /* progress since the last check */
    atomic_bool excused;  /* a reason for no progress since the last check */
    atomic_uint late;     /* the start that is late, 0 for none: never a later start */
} shared[SERVICE_ALARM_COUNT];

/* The supervisor thread's own. */
static struct {
    unsigned int starts; /* the start that last_ms belongs to; 0 before any */
    uint64_t last_ms;
} seen[SERVICE_ALARM_COUNT];

static const char *const names[SERVICE_ALARM_COUNT] = {"time", "ssh"};
_Static_assert(SERVICE_ALARM_CHANNEL == 2, "names lists every service of the framework");

static bool known(service_alarm_t alarm)
{
    return (unsigned int)alarm < (unsigned int)SERVICE_ALARM_COUNT;
}

void crux_framework_alarm_start(service_alarm_t alarm, uint32_t limit_ms)
{
    if (!known(alarm)) {
        return;
    }
    (void)atomic_fetch_add(&shared[alarm].starts, 1u);
    atomic_store(&shared[alarm].limit_ms, limit_ms);
}

void crux_framework_alarm_stop(service_alarm_t alarm)
{
    if (known(alarm)) {
        atomic_store(&shared[alarm].limit_ms, 0u);
    }
}

void crux_framework_alarm_progress(service_alarm_t alarm)
{
    if (known(alarm)) {
        atomic_store(&shared[alarm].moved, true);
    }
}

void crux_framework_alarm_excuse(service_alarm_t alarm)
{
    if (known(alarm)) {
        atomic_store(&shared[alarm].excused, true);
    }
}

bool crux_framework_alarm_check(service_alarm_t alarm, uint64_t now_ms,
                                service_alarm_report_t *report)
{
    if (!known(alarm)) {
        return false;
    }
    const uint32_t limit_ms = atomic_load(&shared[alarm].limit_ms);

    if (limit_ms == 0u) {
        return false;
    }
    const unsigned int starts = atomic_load(&shared[alarm].starts);
    const bool moved = atomic_exchange(&shared[alarm].moved, false);
    const bool excused = atomic_exchange(&shared[alarm].excused, false);

    if (seen[alarm].starts != starts) {
        seen[alarm].starts = starts;
        seen[alarm].last_ms = now_ms;
        return false;
    }
    const uint64_t age_ms = now_ms - seen[alarm].last_ms;
    const bool was_late = atomic_load(&shared[alarm].late) == starts;
    const bool in_time = moved || (excused && !was_late);
    const bool late = !in_time && (was_late || age_ms > limit_ms);

    if (in_time) {
        seen[alarm].last_ms = now_ms;
    }
    if (late == was_late) {
        return false;
    }
    atomic_store(&shared[alarm].late, late ? starts : 0u);
    *report = (service_alarm_report_t){.name = names[alarm], .age_ms = age_ms, .late = late};
    return true;
}

bool crux_framework_alarm_late(service_alarm_t alarm)
{
    if (!known(alarm) || atomic_load(&shared[alarm].limit_ms) == 0u) {
        return false;
    }
    const unsigned int late = atomic_load(&shared[alarm].late);

    return late != 0u && late == atomic_load(&shared[alarm].starts);
}
