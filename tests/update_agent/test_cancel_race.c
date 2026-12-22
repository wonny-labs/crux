/* SPDX-License-Identifier: Apache-2.0 */
/*
 * A cancel against the end of its attempt and the begin of the next one. One thread runs two
 * attempts, the main thread cancels the first. The suite holds the cancel right after its first
 * atomic load (atomic_load_hook.h), or after its return when it makes none, lets the first attempt
 * end and the second begin, and only then lets the cancel go on. No sleep: each step waits for the
 * step before it, and the CTest timeout ends a run that hangs.
 */
#include "atomic_load_hook.h"
#include "common.h"

#include <pthread.h>
#include <stdbool.h>
#include <string.h>

/* The steps of the interleaving, in their only order. */
typedef enum {
    STEP_NONE,
    STEP_FIRST_RUNS,     /* the first attempt runs and is held in its progress port */
    STEP_CANCEL_HELD,    /* the cancel has looked at the agent, or has returned */
    STEP_SECOND_RUNS,    /* the first attempt has ended; the second is held in the same place */
    STEP_CANCEL_RETURNED /* the cancel is over */
} step_t;

static pthread_mutex_t step_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t step_changed = PTHREAD_COND_INITIALIZER;
static step_t step;

static uint8_t image[MEDIUM_IMAGE_MAX];
static medium_source_t source_state;
static crux_update_source_t source;

/* The attempts' thread only. */
static unsigned attempt;
static bool attempt_held;

/* The cancelling thread only. */
static _Thread_local bool cancelling;
static bool cancel_held;

static void step_reach(step_t reached)
{
    pthread_mutex_lock(&step_lock);
    if (step < reached) {
        step = reached;
        pthread_cond_broadcast(&step_changed);
    }
    pthread_mutex_unlock(&step_lock);
}

static void step_wait(step_t reached)
{
    pthread_mutex_lock(&step_lock);
    while (step < reached) {
        pthread_cond_wait(&step_changed, &step_lock);
    }
    pthread_mutex_unlock(&step_lock);
}

static void let_the_second_attempt_begin(void)
{
    cancel_held = true;
    step_reach(STEP_CANCEL_HELD);
    step_wait(STEP_SECOND_RUNS);
}

void atomic_load_hook(void)
{
    if (cancelling && !cancel_held) {
        let_the_second_attempt_begin();
    }
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the progress port fixes this signature
static void hold_attempt(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)done;
    (void)total;
    /* In the erase, where a cancel point follows: the checks before it have none. */
    if (attempt_held || phase != CRUX_UPDATE_STATE_ERASED) {
        return;
    }
    attempt_held = true;
    if (attempt == 1u) {
        step_reach(STEP_FIRST_RUNS);
        step_wait(STEP_CANCEL_HELD);
        source_state.fail_reads = true; /* the attempt ends, whether or not the cancel reached it */
    } else {
        step_reach(STEP_SECOND_RUNS);
        step_wait(STEP_CANCEL_RETURNED);
    }
}

static void *two_attempts(void *context)
{
    crux_update_result_t *results = context;
    for (attempt = 1u; attempt <= 2u; attempt++) {
        attempt_held = false;
        source_state.fail_reads = false;
        results[attempt - 1u] = crux_update_begin(&source);
    }
    step_reach(STEP_SECOND_RUNS); /* a refused second attempt must not leave the cancel waiting */
    return NULL;
}

static void cancel_overtaken_by_the_next_attempt(void)
{
    medium_init();
    source = medium_source(&source_state, image, build_image(image, 1, 1, 0));
    start_ok();
    medium_set_progress_hook(hold_attempt);

    crux_update_result_t results[2] = {CRUX_UPDATE_ERR_BUSY, CRUX_UPDATE_ERR_BUSY};
    pthread_t thread;
    CHECK_INT(0, pthread_create(&thread, NULL, two_attempts, results));
    step_wait(STEP_FIRST_RUNS);
    cancelling = true;
    crux_update_result_t cancel = crux_update_cancel();
    cancelling = false;
    if (!cancel_held) {
        let_the_second_attempt_begin();
    }
    step_reach(STEP_CANCEL_RETURNED);
    CHECK_INT(0, pthread_join(thread, NULL));

    CASE("Cancel: the attempt that ran when it was asked for is the one that stops");
    CHECK_INT(CRUX_UPDATE_OK, cancel);
    CHECK_INT(CRUX_UPDATE_ERR_CANCELLED, results[0]);

    CASE("Cancel: an attempt that begins later is not cancelled");
    CHECK_INT(CRUX_UPDATE_OK, results[1]);
    CHECK_INT(CRUX_UPDATE_STATE_WAITING_RESET, state_now());
}

int main(void)
{
    cancel_overtaken_by_the_next_attempt();
    return harness_finish("update_agent_cancel_race");
}
