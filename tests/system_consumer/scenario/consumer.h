#ifndef SYSTEM_CONSUMER_H
#define SYSTEM_CONSUMER_H
#include "periodic_health.h"
#include <crux/system.h>
/* Sample-owned boot diagnostics and work policy; no platform health registry.
 * Designated composition owner retains/distributes this snapshot before choosing
 * an explicit clear. This example does not clear, reset or auto-arm. */
typedef struct {
    crux_system_status_t initial_services;
    crux_status_t initial_cause_status;
    crux_reset_cause_t initial_cause;
    periodic_health_t time_health;
    periodic_health_t network_health;
} system_consumer_t;
crux_status_t system_consumer_boot(system_consumer_t *out);
crux_status_t system_consumer_feed(system_consumer_t *state, crux_watchdog_t watchdog,
                                   int64_t now_ms, periodic_progress_t time,
                                   periodic_progress_t network);
#endif
