#include "periodic_health.h"

#include <stddef.h>

bool periodic_health_init(periodic_health_t *health, int64_t freshness_ms)
{
    if (health == NULL || freshness_ms <= 0) {
        return false;
    }
    *health = (periodic_health_t){.last_observation_ms = -1,
                                  .last_progress_ms = -1,
                                  .freshness_ms = freshness_ms,
                                  .recovery_after_ms = -1};
    return true;
}

static bool reject_observation(periodic_health_t *health, uint32_t sequence)
{
    health->last_sequence = sequence;
    health->progress_seen = false;
    health->recovery_after_ms = health->last_observation_ms;
    return false;
}

bool periodic_health_observe(periodic_health_t *health, int64_t now_ms,
                             periodic_progress_t progress)
{
    if (health == NULL || health->freshness_ms <= 0) {
        return false;
    }
    if (now_ms < 0 || now_ms < health->last_observation_ms) {
        return reject_observation(health, progress.sequence);
    }
    health->last_observation_ms = now_ms;
    if (!progress.ok || progress.completed_ms < 0 || progress.completed_ms > now_ms ||
        progress.completed_ms < health->last_progress_ms ||
        progress.completed_ms <= health->recovery_after_ms) {
        return reject_observation(health, progress.sequence);
    }
    if (progress.sequence != health->last_sequence) {
        if (progress.completed_ms <= health->last_progress_ms) {
            return reject_observation(health, progress.sequence);
        }
        health->last_sequence = progress.sequence;
        health->last_progress_ms = progress.completed_ms;
        health->progress_seen = true;
    }
    return health->progress_seen && now_ms - health->last_progress_ms <= health->freshness_ms;
}

bool periodic_health_joint_observe(periodic_health_t *time_health,
                                   periodic_health_t *network_health, int64_t now_ms,
                                   periodic_progress_t time_progress,
                                   periodic_progress_t network_progress)
{
    bool time_ok = periodic_health_observe(time_health, now_ms, time_progress);
    bool network_ok = periodic_health_observe(network_health, now_ms, network_progress);
    return time_ok && network_ok;
}

bool probe_arm_allowed(int64_t now_ms, int64_t healthy_since_ms, int64_t window_end_ms)
{
    return now_ms >= 0 && healthy_since_ms >= 0 && now_ms >= healthy_since_ms &&
           window_end_ms >= now_ms && now_ms - healthy_since_ms >= 1000 &&
           window_end_ms - now_ms >= 40000;
}

bool probe_fault_allowed(int64_t now_ms, int64_t request_deadline_ms, int64_t window_end_ms)
{
    return now_ms >= 0 && request_deadline_ms > now_ms && window_end_ms >= now_ms &&
           window_end_ms - now_ms >= 25000;
}

periodic_readiness_t periodic_readiness(bool time_ready, bool device_ready, bool network_ready,
                                        bool optional_ready)
{
    if (!time_ready || !device_ready || !network_ready) {
        return PERIODIC_NOT_READY;
    }
    return optional_ready ? PERIODIC_READY : PERIODIC_DEGRADED;
}
