/* SPDX-License-Identifier: Apache-2.0 */

/* The supervisor's decisions (specification sections 4.1 to 4.4): step deadlines, channel expiry
 * and the latch. Plain C, no Crux or Zephyr include. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "supervision.h"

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

static const char *const names[] = {"time", "reboot", "app"};
#define COUNT (sizeof names / sizeof names[0])

static void test_nothing_to_supervise_feeds(void)
{
    supervision_t state;

    crux_framework_supervision_init(&state);
    for (uint64_t now = 0; now < 10000u; now += 1000u) {
        CHECK(crux_framework_supervision_poll(
                  &state, now, &(supervision_channels_t){names, COUNT, 0u}) == SUPERVISION_FEED);
    }
}

static void test_a_step_within_its_deadline_feeds(void)
{
    supervision_t state;

    crux_framework_supervision_init(&state);
    crux_framework_supervision_begin_step(&state, 100u, "web management", 5000u);
    CHECK(crux_framework_supervision_poll(
              &state, 5100u, &(supervision_channels_t){names, COUNT, 0u}) == SUPERVISION_FEED);
    crux_framework_supervision_end_step(&state);
    CHECK(crux_framework_supervision_poll(
              &state, 999999u, &(supervision_channels_t){names, COUNT, 0u}) == SUPERVISION_FEED);
}

static void test_a_step_past_its_deadline_latches_once_and_names_the_step(void)
{
    supervision_t state;

    crux_framework_supervision_init(&state);
    crux_framework_supervision_begin_step(&state, 100u, "command line", 5000u);
    CHECK(crux_framework_supervision_poll(
              &state, 5101u, &(supervision_channels_t){names, COUNT, 0u}) == SUPERVISION_LATCH);
    CHECK(state.latched);
    CHECK(state.reason == BOOT_FAULT_DEADLINE);
    CHECK(strcmp(state.name, "command line") == 0);
    /* Feeding stays stopped, and the record is written once. */
    CHECK(crux_framework_supervision_poll(
              &state, 5102u, &(supervision_channels_t){names, COUNT, 0u}) == SUPERVISION_STOPPED);
    crux_framework_supervision_end_step(&state);
    CHECK(crux_framework_supervision_poll(
              &state, 6000u, &(supervision_channels_t){names, COUNT, 0u}) == SUPERVISION_STOPPED);
}

static void test_a_step_without_a_deadline_never_latches(void)
{
    supervision_t state;

    crux_framework_supervision_init(&state);
    crux_framework_supervision_begin_step(&state, 0u, "clock", 0u);
    CHECK(crux_framework_supervision_poll(&state, UINT64_C(1) << 40,
                                          &(supervision_channels_t){names, COUNT, 0u}) ==
          SUPERVISION_FEED);
}

static void test_an_expired_channel_latches_and_names_the_channel(void)
{
    supervision_t state;

    crux_framework_supervision_init(&state);
    CHECK(crux_framework_supervision_poll(
              &state, 10u, &(supervision_channels_t){names, COUNT, 1u << 1}) == SUPERVISION_LATCH);
    CHECK(state.reason == BOOT_FAULT_CHANNEL);
    CHECK(strcmp(state.name, "reboot") == 0);
    CHECK(crux_framework_supervision_poll(&state, 20u,
                                          &(supervision_channels_t){names, COUNT, 1u << 1}) ==
          SUPERVISION_STOPPED);
}

static void test_the_lowest_expired_channel_is_named(void)
{
    supervision_t state;

    crux_framework_supervision_init(&state);
    CHECK(crux_framework_supervision_poll(
              &state, 10u, &(supervision_channels_t){names, COUNT, (1u << 2) | (1u << 0)}) ==
          SUPERVISION_LATCH);
    CHECK(strcmp(state.name, "time") == 0);
}

static void test_a_step_deadline_wins_over_a_channel(void)
{
    supervision_t state;

    crux_framework_supervision_init(&state);
    crux_framework_supervision_begin_step(&state, 0u, "web management", 10u);
    CHECK(crux_framework_supervision_poll(
              &state, 11u, &(supervision_channels_t){names, COUNT, 1u}) == SUPERVISION_LATCH);
    CHECK(state.reason == BOOT_FAULT_DEADLINE);
}

static void test_an_expired_bit_without_a_name_still_latches(void)
{
    supervision_t state;

    crux_framework_supervision_init(&state);
    CHECK(crux_framework_supervision_poll(
              &state, 10u, &(supervision_channels_t){names, COUNT, 1u << 5}) == SUPERVISION_LATCH);
    CHECK(state.reason == BOOT_FAULT_CHANNEL);
    CHECK(strcmp(state.name, "channel 5") == 0);
}

static void test_an_outside_latch_stops_feeding_once(void)
{
    supervision_t state;

    crux_framework_supervision_init(&state);
    CHECK(crux_framework_supervision_latch(&state, BOOT_FAULT_STOP, "application"));
    CHECK(!crux_framework_supervision_latch(&state, BOOT_FAULT_FATAL, "other"));
    CHECK(state.reason == BOOT_FAULT_STOP);
    CHECK(crux_framework_supervision_poll(
              &state, 10u, &(supervision_channels_t){names, COUNT, 0u}) == SUPERVISION_STOPPED);
}

/* The supervisor learns of an outside latch once, so that it writes the record, calls safe_state
 * and resets (specification section 4.8: a stop that returns an error). A latch that a poll found
 * is reported by that poll, not again. */
static void test_an_outside_latch_is_reported_once(void)
{
    supervision_t state;
    boot_fault_reason_t reason = BOOT_FAULT_NONE;
    char name[BOOT_NAME_SIZE] = "";

    crux_framework_supervision_init(&state);
    CHECK(!crux_framework_supervision_take_report(&state, &reason, name));
    CHECK(crux_framework_supervision_latch(&state, BOOT_FAULT_STOP, "application"));
    CHECK(crux_framework_supervision_take_report(&state, &reason, name));
    CHECK(reason == BOOT_FAULT_STOP);
    CHECK(strcmp(name, "application") == 0);
    CHECK(!crux_framework_supervision_take_report(&state, &reason, name));

    crux_framework_supervision_init(&state);
    crux_framework_supervision_begin_step(&state, 0u, "application", 5u);
    CHECK(crux_framework_supervision_poll(
              &state, 6u, &(supervision_channels_t){names, COUNT, 0u}) == SUPERVISION_LATCH);
    CHECK(!crux_framework_supervision_take_report(&state, &reason, name));
    CHECK(!crux_framework_supervision_take_report(NULL, &reason, name));
}

/* What a restart asks before its reset. */
static bool fault_at(supervision_t *state, uint64_t now, uint32_t expired, const char *expected,
                     boot_fault_reason_t expected_reason)
{
    boot_fault_reason_t reason = BOOT_FAULT_NONE;
    char name[BOOT_NAME_SIZE] = "";
    const supervision_channels_t channels = {names, COUNT, expired};

    return crux_framework_supervision_fault(state, now, &channels, &reason, name) &&
           reason == expected_reason && strcmp(name, expected) == 0;
}

static void test_a_fault_that_is_due_is_latched_when_it_is_asked_for(void)
{
    supervision_t state;
    boot_fault_reason_t reason = BOOT_FAULT_NONE;
    char name[BOOT_NAME_SIZE] = "";

    crux_framework_supervision_init(&state);
    CHECK(!crux_framework_supervision_fault(
        &state, 100u, &(supervision_channels_t){names, COUNT, 0u}, &reason, name));
    CHECK(crux_framework_supervision_poll(
              &state, 100u, &(supervision_channels_t){names, COUNT, 0u}) == SUPERVISION_FEED);
    crux_framework_supervision_begin_step(&state, 100u, "app stop", 10u);
    CHECK(!fault_at(&state, 110u, 0u, "app stop", BOOT_FAULT_DEADLINE));
    CHECK(fault_at(&state, 111u, 0u, "app stop", BOOT_FAULT_DEADLINE));
    /* The step ends late: the fault stays, and the supervisor carries it out once. */
    crux_framework_supervision_end_step(&state);
    CHECK(fault_at(&state, 112u, 2u, "app stop", BOOT_FAULT_DEADLINE));
    CHECK(crux_framework_supervision_poll(
              &state, 113u, &(supervision_channels_t){names, COUNT, 0u}) == SUPERVISION_STOPPED);
    CHECK(crux_framework_supervision_take_report(&state, &reason, name));
    CHECK(reason == BOOT_FAULT_DEADLINE);
    CHECK(!crux_framework_supervision_take_report(&state, &reason, name));
}

static void test_a_latched_fault_and_an_expired_channel_are_told_when_asked_for(void)
{
    supervision_t state;

    crux_framework_supervision_init(&state);
    CHECK(fault_at(&state, 1u, 2u, "reboot", BOOT_FAULT_CHANNEL));
    crux_framework_supervision_init(&state);
    (void)crux_framework_supervision_latch(&state, BOOT_FAULT_STOP, "app stop");
    CHECK(fault_at(&state, 1u, 2u, "app stop", BOOT_FAULT_STOP));
    /* One that the supervisor's own poll found is not reported to it again. */
    crux_framework_supervision_init(&state);
    CHECK(crux_framework_supervision_poll(
              &state, 1u, &(supervision_channels_t){names, COUNT, 1u}) == SUPERVISION_LATCH);
    CHECK(fault_at(&state, 2u, 1u, "time", BOOT_FAULT_CHANNEL));
    CHECK(!crux_framework_supervision_take_report(&state, NULL, NULL));
    CHECK(!crux_framework_supervision_fault(NULL, 1u, NULL, NULL, NULL));
}

static void test_a_long_name_is_cut(void)
{
    supervision_t state;

    crux_framework_supervision_init(&state);
    crux_framework_supervision_begin_step(&state, 0u, "a step name much longer than the field", 1u);
    CHECK(crux_framework_supervision_poll(
              &state, 2u, &(supervision_channels_t){names, COUNT, 0u}) == SUPERVISION_LATCH);
    CHECK(strlen(state.name) == BOOT_NAME_SIZE - 1u);
}

static void test_the_timing_rule(void)
{
    CHECK(crux_framework_supervision_timing_valid(8000u, 1000u));
    CHECK(crux_framework_supervision_timing_valid(2000u, 1000u));
    CHECK(!crux_framework_supervision_timing_valid(1999u, 1000u));
    CHECK(!crux_framework_supervision_timing_valid(0u, 1000u));
    CHECK(!crux_framework_supervision_timing_valid(8000u, 0u));
}

static void test_null_arguments_are_harmless(void)
{
    crux_framework_supervision_init(NULL);
    crux_framework_supervision_begin_step(NULL, 0u, "x", 1u);
    crux_framework_supervision_end_step(NULL);
    CHECK(crux_framework_supervision_poll(NULL, 0u, &(supervision_channels_t){names, COUNT, 0u}) ==
          SUPERVISION_STOPPED);
    CHECK(!crux_framework_supervision_latch(NULL, BOOT_FAULT_STOP, "x"));

    supervision_t state;

    crux_framework_supervision_init(&state);
    CHECK(crux_framework_supervision_poll(&state, 0u, &(supervision_channels_t){NULL, 0u, 1u}) ==
          SUPERVISION_LATCH);
}

int main(void)
{
    test_nothing_to_supervise_feeds();
    test_a_step_within_its_deadline_feeds();
    test_a_step_past_its_deadline_latches_once_and_names_the_step();
    test_a_step_without_a_deadline_never_latches();
    test_an_expired_channel_latches_and_names_the_channel();
    test_the_lowest_expired_channel_is_named();
    test_a_step_deadline_wins_over_a_channel();
    test_an_expired_bit_without_a_name_still_latches();
    test_an_outside_latch_stops_feeding_once();
    test_a_fault_that_is_due_is_latched_when_it_is_asked_for();
    test_a_latched_fault_and_an_expired_channel_are_told_when_asked_for();
    test_a_long_name_is_cut();
    test_an_outside_latch_is_reported_once();
    test_the_timing_rule();
    test_null_arguments_are_harmless();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
