#ifndef PERIODIC_HEALTH_H
#define PERIODIC_HEALTH_H

#include <stdbool.h>
#include <stdint.h>

/* Sample policy only. Composition supplies a consistent completed-work snapshot.
 * Observing a changed counter must not make an old completion fresh. */
typedef struct {
    int64_t completed_ms;
    uint32_t sequence;
    bool ok;
} periodic_progress_t;

typedef struct {
    int64_t last_observation_ms;
    int64_t last_progress_ms;
    int64_t freshness_ms;
    int64_t recovery_after_ms;
    uint32_t last_sequence;
    bool progress_seen;
} periodic_health_t;

typedef enum { PERIODIC_NOT_READY, PERIODIC_READY, PERIODIC_DEGRADED } periodic_readiness_t;

#ifdef __cplusplus
extern "C" {
#endif
bool periodic_health_init(periodic_health_t *health, int64_t freshness_ms);
bool periodic_health_observe(periodic_health_t *health, int64_t now_ms,
                             periodic_progress_t progress);
/* Both required owners are observed even when one has already failed. */
bool periodic_health_joint_observe(periodic_health_t *time_health,
                                   periodic_health_t *network_health, int64_t now_ms,
                                   periodic_progress_t time_progress,
                                   periodic_progress_t network_progress);
/* Bounds for this finite validation scenario, not platform guarantees. */
bool probe_arm_allowed(int64_t now_ms, int64_t healthy_since_ms, int64_t window_end_ms);
bool probe_fault_allowed(int64_t now_ms, int64_t request_deadline_ms, int64_t window_end_ms);
periodic_readiness_t periodic_readiness(bool time_ready, bool device_ready, bool network_ready,
                                        bool optional_ready);
#ifdef __cplusplus
}
#endif
#endif
