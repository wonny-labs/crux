/* SPDX-License-Identifier: Apache-2.0 */
#ifndef RESET_HOLD_H
#define RESET_HOLD_H

/*
 * The hold rule of the reset input (specification section 5.3): the input must be active for the
 * whole hold time and then be released in time. The release keeps an input that is stuck active
 * from erasing the device at every start, and one press from erasing it twice. Label:
 * project-specific; a button held at power-on is documented but optional.
 *
 * ISO C with no call to the system, so that a host test runs it with every pattern
 * (tests/framework/host/test_reset_hold.c). Times wrap.
 */

#include <stdbool.h>
#include <stdint.h>

#define RESET_HOLD_SAMPLE_MS 20u
/* Not active for this long, in a row, is a released input: longer than the bounce of a contact. */
#define RESET_HOLD_SETTLE_MS 60u
/* The hold time starts again after a sample that is not active, and must be complete this long
 * after the first active one at the latest. So an input that chatters ends in a normal start. */
#define RESET_HOLD_GRACE_MS 2000u
/* The time to release the input after the hold time. */
#define RESET_HOLD_RELEASE_MS 5000u
/* Two samples further apart do not show that the input stayed active in between. */
#define RESET_HOLD_GAP_MS 200u

typedef enum {
    RESET_HOLD_WAITING = 0, /* not active so far, and not for long enough to tell */
    RESET_HOLD_HOLDING,
    RESET_HOLD_RELEASE, /* the hold time is over: release now */
    /* The ends. */
    RESET_HOLD_IDLE,      /* never active */
    RESET_HOLD_CANCELLED, /* released too early or too late */
    RESET_HOLD_REQUESTED,
} reset_hold_state_t;

typedef struct {
    reset_hold_state_t state;
    uint32_t hold_ms;
    bool sampled;         /* last_ms holds a sample */
    bool released;        /* released_ms holds the first sample of a row that is not active */
    bool interrupted;     /* the last sample was not active: the hold time starts again */
    uint32_t last_ms;
    uint32_t released_ms;
    uint32_t pressed_ms;  /* the first active sample */
    uint32_t active_ms;   /* the first active sample of the current row */
    uint32_t complete_ms; /* the end of the hold time */
} reset_hold_t;

void crux_framework_reset_hold_init(reset_hold_t *hold, uint32_t hold_ms);

/* One sample, every RESET_HOLD_SAMPLE_MS, until the state is an end. */
reset_hold_state_t crux_framework_reset_hold_step(reset_hold_t *hold, uint32_t now_ms, bool active);

#endif
