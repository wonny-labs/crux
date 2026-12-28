/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_NETIF_RECEIVE_FLOOD_H
#define CRUX_NETIF_RECEIVE_FLOOD_H

/*
 * Tells from the receive counters of one network interface when a flood of frames starts and ends.
 * It only observes: nothing here limits or drops a frame.
 *
 * A flood starts when the mean rate since the last sample reaches the limit. It ends when the rate
 * has stayed below half of the limit for RECEIVE_FLOOD_QUIET_MS, so that floods with shorter pauses
 * count as one. Its duration and its frames leave out that quiet time.
 */

#include <stdbool.h>
#include <stdint.h>

#define RECEIVE_FLOOD_QUIET_MS 10000u

/* Counters of the interface since its start. They may wrap. */
typedef struct {
    uint32_t frames;  /* every frame that the driver took, the dropped ones included */
    uint32_t dropped; /* those that did not reach a protocol */
} receive_count_t;

typedef enum {
    RECEIVE_FLOOD_NONE = 0,
    RECEIVE_FLOOD_STARTED,
    RECEIVE_FLOOD_ENDED,
} receive_flood_event_t;

typedef struct {
    bool sampled; /* last_ms and last hold a sample */
    bool active;
    uint64_t last_ms;
    receive_count_t last;
    uint64_t started_ms;
    uint64_t busy_ms;       /* the last sample at or above half of the limit */
    uint64_t quiet_frames;  /* since busy_ms, not yet part of the flood */
    uint64_t quiet_dropped; /* the same */
    /* The present flood, or the last one. */
    uint32_t rate; /* frames per second at its start */
    uint64_t frames;
    uint64_t dropped;
    uint64_t duration_ms;
    /* Since the start of the device. */
    uint32_t floods;
    uint64_t total_ms; /* of the floods that have ended */
} receive_flood_t;

/* Take a sample. state is zero before the first one, now_ms never goes back, and limit is the rate
 * in frames per second, above zero. One caller at a time for each state. */
receive_flood_event_t crux_netif_receive_flood_update(receive_flood_t *state, uint64_t now_ms,
                                                      receive_count_t count, uint32_t limit);

#endif
