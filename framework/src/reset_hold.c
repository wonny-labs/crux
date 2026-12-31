/* SPDX-License-Identifier: Apache-2.0 */

#include "reset_hold.h"

void crux_framework_reset_hold_init(reset_hold_t *hold, uint32_t hold_ms)
{
    *hold = (reset_hold_t){.hold_ms = hold_ms};
}

/* Whether the input counts as released with this sample. */
static bool settled_inactive(reset_hold_t *hold, uint32_t now_ms, bool active)
{
    if (active) {
        hold->released = false;
        return false;
    }
    if (!hold->released) {
        hold->released = true;
        hold->released_ms = now_ms;
    }
    return now_ms - hold->released_ms >= RESET_HOLD_SETTLE_MS;
}

static reset_hold_state_t waiting(reset_hold_t *hold, uint32_t now_ms, bool active, bool inactive)
{
    if (active) {
        hold->pressed_ms = now_ms;
        hold->active_ms = now_ms;
        return RESET_HOLD_HOLDING;
    }
    return inactive ? RESET_HOLD_IDLE : RESET_HOLD_WAITING;
}

static reset_hold_state_t holding(reset_hold_t *hold, uint32_t now_ms, bool active, bool inactive)
{
    if (inactive) {
        return RESET_HOLD_CANCELLED;
    }
    if (active && hold->interrupted) {
        hold->active_ms = now_ms;
    }
    hold->interrupted = !active;
    if (active && now_ms - hold->active_ms >= hold->hold_ms) {
        hold->complete_ms = now_ms;
        return RESET_HOLD_RELEASE;
    }
    return now_ms - hold->pressed_ms >= hold->hold_ms + RESET_HOLD_GRACE_MS ? RESET_HOLD_CANCELLED
                                                                            : RESET_HOLD_HOLDING;
}

static reset_hold_state_t releasing(const reset_hold_t *hold, uint32_t now_ms, bool inactive)
{
    if (inactive) {
        return RESET_HOLD_REQUESTED;
    }
    return now_ms - hold->complete_ms >= RESET_HOLD_RELEASE_MS ? RESET_HOLD_CANCELLED
                                                               : RESET_HOLD_RELEASE;
}

reset_hold_state_t crux_framework_reset_hold_step(reset_hold_t *hold, uint32_t now_ms, bool active)
{
    const bool gap = hold->sampled && now_ms - hold->last_ms > RESET_HOLD_GAP_MS;
    const bool inactive = settled_inactive(hold, now_ms, active);

    hold->sampled = true;
    hold->last_ms = now_ms;
    switch (hold->state) {
    case RESET_HOLD_WAITING:
        hold->state = waiting(hold, now_ms, active, inactive);
        break;
    case RESET_HOLD_HOLDING:
        hold->state = gap ? RESET_HOLD_CANCELLED : holding(hold, now_ms, active, inactive);
        break;
    case RESET_HOLD_RELEASE:
        hold->state = gap ? RESET_HOLD_CANCELLED : releasing(hold, now_ms, inactive);
        break;
    default:
        break;
    }
    return hold->state;
}
