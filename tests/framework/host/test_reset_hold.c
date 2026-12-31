/* SPDX-License-Identifier: Apache-2.0 */

/* The hold rule of the reset input (reset_hold.h) with the patterns that an input can show at the
 * start of the device. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "reset_hold.h"

static int failures;
static int checks;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

#define HOLD_MS 10000u

typedef bool (*pattern_t)(uint32_t ms);

typedef struct {
    reset_hold_state_t end;
    uint32_t after_ms;
    bool held;    /* the rule asked to keep holding */
    bool release; /* the rule asked for the release */
} run_t;

/* Sample a pattern from this uptime on until the rule ends. */
static run_t run_from(uint32_t start, pattern_t pattern)
{
    reset_hold_t hold;
    run_t run = {.end = RESET_HOLD_WAITING};

    crux_framework_reset_hold_init(&hold, HOLD_MS);
    for (uint32_t ms = 0; ms <= 60000u; ms += RESET_HOLD_SAMPLE_MS) {
        run.end = crux_framework_reset_hold_step(&hold, start + ms, pattern(ms));
        run.after_ms = ms;
        run.held = run.held || run.end == RESET_HOLD_HOLDING;
        run.release = run.release || run.end == RESET_HOLD_RELEASE;
        if (run.end >= RESET_HOLD_IDLE) {
            break;
        }
    }
    return run;
}

static run_t run(pattern_t pattern)
{
    return run_from(0u, pattern);
}

static bool idle(uint32_t ms)
{
    (void)ms;
    return false;
}

static bool stuck(uint32_t ms)
{
    (void)ms;
    return true;
}

static bool early(uint32_t ms)
{
    return ms < HOLD_MS - 100u;
}

static bool good(uint32_t ms)
{
    return ms < HOLD_MS + 1500u;
}

static bool late(uint32_t ms)
{
    return ms < HOLD_MS + RESET_HOLD_RELEASE_MS + 200u;
}

/* The contact bounces when the device starts, not active at the first sample, and at the release.
 */
static bool bounce(uint32_t ms)
{
    if (ms < 100u) {
        return (ms / 20u) % 2u == 1u;
    }
    return ms < HOLD_MS + 1000u ||
           (ms < HOLD_MS + 1200u && (ms / 20u) % 2u == 0u);
}

/* Never active for the hold time and never released for long. */
static bool chatter(uint32_t ms)
{
    return (ms / 40u) % 2u == 0u;
}

/* One sample that is not active, half a second after the press. */
static bool glitch(uint32_t ms)
{
    return ms != 500u && ms < HOLD_MS + 2000u;
}

/* The same in the middle of the hold time. */
static bool late_glitch(uint32_t ms)
{
    return ms != 5000u && ms < HOLD_MS + 6500u;
}

/* Active for as long as a contact bounces, once. */
static bool spike(uint32_t ms)
{
    return ms == 20u;
}

static void test_patterns(void)
{
    run_t result = run(idle);

    CHECK(result.end == RESET_HOLD_IDLE && !result.held);
    CHECK(result.after_ms == RESET_HOLD_SETTLE_MS);

    result = run(stuck);
    CHECK(result.end == RESET_HOLD_CANCELLED && result.held && result.release);
    CHECK(result.after_ms == HOLD_MS + RESET_HOLD_RELEASE_MS);

    result = run(early);
    CHECK(result.end == RESET_HOLD_CANCELLED && result.held && !result.release);

    result = run(good);
    CHECK(result.end == RESET_HOLD_REQUESTED && result.held && result.release);
    CHECK(result.after_ms == HOLD_MS + 1500u + RESET_HOLD_SETTLE_MS);

    result = run(late);
    CHECK(result.end == RESET_HOLD_CANCELLED && result.release);

    result = run(bounce);
    CHECK(result.end == RESET_HOLD_REQUESTED);

    result = run(chatter);
    CHECK(result.end == RESET_HOLD_CANCELLED && !result.release);
    CHECK(result.after_ms <= HOLD_MS + RESET_HOLD_GRACE_MS);

    result = run(glitch);
    CHECK(result.end == RESET_HOLD_REQUESTED);

    result = run(late_glitch);
    CHECK(result.end == RESET_HOLD_CANCELLED && !result.release);

    result = run(spike);
    CHECK(result.end == RESET_HOLD_CANCELLED && !result.release);
}

/* The uptime wraps while the input is held. */
static void test_wrap(void)
{
    CHECK(run_from(0u - 5000u, good).end == RESET_HOLD_REQUESTED);
    CHECK(run_from(0u - 5000u, stuck).end == RESET_HOLD_CANCELLED);
    CHECK(run_from(0u - 20u, idle).end == RESET_HOLD_IDLE);
}

/* A read that takes long says nothing about the time between two samples. */
static void test_blocking_read(void)
{
    reset_hold_t hold;

    /* Two active samples with the hold time between them are no hold. */
    crux_framework_reset_hold_init(&hold, HOLD_MS);
    CHECK(crux_framework_reset_hold_step(&hold, 0u, true) == RESET_HOLD_HOLDING);
    CHECK(crux_framework_reset_hold_step(&hold, HOLD_MS, true) == RESET_HOLD_CANCELLED);

    /* Nor are two samples that are not active with the time between them a release. */
    crux_framework_reset_hold_init(&hold, HOLD_MS);
    for (uint32_t ms = 0; ms <= HOLD_MS; ms += RESET_HOLD_SAMPLE_MS) {
        (void)crux_framework_reset_hold_step(&hold, ms, true);
    }
    CHECK(hold.state == RESET_HOLD_RELEASE);
    CHECK(crux_framework_reset_hold_step(&hold, HOLD_MS + 20u, false) == RESET_HOLD_RELEASE);
    CHECK(crux_framework_reset_hold_step(&hold, HOLD_MS + 1000u, false) == RESET_HOLD_CANCELLED);

    /* A slow input that is not active only makes the start longer. */
    crux_framework_reset_hold_init(&hold, HOLD_MS);
    CHECK(crux_framework_reset_hold_step(&hold, 0u, false) == RESET_HOLD_WAITING);
    CHECK(crux_framework_reset_hold_step(&hold, 1000u, false) == RESET_HOLD_IDLE);
}

/* Samples that come faster than planned do not end the hold time after a bounce. */
static void test_fast_samples(void)
{
    reset_hold_t hold;

    crux_framework_reset_hold_init(&hold, HOLD_MS);
    CHECK(crux_framework_reset_hold_step(&hold, 0u, true) == RESET_HOLD_HOLDING);
    CHECK(crux_framework_reset_hold_step(&hold, 5u, false) == RESET_HOLD_HOLDING);
    CHECK(crux_framework_reset_hold_step(&hold, 10u, true) == RESET_HOLD_HOLDING);
    CHECK(crux_framework_reset_hold_step(&hold, 10u, true) == RESET_HOLD_HOLDING);
}

/* An end stays. */
static void test_end_stays(void)
{
    reset_hold_t hold;

    crux_framework_reset_hold_init(&hold, HOLD_MS);
    for (uint32_t ms = 0; ms <= RESET_HOLD_SETTLE_MS; ms += RESET_HOLD_SAMPLE_MS) {
        (void)crux_framework_reset_hold_step(&hold, ms, false);
    }
    CHECK(hold.state == RESET_HOLD_IDLE);
    CHECK(crux_framework_reset_hold_step(&hold, 80u, true) == RESET_HOLD_IDLE);
}

int main(void)
{
    test_patterns();
    test_wrap();
    test_blocking_read();
    test_fast_samples();
    test_end_stays();
    printf("reset hold: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
