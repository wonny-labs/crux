/* SPDX-License-Identifier: Apache-2.0 */
/* When the listener may report that SSH makes progress: never while a live connection hangs. */
#include "crux_ssh_progress.h"
#include "ssh_check.h"

#include <stddef.h>
#include <stdint.h>

#define SLOTS 3u

static void test_a_listener_without_connections_reports_every_pass(void)
{
    crux_ssh_progress_slot_t slots[SLOTS] = {{0}};

    SSH_CHECK(crux_ssh_progress_due(slots, SLOTS));
    SSH_CHECK(crux_ssh_progress_due(slots, SLOTS));
    SSH_CHECK(crux_ssh_progress_due(slots, 0u));
}

static void test_a_connection_that_hangs_ends_the_reports(void)
{
    crux_ssh_progress_slot_t slots[SLOTS] = {{0}};

    slots[1] = (crux_ssh_progress_slot_t){.live = true, .passes = 1u};
    SSH_CHECK(crux_ssh_progress_due(slots, SLOTS));
    /* The listener passes more often than a worker, and a worker that hangs never passes. */
    SSH_CHECK(!crux_ssh_progress_due(slots, SLOTS));
    SSH_CHECK(!crux_ssh_progress_due(slots, SLOTS));
    slots[1].passes = 2u;
    SSH_CHECK(crux_ssh_progress_due(slots, SLOTS));
    /* The connection ended. */
    slots[1].live = false;
    SSH_CHECK(crux_ssh_progress_due(slots, SLOTS));
    SSH_CHECK(crux_ssh_progress_due(slots, SLOTS));
}

static void test_a_healthy_connection_does_not_hide_one_that_hangs(void)
{
    crux_ssh_progress_slot_t slots[SLOTS] = {
        {.live = true, .passes = 1u}, {.live = true, .passes = 1u}, {0}};

    SSH_CHECK(crux_ssh_progress_due(slots, SLOTS));
    for (uint32_t pass = 2u; pass < 10u; ++pass) {
        slots[0].passes = pass;
        SSH_CHECK(!crux_ssh_progress_due(slots, SLOTS));
    }
    /* What the healthy one did meanwhile still counts, though it does nothing now. */
    slots[1].passes = 2u;
    SSH_CHECK(crux_ssh_progress_due(slots, SLOTS));
    SSH_CHECK(!crux_ssh_progress_due(slots, SLOTS));
}

/* The provider counts the start of a connection as a pass and never sets the count back, so the
 * next connection of a slot reports although the listener saw the slot free in no pass. */
static void test_the_next_connection_of_a_slot_reports(void)
{
    crux_ssh_progress_slot_t slots[SLOTS] = {{.live = true, .passes = 7u}};

    SSH_CHECK(crux_ssh_progress_due(slots, SLOTS));
    slots[0].passes = 8u;
    SSH_CHECK(crux_ssh_progress_due(slots, SLOTS));
}

static void test_the_count_may_wrap(void)
{
    crux_ssh_progress_slot_t slots[SLOTS] = {{.live = true, .passes = UINT32_MAX}};

    SSH_CHECK(crux_ssh_progress_due(slots, SLOTS));
    slots[0].passes = 0u;
    SSH_CHECK(crux_ssh_progress_due(slots, SLOTS));
    SSH_CHECK(!crux_ssh_progress_due(slots, SLOTS));
}

int main(void)
{
    test_a_listener_without_connections_reports_every_pass();
    test_a_connection_that_hangs_ends_the_reports();
    test_a_healthy_connection_does_not_hide_one_that_hangs();
    test_the_next_connection_of_a_slot_reports();
    test_the_count_may_wrap();
    if (ssh_check_failures != 0u) {
        printf("%u failures\n", ssh_check_failures);
        return 1;
    }
    printf("SSH progress: all pass.\n");
    return 0;
}
