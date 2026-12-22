/* SPDX-License-Identifier: Apache-2.0 */
/*
 * How long a provider's loop waits for a client: each rule by example, then whole waits against
 * clients that send nothing, that never stop sending, and that do both.
 */
#include "crux_ssh_wait.h"
#include "ssh_check.h"

#include <stddef.h>

#define DEADLINE_MS 100000
#define TICK_MS 50
#define WAIT_MS 200

static void test_a_silent_client_is_waited_for_in_ticks(void)
{
    SSH_CHECK(crux_ssh_wait_next(DEADLINE_MS, DEADLINE_MS - 200, false, TICK_MS) == TICK_MS);
    SSH_CHECK(crux_ssh_wait_next(DEADLINE_MS, DEADLINE_MS - TICK_MS, false, TICK_MS) == TICK_MS);
    /* The last wait is shorter, so that it ends at the deadline. */
    SSH_CHECK(crux_ssh_wait_next(DEADLINE_MS, DEADLINE_MS - 49, false, TICK_MS) == 49);
    SSH_CHECK(crux_ssh_wait_next(DEADLINE_MS, DEADLINE_MS - 1, false, TICK_MS) == 1);
    /* A distance beyond 32 bits is still one tick. */
    SSH_CHECK(crux_ssh_wait_next(INT64_MAX, 0, false, TICK_MS) == TICK_MS);
}

static void test_a_message_is_tried_at_once(void)
{
    SSH_CHECK(crux_ssh_wait_next(DEADLINE_MS, DEADLINE_MS - 200, true, TICK_MS) == 0);
    SSH_CHECK(crux_ssh_wait_next(DEADLINE_MS, DEADLINE_MS - 1, true, TICK_MS) == 0);
}

static void test_the_deadline_ends_the_wait_whatever_the_client_sent(void)
{
    for (int late = 0; late < 3; ++late) {
        SSH_CHECK(crux_ssh_wait_next(DEADLINE_MS, DEADLINE_MS + late, false, TICK_MS) ==
                  CRUX_SSH_WAIT_OVER);
        SSH_CHECK(crux_ssh_wait_next(DEADLINE_MS, DEADLINE_MS + late, true, TICK_MS) ==
                  CRUX_SSH_WAIT_OVER);
    }
}

/* Runs one wait as the provider does. A pass takes pass_ms, and the client sends in the passes that
 * the bits of pattern name. Returns how long the wait took, or -1 if it did not end. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a bit pattern and a time, distinct roles
static int64_t run_wait(uint32_t pattern, int32_t pass_ms)
{
    int64_t now = 0;

    for (unsigned pass = 0; pass < 10u * WAIT_MS; ++pass) {
        now += pass_ms;
        int32_t next =
            crux_ssh_wait_next(WAIT_MS, now, ((pattern >> (pass % 32u)) & 1u) != 0u, TICK_MS);
        if (next == CRUX_SSH_WAIT_OVER) {
            return now;
        }
        SSH_CHECK(next >= 0 && next <= TICK_MS);
        now += next;
    }
    return -1;
}

static void test_every_wait_ends_within_one_pass_of_its_deadline(void)
{
    static const uint32_t patterns[] = {
        0x00000000u, /* Nothing at all. */
        0xFFFFFFFFu, /* A message in every pass. */
        0x55555555u, 0x80000001u, 0x0000FFFFu, 0xFFFFFFFEu,
    };

    for (size_t index = 0; index < sizeof(patterns) / sizeof(patterns[0]); ++index) {
        for (int32_t pass_ms = 1; pass_ms <= 20; ++pass_ms) {
            int64_t took = run_wait(patterns[index], pass_ms);
            SSH_CHECK(took >= WAIT_MS && took <= WAIT_MS + pass_ms);
        }
    }
}

int main(void)
{
    test_a_silent_client_is_waited_for_in_ticks();
    test_a_message_is_tried_at_once();
    test_the_deadline_ends_the_wait_whatever_the_client_sent();
    test_every_wait_ends_within_one_pass_of_its_deadline();
    if (ssh_check_failures != 0u) {
        printf("%u failures\n", ssh_check_failures);
        return 1;
    }
    printf("SSH waits: all pass.\n");
    return 0;
}
