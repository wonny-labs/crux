#ifndef PERIODIC_H
#define PERIODIC_H

#include <crux/status.h>
#include <stdint.h>

/* Sample-owned declarations, not a supported Crux platform API.
 * The composition serialises Time calls and supplies monotonic milliseconds. */
typedef struct {
    uint32_t cycle;
    crux_status_t status;
    int64_t utc_seconds; /* Meaningful only when status == CRUX_OK. */
} periodic_reading_t;

typedef struct {
    int64_t deadline_ms;
    int64_t period_ms;
    uint64_t skipped;
} periodic_schedule_t;

#ifdef __cplusplus
extern "C" {
#endif
periodic_reading_t periodic_observe(uint32_t cycle);
crux_status_t periodic_schedule_advance(periodic_schedule_t *schedule, int64_t now_ms);
#ifdef __cplusplus
}
#endif
#endif
