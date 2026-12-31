/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The security counter check (G8) with the core built with CRUX_UPDATE_AGENT_COUNTER: the
 * comparison with the stored minimum and the running image's verified counter, the store's EMPTY,
 * CORRUPT and IO results, the raise after confirm and its retry at staging, provisioning, and the
 * known limits that the update agent contract lists. A refusal must leave everything untouched: no
 * medium operation (slot, record, image state contract or counter store) and the state it came
 * from.
 */
#include "common.h"
#include "update_agent_port.h"

#include <crux/update_agent_service.h>
#include <string.h>

static uint8_t image[MEDIUM_IMAGE_MAX];
static uint8_t running[MEDIUM_IMAGE_MAX];

#define COUNTER_VALUE_OFFSET (MEDIUM_HEADER_SIZE + 3000u + 8u) /* protected info + entry header */

/* An image of version 1.minor.0 whose protected security counter entry holds @p counter. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): version and counter are distinct inputs
static size_t build_counter(uint8_t *out, uint8_t minor, uint32_t counter)
{
    medium_image_spec_t spec = medium_image_default(1, minor, 0);
    spec.security_counter = counter;
    return medium_image_build(&spec, out, (size_t)MEDIUM_IMAGE_MAX);
}

static size_t build_spec(const medium_image_spec_t *spec)
{
    return medium_image_build(spec, image, sizeof(image));
}

/* Running 1.running_minor.0 with its counter, signed by the trusted key or not, then start. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): version, counter, store, value
static void fresh_with(uint8_t running_minor, uint32_t running_counter, bool running_trusted,
                       medium_counter_state_t store, uint32_t stored)
{
    medium_init();
    size_t size = build_counter(running, running_minor, running_counter);
    if (!running_trusted) {
        medium_image_sign_with_untrusted_key(running, size);
    }
    medium_slot_load(0, running, size, true);
    medium_counter_set(store, stored);
    start_ok();
    CHECK_INT(CRUX_UPDATE_STATE_IDLE, state_now());
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): version, counter, store, value
static void fresh(uint8_t running_minor, uint32_t running_counter, medium_counter_state_t store,
                  uint32_t stored)
{
    fresh_with(running_minor, running_counter, true, store, stored);
}

static crux_update_result_t begin(const uint8_t *data, size_t size)
{
    medium_source_t state;
    crux_update_source_t source = medium_source(&state, data, size);
    return crux_update_begin(&source);
}

/* A refusal: no medium operation at all, no counter store, state and record unchanged. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a size and a result code, distinct roles
static void expect_refusal(size_t size, crux_update_result_t expected)
{
    crux_update_state_t before = state_now();
    size_t writes = medium_slot_write_count(1);
    size_t stores = medium_counter_store_calls();
    CHECK_INT(expected, begin(image, size));
    CHECK_INT(0, medium_op_count());
    CHECK_INT(writes, medium_slot_write_count(1));
    CHECK_INT(stores, medium_counter_store_calls());
    CHECK_INT(before, state_now());
    CHECK_INT(expected, status_now().last_result);
    CHECK(!medium_record_get(NULL));
}

static uint32_t stored_value(void)
{
    uint32_t value = 0;
    CHECK_INT(MEDIUM_COUNTER_OK, medium_counter_get(&value));
    return value;
}

/* Stages 1.minor.0 with @p counter, boots it on trial and confirms it. */
static void stage_and_confirm(uint8_t minor, uint32_t counter)
{
    size_t size = build_counter(image, minor, counter);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
}

/*
 * Service sets the device back to @p data: it runs, confirmed, the other slot is blank and no
 * attempt is recorded. The counter store is left as it was.
 */
static void set_back_to(const uint8_t *data, size_t size)
{
    crux_image_slot_t run = running_slot_now();
    medium_slot_load(run, data, size, true);
    medium_record_set(NULL);
    for (uint32_t s = 0; s < MEDIUM_SECTOR_COUNT; s++) {
        medium_slot_erase_sector((crux_image_slot_t)(1u - run), s);
    }
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_STATE_IDLE, state_now());
}

static void comparison(void)
{
    size_t size;

    CASE("counter_equal_is_accepted: equal to the stored minimum stages; store unchanged");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 6, 5);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(CRUX_UPDATE_STATE_WAITING_RESET, state_now());
    CHECK_INT(5, stored_value());
    CHECK_INT(0, medium_counter_store_calls());

    CASE("counter_lower_is_refused_before_any_write");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 6, 4);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);

    CASE("counter_higher_is_accepted_store_unchanged: no raise during the attempt");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 6, 9);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(5, stored_value());
    CHECK_INT(0, medium_counter_store_calls());

    CASE("The comparison value is the higher of the stored minimum and the running counter");
    fresh(5, 5, MEDIUM_COUNTER_OK, 3);
    size = build_counter(image, 6, 4);
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER, begin(image, size));
    CHECK_INT(0, medium_counter_store_calls());
}

static void entries(void)
{
    medium_image_spec_t spec;

    CASE("counter_entry_missing_is_refused: no entry in the protected area");
    fresh(5, 1, MEDIUM_COUNTER_OK, 1);
    spec = medium_image_default(1, 6, 0);
    spec.counter_entry = MEDIUM_COUNTER_ENTRY_NONE;
    expect_refusal(build_spec(&spec), CRUX_UPDATE_ERR_COUNTER);

    CASE("counter_entry_missing_is_refused: no protected area at all");
    fresh(5, 1, MEDIUM_COUNTER_OK, 1);
    spec = medium_image_default(1, 6, 0);
    spec.protected_area = false;
    expect_refusal(build_spec(&spec), CRUX_UPDATE_ERR_COUNTER);

    CASE("counter_entry_unprotected_is_ignored: an unsigned entry counts as missing");
    fresh(5, 1, MEDIUM_COUNTER_OK, 1);
    spec = medium_image_default(1, 6, 0);
    spec.counter_entry = MEDIUM_COUNTER_ENTRY_UNPROTECTED;
    spec.security_counter = 9;
    expect_refusal(build_spec(&spec), CRUX_UPDATE_ERR_COUNTER);

    CASE("counter_entry_malformed_is_format: a duplicate entry");
    fresh(5, 1, MEDIUM_COUNTER_OK, 1);
    spec = medium_image_default(1, 6, 0);
    spec.counter_entry = MEDIUM_COUNTER_ENTRY_DUPLICATE;
    expect_refusal(build_spec(&spec), CRUX_UPDATE_ERR_FORMAT);

    CASE("counter_entry_malformed_is_format: an entry of the wrong length");
    fresh(5, 1, MEDIUM_COUNTER_OK, 1);
    spec = medium_image_default(1, 6, 0);
    spec.counter_entry = MEDIUM_COUNTER_ENTRY_SHORT;
    expect_refusal(build_spec(&spec), CRUX_UPDATE_ERR_FORMAT);

    CASE("counter_entry_malformed_is_format: a protected area over 1024 bytes");
    fresh(5, 1, MEDIUM_COUNTER_OK, 1);
    spec = medium_image_default(1, 6, 0);
    spec.protected_extra = 1024u - 12u - 4u + 1u; /* 1025 bytes in all */
    expect_refusal(build_spec(&spec), CRUX_UPDATE_ERR_FORMAT);

    CASE("A protected area of exactly 1024 bytes is accepted");
    fresh(5, 1, MEDIUM_COUNTER_OK, 1);
    spec = medium_image_default(1, 6, 0);
    spec.protected_extra = 1024u - 12u - 4u;
    CHECK_INT(CRUX_UPDATE_OK, begin(image, build_spec(&spec)));
}

static void source_changes(void)
{
    size_t size;

    CASE("counter_changed_between_reads_is_caught: G8 uses the hashed value");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 6, 4);
    {
        medium_source_t state;
        crux_update_source_t source = medium_source(&state, image, size);
        state.mutate = true; /* later reads would show 0xFB, a higher counter */
        state.mutate_offset = COUNTER_VALUE_OFFSET;
        CHECK_INT(CRUX_UPDATE_ERR_COUNTER, crux_update_begin(&source));
        CHECK_INT(0, medium_op_count());
    }

    CASE("counter_changed_between_reads_is_caught: a change after the pass fails at TR12");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 6, 5);
    {
        medium_source_t state;
        crux_update_source_t source = medium_source(&state, image, size);
        state.mutate = true;
        state.mutate_offset = COUNTER_VALUE_OFFSET;
        CHECK_INT(CRUX_UPDATE_ERR_VERIFY, crux_update_begin(&source));
        CHECK_INT(CRUX_UPDATE_STATE_FAILED, state_now());
        CHECK(medium_slot_state(1) != CRUX_IMAGE_SLOT_PENDING_TEST);
        crux_image_attempt_t attempt;
        CHECK(medium_record_get(&attempt));
        CHECK(!attempt.requested);
    }
}

static void store_results(void)
{
    size_t size;

    CASE("store_io_error_refuses: COUNTER_IO, no write");
    fresh(5, 5, MEDIUM_COUNTER_IO, 0);
    size = build_counter(image, 6, 9);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);

    CASE("store_corrupt_falls_back_to_running_counter: lower refused, one event");
    fresh(5, 5, MEDIUM_COUNTER_CORRUPT, 0);
    size = build_counter(image, 6, 4);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);
    CHECK_INT(1, medium_counter_corrupt_calls());
    CHECK(medium_counter_corrupt_recovered());
    CHECK_INT(5, medium_counter_corrupt_value());
    CHECK_INT(MEDIUM_COUNTER_CORRUPT, medium_counter_get(NULL));
    CHECK(status_now().stored_minimum_reset);
    CHECK(status_now().stored_minimum_behind); /* the fallback value is not yet written */

    CASE("store_corrupt_falls_back_to_running_counter: equal accepted, 5 stored at staging");
    size = build_counter(image, 6, 5);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(5, stored_value());
    CHECK_INT(1, medium_counter_corrupt_calls()); /* once per boot */
    {
        size_t store = medium_op_find(MEDIUM_OP_COUNTER_STORE, UINT32_MAX);
        size_t record = medium_op_find(MEDIUM_OP_RECORD_STORE, UINT32_MAX);
        CHECK(store != 0 && store < record);
    }
    CHECK(status_now().stored_minimum_reset); /* since this boot */
    CHECK(!status_now().stored_minimum_behind);

    CASE("stored_minimum_reset: a new boot clears it");
    reboot_and_start();
    CHECK(!status_now().stored_minimum_reset);
    CHECK(!status_now().stored_minimum_behind);

    CASE("store_corrupt_running_unverified_refuses: fail closed, one event, no write");
    fresh_with(5, 5, false, MEDIUM_COUNTER_CORRUPT, 0);
    size = build_counter(image, 6, 9);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(1, medium_counter_corrupt_calls());
    CHECK(!medium_counter_corrupt_recovered());
    CHECK(!status_now().stored_minimum_reset);
    CHECK(!status_now().stored_minimum_behind); /* no verified running counter to compare */
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(1, medium_counter_corrupt_calls()); /* once per boot */

    CASE("service_image_after_corrupt_recovers: a signed running image, then fallback");
    {
        size_t running_size = build_counter(running, 5, 5);
        medium_slot_load(0, running, running_size, true);
        reboot_and_start();
    }
    size = build_counter(image, 6, 5);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(2, medium_counter_corrupt_calls()); /* one in each boot */
    CHECK(medium_counter_corrupt_recovered());
    CHECK_INT(5, stored_value());

    CASE("A corrupt store and a running image that cannot be read refuse");
    fresh(5, 5, MEDIUM_COUNTER_CORRUPT, 0);
    medium_running_read_fails(true);
    size = build_counter(image, 6, 9);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);

    CASE("store_corrupt_running_without_counter_refuses: verified, no counter entry");
    medium_init();
    {
        medium_image_spec_t spec = medium_image_default(1, 5, 0);
        spec.counter_entry = MEDIUM_COUNTER_ENTRY_NONE;
        size = medium_image_build(&spec, running, sizeof(running));
        medium_slot_load(0, running, size, true);
    }
    medium_counter_set(MEDIUM_COUNTER_CORRUPT, 0);
    start_ok();
    size = build_counter(image, 6, 9);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(1, medium_counter_corrupt_calls());
    CHECK(!medium_counter_corrupt_recovered());

    CASE("store_empty_uses_running_counter: lower refused");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    size = build_counter(image, 6, 4);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);
    CHECK_INT(MEDIUM_COUNTER_EMPTY, medium_counter_get(NULL));
    CHECK(status_now().stored_minimum_behind);
    CHECK(!status_now().stored_minimum_reset);

    CASE("store_empty_uses_running_counter: equal accepted, written by the staging raise");
    size = build_counter(image, 6, 5);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(5, stored_value());
    CHECK_INT(0, medium_counter_corrupt_calls());

    CASE("empty_store_unverified_running_refuses: COUNTER_IO, no write, no report");
    fresh_with(5, 5, false, MEDIUM_COUNTER_EMPTY, 0);
    size = build_counter(image, 6, 9);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(0, medium_counter_corrupt_calls());
    CHECK_INT(MEDIUM_COUNTER_EMPTY, medium_counter_get(NULL));

    CASE("An empty store and a running image that cannot be read refuse");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    medium_running_read_fails(true);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);

    CASE("An empty store and a running image without a counter entry refuse");
    medium_init();
    {
        medium_image_spec_t spec = medium_image_default(1, 5, 0);
        spec.counter_entry = MEDIUM_COUNTER_ENTRY_NONE;
        size_t running_size = medium_image_build(&spec, running, sizeof(running));
        medium_slot_load(0, running, running_size, true);
    }
    medium_counter_set(MEDIUM_COUNTER_EMPTY, 0);
    start_ok();
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);

    CASE("running_image_unverified_skips_raise: bad signature, stored minimum only");
    fresh_with(5, 5, false, MEDIUM_COUNTER_OK, 3);
    size = build_counter(image, 6, 2);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);
    size = build_counter(image, 6, 4);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(0, medium_counter_store_calls());
    CHECK_INT(3, stored_value());
    CHECK(!status_now().stored_minimum_behind); /* nothing verified to compare with */

    CASE("running_image_unverified_skips_raise: unreadable running image, stored minimum only");
    fresh(5, 5, MEDIUM_COUNTER_OK, 3);
    medium_running_read_fails(true);
    size = build_counter(image, 6, 4);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(0, medium_counter_store_calls());

    CASE("A running image without a counter entry gives no comparison value of its own");
    medium_init();
    {
        medium_image_spec_t spec = medium_image_default(1, 5, 0);
        spec.counter_entry = MEDIUM_COUNTER_ENTRY_NONE;
        size = medium_image_build(&spec, running, sizeof(running));
        medium_slot_load(0, running, size, true);
    }
    medium_counter_set(MEDIUM_COUNTER_OK, 3);
    start_ok();
    size = build_counter(image, 6, 3);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(0, medium_counter_store_calls());
}

static void unreadable_store(void)
{
    CASE("unreadable_store_reported: one report per boot, however many refusals");
    fresh(5, 5, MEDIUM_COUNTER_IO, 0);
    CHECK_INT(0, medium_counter_unreadable_calls()); /* crux_update_start() reads no counter */
    size_t size = build_counter(image, 6, 9);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(1, medium_counter_unreadable_calls());
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(1, medium_counter_unreadable_calls());
    CHECK_INT(0, medium_counter_corrupt_calls()); /* what the store holds is not known */
    CHECK(!status_now().stored_minimum_reset);

    CASE("unreadable_store_reported: again in the next boot");
    reboot_and_start();
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(2, medium_counter_unreadable_calls());

    CASE("unreadable_store_reported: one unreadable copy, beside a valid or a damaged one");
    for (uint32_t copy = 0; copy < MEDIUM_COUNTER_COPIES; copy++) {
        fresh(5, 5, MEDIUM_COUNTER_OK, 5);
        medium_counter_copy_set(copy, MEDIUM_COUNTER_IO, 0);
        expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
        CHECK_INT(1, medium_counter_unreadable_calls());
        fresh(5, 5, MEDIUM_COUNTER_CORRUPT, 0);
        medium_counter_copy_set(copy, MEDIUM_COUNTER_IO, 0);
        expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
        CHECK_INT(1, medium_counter_unreadable_calls());
        CHECK_INT(0, medium_counter_corrupt_calls());
    }

    CASE("unreadable_store_reported: after a confirm, whose result stays OK");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 7, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    medium_counter_fault_load(1, MEDIUM_COUNTER_IO, 0);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    CHECK_INT(5, stored_value());
    CHECK_INT(1, medium_counter_unreadable_calls());
    medium_counter_fault_load(1, MEDIUM_COUNTER_IO, 0);
    size = build_counter(image, 8, 8);
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER_IO, begin(image, size));
    CHECK_INT(1, medium_counter_unreadable_calls()); /* once per boot, whichever call */

    CASE("unreadable_store_not_reported: a valid, an empty or a damaged store");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 6, 6);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(0, medium_counter_unreadable_calls());
    fresh_with(5, 5, false, MEDIUM_COUNTER_EMPTY, 0);
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER_IO, begin(image, size)); /* the same result, another cause */
    CHECK_INT(0, medium_counter_unreadable_calls());
    fresh_with(5, 5, false, MEDIUM_COUNTER_CORRUPT, 0);
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER_IO, begin(image, size));
    CHECK_INT(0, medium_counter_unreadable_calls());
}

static void raise_points(void)
{
    size_t size;

    CASE("confirm_raises_best_effort: after confirm of 7 the store holds 7");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    stage_and_confirm(7, 7);
    CHECK_INT(7, stored_value());
    CHECK_INT(CRUX_UPDATE_STATE_OUTCOME, state_now());
    CHECK_INT(CRUX_UPDATE_OK, status_now().last_result);
    CHECK(!status_now().stored_minimum_behind);

    CASE("confirm_raise_failure_keeps_confirm_result: OK, stored_minimum_behind set");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 7, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    medium_counter_fail_next_store(true);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    CHECK_INT(CRUX_UPDATE_STATE_OUTCOME, state_now());
    CHECK_INT(CRUX_UPDATE_OK, status_now().last_result);
    CHECK_INT(5, stored_value());
    CHECK(status_now().stored_minimum_behind);
    CHECK(!status_now().stored_minimum_reset);

    CASE("raise_retried_at_staging: after all checks, before the first record store");
    size = build_counter(image, 8, 8);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(7, stored_value());
    CHECK(!status_now().stored_minimum_behind);
    {
        size_t store = medium_op_find(MEDIUM_OP_COUNTER_STORE, UINT32_MAX);
        size_t record = medium_op_find(MEDIUM_OP_RECORD_STORE, UINT32_MAX);
        CHECK(store != 0 && store < record);
        /* The log counts from the last reboot: before the raise, only the confirm write. */
        CHECK_INT(MEDIUM_OP_CONTRACT_WRITE, medium_op(store - 2u).kind);
        CHECK_INT(2, store);
    }

    CASE("raise_write_failure_at_staging_fails_before_slot: FAILED, COUNTER_IO");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    medium_counter_fail_next_store(true);
    size = build_counter(image, 6, 5);
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER_IO, begin(image, size));
    CHECK_INT(CRUX_UPDATE_STATE_FAILED, state_now());
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER_IO, status_now().last_result);
    CHECK_INT(0, medium_op_count());
    CHECK_INT(0, medium_slot_write_count(1));
    CHECK(!medium_record_get(NULL));
    CHECK(status_now().stored_minimum_behind);

    CASE("A raise at staging after a FAILED attempt is retried by the next one");
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(5, stored_value());
    CHECK(!status_now().stored_minimum_behind);

    CASE("reverted_image_never_raises");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 7, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    reboot_and_start(); /* no confirm: the bootloader reverts */
    CHECK_INT(CRUX_IMAGE_OUTCOME_REVERTED, status_now().outcome);
    CHECK_INT(5, stored_value());
    CHECK_INT(0, medium_counter_store_calls());
    size = build_counter(image, 6, 6);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));

    CASE("no_counter_change_while_testing: begin in TESTING is refused with no write");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 7, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    {
        size_t loads = medium_counter_load_calls();
        size = build_counter(image, 8, 8);
        CHECK_INT(CRUX_UPDATE_ERR_NOT_CONFIRMED, begin(image, size));
        CHECK_INT(0, medium_op_count());
        CHECK_INT(loads, medium_counter_load_calls());
        CHECK_INT(5, stored_value());
    }

    CASE("store_never_lowers: a running counter below a valid stored minimum writes nothing");
    fresh(5, 5, MEDIUM_COUNTER_OK, 9);
    size = build_counter(image, 6, 9);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    size = build_counter(image, 7, 9);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(0, medium_counter_store_calls());
    CHECK_INT(9, stored_value());

    CASE("crux_update_start() reads and writes no counter");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    CHECK_INT(0, medium_counter_load_calls());
    CHECK_INT(0, medium_counter_store_calls());
    CHECK_INT(0, medium_running_read_calls());
    CHECK(!status_now().stored_minimum_behind); /* unknown until a load: reported as false */
    CHECK(!status_now().stored_minimum_reset);

    CASE("stored_minimum_behind is false when the store equals the running counter");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 6, 4);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);
    CHECK(!status_now().stored_minimum_behind);

    CASE("stored_minimum_behind is true for an empty store beside a running counter of 0");
    fresh(5, 0, MEDIUM_COUNTER_EMPTY, 0);
    size = build_counter(image, 5, 0);
    expect_refusal(size, CRUX_UPDATE_ERR_NOT_NEWER);
    CHECK(status_now().stored_minimum_behind);

    CASE("An empty store and an unverified running image: the raise after confirm writes nothing");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 7, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    medium_counter_set(MEDIUM_COUNTER_EMPTY, 0);
    medium_running_read_fails(true);
    {
        size_t stores = medium_counter_store_calls();
        CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
        CHECK_INT(stores, medium_counter_store_calls());
        uint32_t value = 0;
        CHECK_INT(MEDIUM_COUNTER_EMPTY, medium_counter_get(&value));
    }
    medium_running_read_fails(false);

    CASE("A damaged store at confirm is reported once, as recovered, before the raise repairs it");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 7, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    medium_counter_set(MEDIUM_COUNTER_CORRUPT, 0);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    CHECK_INT(1, medium_counter_corrupt_calls());
    CHECK(medium_counter_corrupt_recovered());
    CHECK_INT(7, medium_counter_corrupt_value());
    CHECK_INT(7, stored_value());
    CHECK(status_now().stored_minimum_reset);
}

static void exceptions(void)
{
    static uint8_t v5[MEDIUM_IMAGE_MAX];
    size_t v5_size;
    size_t size;

    CASE("set_back_after_confirm_refuses_previous_release");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    v5_size = build_counter(v5, 5, 5);
    stage_and_confirm(6, 6);
    stage_and_confirm(7, 7);
    CHECK_INT(7, stored_value());
    set_back_to(v5, v5_size);
    size = build_counter(image, 6, 6);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);

    CASE("wiped_store_after_set_back_admits_releases");
    medium_counter_set(MEDIUM_COUNTER_EMPTY, 0);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));

    CASE("factory_confirmed_image_leaves_store_empty");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    CHECK_INT(MEDIUM_COUNTER_EMPTY, medium_counter_get(NULL));
    {
        static uint8_t v3[MEDIUM_IMAGE_MAX];
        size_t v3_size = build_counter(v3, 3, 3);
        set_back_to(v3, v3_size);
    }
    CHECK_INT(MEDIUM_COUNTER_EMPTY, medium_counter_get(NULL));
    size = build_counter(image, 4, 4);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
}

static size_t counter_store_op_at_confirm(void)
{
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size_t size = build_counter(image, 7, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    size_t op = medium_op_find(MEDIUM_OP_COUNTER_STORE, UINT32_MAX);
    CHECK(op != 0);
    return op;
}

static void power_cuts(void)
{
    static uint8_t v5[MEDIUM_IMAGE_MAX];
    const size_t v5_size = build_counter(v5, 5, 5);
    const size_t op = counter_store_op_at_confirm();
    size_t size;

    CASE("cut_between_confirm_and_raise: the store is behind after the reset");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 7, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    medium_cut_at(op, MEDIUM_CUT_LOST);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    reboot_and_start();
    CHECK(status_now().outcome == CRUX_IMAGE_OUTCOME_CONFIRMED);
    CHECK_INT(5, stored_value());

    CASE("cut_between_confirm_and_raise: the next attempt raises it");
    size = build_counter(image, 8, 8);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(7, stored_value());

    CASE("cut_between_confirm_and_raise: a set-back inside the window admits v6");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 7, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    medium_cut_at(op, MEDIUM_CUT_LOST);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    reboot_and_start();
    set_back_to(v5, v5_size);
    size = build_counter(image, 6, 6);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));

    /*
     * A cut at the store of the first or the second copy: the copy that was cut holds the
     * new value, the old one or fails its check, the other copy is untouched, and the next staging
     * brings both copies to the running counter.
     */
    static const medium_cut_t modes[] = {MEDIUM_CUT_LANDS, MEDIUM_CUT_TORN, MEDIUM_CUT_LOST};
    for (uint32_t copy = 0; copy < MEDIUM_COUNTER_COPIES; copy++) {
        for (size_t m = 0; m < sizeof(modes) / sizeof(modes[0]); m++) {
            CASE("cut_during_raise: the cut copy is old, new or damaged; the next raise completes");
            fresh(5, 5, MEDIUM_COUNTER_OK, 5);
            size = build_counter(image, 7, 7);
            CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
            reboot_and_start();
            medium_cut_at(op + copy, modes[m]);
            CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
            reboot_and_start();
            uint32_t value = 0;
            medium_counter_state_t cut = medium_counter_copy_get(copy, &value);
            if (modes[m] == MEDIUM_CUT_TORN) {
                CHECK_INT(MEDIUM_COUNTER_CORRUPT, cut);
            } else {
                CHECK_INT(MEDIUM_COUNTER_OK, cut);
                CHECK_INT(modes[m] == MEDIUM_CUT_LANDS ? 7 : 5, value);
            }
            CHECK_INT(MEDIUM_COUNTER_OK, medium_counter_copy_get(1u - copy, &value));
            CHECK_INT(copy == 0 ? 5 : 7, value);
            size = build_counter(image, 8, 8);
            CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
            CHECK_INT(7, stored_value());
        }
    }
}

static void expect_copies(uint32_t first, uint32_t second)
{
    uint32_t value = 0;
    CHECK_INT(MEDIUM_COUNTER_OK, medium_counter_copy_get(0, &value));
    CHECK_INT(first, value);
    CHECK_INT(MEDIUM_COUNTER_OK, medium_counter_copy_get(1, &value));
    CHECK_INT(second, value);
}

static void copies(void)
{
    size_t size;

    CASE("copy_corrupt_uses_other_copy: the valid copy is the minimum; no report, no write");
    fresh(5, 5, MEDIUM_COUNTER_OK, 7);
    medium_counter_copy_set(0, MEDIUM_COUNTER_CORRUPT, 0);
    size = build_counter(image, 6, 6);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);
    CHECK_INT(0, medium_counter_corrupt_calls());

    CASE("copy_corrupt_repaired_at_staging: one write, to the damaged copy, before TR8");
    size = build_counter(image, 6, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    expect_copies(7, 7);
    CHECK_INT(1, medium_counter_store_calls());
    {
        size_t store = medium_op_find(MEDIUM_OP_COUNTER_STORE, 0);
        size_t record = medium_op_find(MEDIUM_OP_RECORD_STORE, UINT32_MAX);
        CHECK(store != 0 && store < record);
    }
    CHECK_INT(0, medium_counter_corrupt_calls());

    CASE("The second copy is repaired from the first");
    fresh(5, 5, MEDIUM_COUNTER_OK, 7);
    medium_counter_copy_set(1, MEDIUM_COUNTER_CORRUPT, 0);
    size = build_counter(image, 6, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    expect_copies(7, 7);
    CHECK(medium_op_find(MEDIUM_OP_COUNTER_STORE, 1) != 0);
    CHECK_INT(0, medium_op_find(MEDIUM_OP_COUNTER_STORE, 0));

    CASE("copies_differ_higher_wins: a raise cut between the copies keeps the new value");
    fresh(5, 5, MEDIUM_COUNTER_OK, 7);
    medium_counter_copy_set(1, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 6, 6);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);
    size = build_counter(image, 6, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    expect_copies(7, 7);
    CHECK_INT(1, medium_counter_store_calls());

    CASE("An empty copy beside a valid one is repaired, with no report");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    medium_counter_copy_set(1, MEDIUM_COUNTER_EMPTY, 0);
    size = build_counter(image, 6, 5);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    expect_copies(5, 5);
    CHECK_INT(0, medium_counter_corrupt_calls());

    CASE("A damaged copy is repaired from the other when the running image does not verify");
    fresh_with(5, 5, false, MEDIUM_COUNTER_OK, 7);
    medium_counter_copy_set(0, MEDIUM_COUNTER_CORRUPT, 0);
    size = build_counter(image, 6, 6);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);
    size = build_counter(image, 6, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    expect_copies(7, 7);

    CASE("Both copies damaged apply the damaged-store rules: fall back and report");
    fresh(5, 5, MEDIUM_COUNTER_OK, 0);
    medium_counter_copy_set(0, MEDIUM_COUNTER_CORRUPT, 0);
    medium_counter_copy_set(1, MEDIUM_COUNTER_CORRUPT, 0);
    size = build_counter(image, 6, 4);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);
    CHECK_INT(1, medium_counter_corrupt_calls());
    CHECK(medium_counter_corrupt_recovered());
    size = build_counter(image, 6, 5);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    expect_copies(5, 5);

    CASE("A damaged copy beside an empty one applies the damaged-store rules");
    fresh_with(5, 5, false, MEDIUM_COUNTER_EMPTY, 0);
    medium_counter_copy_set(0, MEDIUM_COUNTER_CORRUPT, 0);
    size = build_counter(image, 6, 9);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(1, medium_counter_corrupt_calls());
    CHECK(!medium_counter_corrupt_recovered());

    CASE("An unreadable copy refuses even when the other copy is valid");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    medium_counter_copy_set(1, MEDIUM_COUNTER_IO, 0);
    size = build_counter(image, 6, 9);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);

    CASE("The raise at confirm writes both copies and repairs a damaged one");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 7, 7);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    medium_counter_copy_set(1, MEDIUM_COUNTER_CORRUPT, 0);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    expect_copies(7, 7);
    CHECK_INT(0, medium_counter_corrupt_calls());

    CASE("Provisioning repairs a damaged copy from the other");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    medium_counter_copy_set(0, MEDIUM_COUNTER_CORRUPT, 0);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_counter_provision());
    expect_copies(5, 5);
    CHECK_INT(1, medium_counter_store_calls());
}

static void durability(void)
{
    size_t size;
    size_t stores;

    CASE("store_survives_acknowledge: acknowledge and the next start write no counter");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    stage_and_confirm(7, 7);
    stores = medium_counter_store_calls();
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_acknowledge());
    reboot_and_start();
    CHECK_INT(stores, medium_counter_store_calls());
    expect_copies(7, 7);

    CASE("A lost record and a failed attempt with its acknowledge leave the store");
    medium_record_set_unreadable(true);
    reboot_and_start();
    CHECK(status_now().record_lost);
    medium_record_set_unreadable(false);
    medium_fail_next_slot_erase(true);
    size = build_counter(image, 8, 8);
    CHECK(begin(image, size) != CRUX_UPDATE_OK);
    CHECK_INT(CRUX_UPDATE_STATE_FAILED, state_now());
    CHECK_INT(CRUX_UPDATE_OK, crux_update_acknowledge());
    CHECK_INT(stores, medium_counter_store_calls());
    expect_copies(7, 7);
}

static crux_update_result_t provision_from_hook;

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the progress port fixes this signature
static void provision_hook(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)phase;
    (void)done;
    (void)total;
    provision_from_hook = crux_update_counter_provision();
}

static void provisioning(void)
{
    size_t size;

    CASE("Provisioning writes the running image's verified counter to an empty store");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_counter_provision());
    CHECK_INT(5, stored_value());
    CHECK_INT(2, medium_counter_store_calls()); /* one per copy */
    CHECK_INT(CRUX_UPDATE_STATE_IDLE, state_now());
    CHECK(!status_now().stored_minimum_behind);

    CASE("After provisioning, a set-back meets the stored minimum");
    {
        static uint8_t v3[MEDIUM_IMAGE_MAX];
        size_t v3_size = build_counter(v3, 3, 3);
        set_back_to(v3, v3_size);
    }
    size = build_counter(image, 4, 4);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);

    CASE("Provisioning never lowers, and writes nothing when the store is at or above");
    fresh(5, 5, MEDIUM_COUNTER_OK, 9);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_counter_provision());
    CHECK_INT(0, medium_counter_store_calls());
    CHECK_INT(9, stored_value());

    CASE("Provisioning raises the lower copy to the higher one, both above the running counter");
    fresh(5, 5, MEDIUM_COUNTER_OK, 9);
    medium_counter_copy_set(1, MEDIUM_COUNTER_OK, 7);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_counter_provision());
    expect_copies(9, 9);
    CHECK_INT(1, medium_counter_store_calls());

    CASE("Provisioning raises a store below the running counter");
    fresh(5, 5, MEDIUM_COUNTER_OK, 3);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_counter_provision());
    CHECK_INT(5, stored_value());

    CASE("provision_corrupt_writes_nothing: COUNTER_IO; the next begin recovers");
    fresh(5, 5, MEDIUM_COUNTER_CORRUPT, 0);
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER_IO, crux_update_counter_provision());
    CHECK_INT(0, medium_counter_store_calls());
    CHECK_INT(MEDIUM_COUNTER_CORRUPT, medium_counter_get(NULL));
    size = build_counter(image, 6, 4);
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);
    CHECK_INT(1, medium_counter_corrupt_calls());
    CHECK(medium_counter_corrupt_recovered());

    CASE("provision_refuses_unverified_running: no counter entry");
    medium_init();
    {
        medium_image_spec_t spec = medium_image_default(1, 5, 0);
        spec.counter_entry = MEDIUM_COUNTER_ENTRY_NONE;
        size = medium_image_build(&spec, running, sizeof(running));
        medium_slot_load(0, running, size, true);
    }
    medium_counter_set(MEDIUM_COUNTER_EMPTY, 0);
    start_ok();
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER, crux_update_counter_provision());
    CHECK_INT(0, medium_counter_store_calls());

    CASE("provision_busy_during_begin: BUSY while begin holds the lock, no write");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    provision_from_hook = CRUX_UPDATE_OK;
    medium_set_progress_hook(provision_hook);
    size = build_counter(image, 6, 5);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    medium_set_progress_hook(NULL);
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, provision_from_hook);
    CHECK_INT(0, medium_counter_store_calls());

    CASE("Provisioning with an unreadable store is COUNTER_IO");
    fresh(5, 5, MEDIUM_COUNTER_IO, 0);
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER_IO, crux_update_counter_provision());
    CHECK_INT(0, medium_counter_store_calls());

    CASE("Provisioning whose write fails is COUNTER_IO");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    medium_counter_fail_next_store(true);
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER_IO, crux_update_counter_provision());
    CHECK_INT(MEDIUM_COUNTER_EMPTY, medium_counter_get(NULL));
    CHECK(status_now().stored_minimum_behind);

    CASE("provision_refuses_unverified_running: bad signature");
    fresh_with(5, 5, false, MEDIUM_COUNTER_EMPTY, 0);
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER, crux_update_counter_provision());
    CHECK_INT(0, medium_counter_store_calls());

    CASE("Provisioning before start is NOT_READY");
    medium_init();
    CHECK_INT(CRUX_UPDATE_ERR_NOT_READY, crux_update_counter_provision());
    CHECK_INT(0, medium_counter_store_calls());

    CASE("provision_refused_while_testing: NOT_CONFIRMED, the trial counter is not stored");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 6, 6);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    CHECK_INT(CRUX_UPDATE_ERR_NOT_CONFIRMED, crux_update_counter_provision());
    CHECK_INT(0, medium_counter_store_calls());
    CHECK_INT(5, stored_value());
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());

    CASE("provision_after_confirm_in_the_same_boot: the confirmed image is provisioned");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 6, 6);
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    medium_counter_fail_next_store(true); /* confirm's raise fails, so provisioning has work */
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    CHECK_INT(5, stored_value());
    CHECK_INT(CRUX_UPDATE_OK, crux_update_counter_provision());
    CHECK_INT(6, stored_value());
    CHECK(!status_now().stored_minimum_behind);
}

/* ---- progress during the check of an image that is not the candidate ---- */

/* The most slot or running-image calls that a pass may make between two progress calls. */
#define QUIET_LIMIT 4u

static bool read_memory(void *context, size_t offset, void *buffer, size_t length)
{
    memcpy(buffer, (const uint8_t *)context + offset, length);
    return true;
}

static void progress_during_the_image_check(void)
{
    size_t size;

    CASE("PROGRESS: the running image's check reports as it reads, in begin");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, 6, 4);
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER, begin(image, size));
    CHECK(medium_running_read_calls() > QUIET_LIMIT);
    CHECK(medium_quiet_most() <= QUIET_LIMIT);

    CASE("PROGRESS: in confirm");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    stage_and_confirm(6, 6);
    CHECK_INT(6, stored_value());
    CHECK(medium_quiet_most() <= QUIET_LIMIT);

    CASE("PROGRESS: in provisioning, which leaves the status bytes");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_counter_provision());
    CHECK(medium_quiet_most() <= QUIET_LIMIT);
    CHECK_INT(0, status_now().progress_total);

    CASE("PROGRESS: in the check of a release image for the recovery");
    fresh(5, 5, MEDIUM_COUNTER_CORRUPT, 0);
    size = build_counter(image, 6, 9);
    const size_t before = medium_progress_count();
    const crux_update_counter_recovery_request_t request = {
        .minimum_known = true, .authenticated = true, .minimum = 9};
    const crux_update_source_t release = {size, read_memory, image};
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_OK,
              crux_update_counter_recovery_check(&request, &release));
    /* One report per 256 bytes of the running image and of the release image. */
    CHECK(medium_progress_count() - before >= 2u * (size / 256u));
}

int main(void)
{
    comparison();
    entries();
    source_changes();
    store_results();
    unreadable_store();
    raise_points();
    exceptions();
    power_cuts();
    copies();
    durability();
    provisioning();
    progress_during_the_image_check();
    return harness_finish("update_agent_counter");
}
