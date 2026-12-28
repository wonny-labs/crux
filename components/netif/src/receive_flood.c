/* SPDX-License-Identifier: Apache-2.0 */
#include "receive_flood.h"

#define MS_PER_S 1000u

/* What a counter gained. It may have wrapped. A gain above half its range is taken as a counter
 * that started again, and gives nothing. That holds only for a counter that started again from
 * below half its range: from a higher count it looks like a wrap, and can show as one false flood.
 */
static uint32_t gained(uint32_t now, uint32_t before)
{
    const uint32_t gain = now - before;

    return gain > (uint32_t)INT32_MAX ? 0u : gain;
}

receive_flood_event_t crux_netif_receive_flood_update(receive_flood_t *state, uint64_t now_ms,
                                                      receive_count_t count, uint32_t limit)
{
    if (!state->sampled) {
        state->sampled = true;
        state->last_ms = now_ms;
        state->last = count;
        return RECEIVE_FLOOD_NONE;
    }
    const uint64_t begin_ms = state->last_ms;

    if (now_ms <= begin_ms) {
        return RECEIVE_FLOOD_NONE;
    }
    const uint64_t elapsed_ms = now_ms - begin_ms;
    const uint32_t frames = gained(count.frames, state->last.frames);
    const uint32_t dropped = gained(count.dropped, state->last.dropped);
    const uint64_t rate = (uint64_t)frames * MS_PER_S / elapsed_ms;

    state->last_ms = now_ms;
    state->last = count;
    if (!state->active) {
        if (rate < limit) {
            return RECEIVE_FLOOD_NONE;
        }
        state->active = true;
        state->started_ms = begin_ms;
        state->busy_ms = now_ms;
        state->quiet_frames = 0u;
        state->quiet_dropped = 0u;
        state->rate = rate > UINT32_MAX ? UINT32_MAX : (uint32_t)rate;
        state->frames = frames;
        state->dropped = dropped;
        state->duration_ms = now_ms - begin_ms;
        state->floods++;
        return RECEIVE_FLOOD_STARTED;
    }
    state->quiet_frames += frames;
    state->quiet_dropped += dropped;
    if (rate * 2u >= limit) {
        state->busy_ms = now_ms;
        state->frames += state->quiet_frames;
        state->dropped += state->quiet_dropped;
        state->quiet_frames = 0u;
        state->quiet_dropped = 0u;
        state->duration_ms = now_ms - state->started_ms;
        return RECEIVE_FLOOD_NONE;
    }
    if (now_ms - state->busy_ms < RECEIVE_FLOOD_QUIET_MS) {
        return RECEIVE_FLOOD_NONE;
    }
    state->active = false;
    state->total_ms += state->duration_ms;
    return RECEIVE_FLOOD_ENDED;
}
