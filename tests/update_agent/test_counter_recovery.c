/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The counter recovery procedure for an unusable security counter store, as a service step on the
 * Host: (1) the service brings a minimum M from evidence outside the unit; (2) the device checks
 * the release image against M before any write, and the service programs it into the running slot
 * with a confirmed trailer; (3) the service erases both copies of the store; (4) after a reset the
 * device compares the release image with M, provisions the store from it and reads the store back.
 * Without M the route writes nothing, resets nothing and reports "service recovery or quarantine";
 * an authenticated service session does not supply M.
 *
 * The service tool's own steps (programming, erasing, resetting) are modelled here, in
 * service_route(); the device's steps are the service functions
 * crux_update_counter_recovery_check() and crux_update_counter_recovery_finish(). The suite runs
 * over the core with the counter check and over the core with the provisioned-product option.
 */
#include "common.h"

#include <crux/update_agent_service.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint8_t release[MEDIUM_IMAGE_MAX];
static uint8_t old_image[MEDIUM_IMAGE_MAX];
static uint8_t probe[MEDIUM_IMAGE_MAX];
static size_t release_size;
static size_t old_size;

#define OLD_COUNTER 5u
#define MINIMUM 7u    /* M, from evidence outside the unit */
#define FINISH_OPS 2u /* the medium operations of an uncut finish: one store per copy */

/* An image of version 1.minor.0 whose protected security counter entry holds counter. */
typedef struct {
    uint8_t minor;
    uint32_t counter;
} counter_image_t;

static size_t build_counter(uint8_t *out, counter_image_t id)
{
    medium_image_spec_t spec = medium_image_default(1, id.minor, 0);
    spec.security_counter = id.counter;
    return medium_image_build(&spec, out, (size_t)MEDIUM_IMAGE_MAX);
}

/* The unit as service finds it: an old image runs, confirmed, and the store is unusable. */
static void unit_with_unusable_store(medium_counter_state_t store)
{
    medium_init();
    old_size = build_counter(old_image, (counter_image_t){.minor = 2, .counter = OLD_COUNTER});
    medium_slot_load(0, old_image, old_size, true);
    medium_counter_set(store, 0);
    start_ok();
}

static crux_update_counter_recovery_request_t request(bool authenticated, bool minimum_known,
                                                      uint32_t minimum)
{
    crux_update_counter_recovery_request_t r = {
        .authenticated = authenticated,
        .minimum_known = minimum_known,
        .minimum = minimum,
    };
    return r;
}

static crux_update_counter_recovery_result_t check(const crux_update_counter_recovery_request_t *r,
                                                   const uint8_t *image, size_t size)
{
    medium_source_t state;
    crux_update_source_t source = medium_source(&state, image, size);
    return crux_update_counter_recovery_check(r, &source);
}

/* The steps of the route at which the sweep cuts the power. */
typedef enum {
    STEP_PROGRAM, /* service: the release image into the running slot, confirmed trailer */
    STEP_ERASE_0, /* service: erase copy 0 of the store */
    STEP_ERASE_1, /* service: erase copy 1 */
    STEP_FINISH,  /* device: compare with M, provisioning, read back (agent operations) */
    STEP_NONE
} step_t;

/* How a cut hits a service step: as the medium's cut modes do for the agent's operations. */
typedef struct {
    step_t step;
    medium_cut_t mode;
    size_t agent_op; /* with STEP_FINISH: the n-th operation of the device's finish */
} cut_t;

static const cut_t no_cut = {STEP_NONE, MEDIUM_CUT_LANDS, 0};

typedef struct {
    crux_update_counter_recovery_result_t check;
    crux_update_counter_recovery_result_t finish;
    uint32_t stored;
    unsigned resets;
    bool cut; /* the route stopped at the cut */
} route_t;

static void program_running(medium_cut_t mode)
{
    crux_image_slot_t run = running_slot_now();
    if (mode == MEDIUM_CUT_LOST) {
        return;
    }
    if (mode == MEDIUM_CUT_TORN) {
        for (uint32_t s = 0; s < MEDIUM_SECTOR_COUNT; s++) {
            medium_slot_erase_sector(run, s); /* erased, then the power went: no image */
        }
        return;
    }
    medium_slot_load(run, release, release_size, true);
}

static void erase_copy(uint32_t copy, medium_cut_t mode)
{
    if (mode == MEDIUM_CUT_LOST) {
        return;
    }
    medium_counter_copy_set(
        copy, mode == MEDIUM_CUT_TORN ? MEDIUM_COUNTER_CORRUPT : MEDIUM_COUNTER_EMPTY, 0);
}

/*
 * The service route. Stops at the first refusal, or at the cut: a service step that the cut hits
 * lands, is torn or is lost and the route stops; a cut at the device's finish is a medium cut.
 */
static route_t service_route(const crux_update_counter_recovery_request_t *r, cut_t cut)
{
    route_t out = {.check = CRUX_UPDATE_COUNTER_RECOVERY_FAILED,
                   .finish = CRUX_UPDATE_COUNTER_RECOVERY_FAILED};
    out.check = check(r, release, release_size);
    if (out.check != CRUX_UPDATE_COUNTER_RECOVERY_OK) {
        return out; /* nothing written, nothing reset */
    }
    static const step_t service_steps[] = {STEP_PROGRAM, STEP_ERASE_0, STEP_ERASE_1};
    for (size_t i = 0; i < sizeof(service_steps) / sizeof(service_steps[0]); i++) {
        step_t step = service_steps[i];
        medium_cut_t mode = cut.step == step ? cut.mode : MEDIUM_CUT_LANDS;
        if (step == STEP_PROGRAM) {
            program_running(mode);
        } else {
            erase_copy(step == STEP_ERASE_0 ? 0u : 1u, mode);
        }
        if (cut.step == step) {
            out.cut = true;
            return out;
        }
    }
    medium_reboot();
    out.resets++;
    if (crux_update_start(&medium_config) != CRUX_UPDATE_OK) {
        out.finish = CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY;
        return out;
    }
    if (cut.step == STEP_FINISH) {
        medium_cut_at(cut.agent_op, cut.mode);
    }
    out.finish = crux_update_counter_recovery_finish(r, &out.stored);
    if (cut.step == STEP_FINISH && medium_power_lost()) {
        out.cut = true;
    }
    return out;
}

static uint32_t stored_value(void)
{
    uint32_t value = 0;
    CHECK_INT(MEDIUM_COUNTER_OK, medium_counter_get(&value));
    return value;
}

/* The higher valid copy of the store, as the agent combines them; false when no copy is valid. */
static bool best_copy(uint32_t *value)
{
    bool any = false;
    for (uint32_t c = 0; c < MEDIUM_COUNTER_COPIES; c++) {
        uint32_t v = 0;
        if (medium_counter_copy_get(c, &v) == MEDIUM_COUNTER_OK && (!any || v > *value)) {
            *value = v;
            any = true;
        }
    }
    return any;
}

/* Whether the unit accepts a signed candidate whose counter is @p counter. A probe only. */
static bool accepts(uint32_t counter)
{
    size_t size = build_counter(probe, (counter_image_t){.minor = 9, .counter = counter});
    medium_source_t state;
    crux_update_source_t source = medium_source(&state, probe, size);
    return crux_update_begin(&source) == CRUX_UPDATE_OK;
}

static void with_minimum(void)
{
    const crux_update_counter_recovery_request_t r = request(true, true, MINIMUM);

    CASE("recovery_a: with M, the stored minimum becomes the release image's counter, at or above "
         "M");
    unit_with_unusable_store(MEDIUM_COUNTER_CORRUPT);
    release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = 8});
    route_t route = service_route(&r, no_cut);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_OK, route.check);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_OK, route.finish);
    CHECK_INT(8, route.stored);
    CHECK_INT(8, stored_value());
    CHECK(route.stored >= MINIMUM);
    CHECK_INT(1, route.resets);
    CHECK(!accepts(MINIMUM));
    CHECK(accepts(8));

    CASE("recovery_a: a release image whose counter equals M is accepted, and M is stored");
    unit_with_unusable_store(MEDIUM_COUNTER_CORRUPT);
    release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = MINIMUM});
    route = service_route(&r, no_cut);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_OK, route.finish);
    CHECK_INT(MINIMUM, stored_value());
    CHECK(!accepts(MINIMUM - 1u));

    CASE("recovery_a: an empty store recovers the same way");
    unit_with_unusable_store(MEDIUM_COUNTER_EMPTY);
    release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = 8});
    route = service_route(&r, no_cut);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_OK, route.finish);
    CHECK_INT(8, stored_value());

    CASE("recovery_b: a release image whose counter is below M is refused before any write");
    unit_with_unusable_store(MEDIUM_COUNTER_CORRUPT);
    release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = MINIMUM - 1u});
    size_t stores = medium_counter_store_calls();
    route = service_route(&r, no_cut);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_BELOW_MINIMUM, route.check);
    CHECK_INT(0, medium_op_count());
    CHECK_INT(stores, medium_counter_store_calls());
    CHECK_INT(0, route.resets);
    uint32_t value = 0;
    CHECK_INT(MEDIUM_COUNTER_CORRUPT, medium_counter_get(&value));
    CHECK_INT(CRUX_UPDATE_STATE_IDLE, state_now());

    CASE("recovery_b: the finish refuses a running image below M with no write");
    unit_with_unusable_store(MEDIUM_COUNTER_EMPTY);
    stores = medium_counter_store_calls();
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_BELOW_MINIMUM,
              crux_update_counter_recovery_finish(&r, &value));
    CHECK_INT(0, medium_op_count());
    CHECK_INT(stores, medium_counter_store_calls());
    CHECK_INT(MEDIUM_COUNTER_EMPTY, medium_counter_get(&value));
}

/* Nothing written, nothing reset: the slots, the record and the store as before the route. */
static void expect_untouched(const route_t *route, size_t stores)
{
    CHECK_INT(0, medium_op_count());
    CHECK_INT(stores, medium_counter_store_calls());
    CHECK_INT(0, route->resets);
    uint32_t value = 0;
    CHECK_INT(MEDIUM_COUNTER_CORRUPT, medium_counter_get(&value));
    CHECK_INT(CRUX_IMAGE_SLOT_RUNNING_CONFIRMED, medium_slot_state(running_slot_now()));
    CHECK(medium_slot_blank((crux_image_slot_t)(1u - running_slot_now())));
    CHECK(!medium_record_get(NULL));
}

static void without_minimum(void)
{
    route_t route;
    size_t stores;
    uint32_t value = 0;

    CASE("recovery_c: without a minimum from outside the unit the route writes and resets nothing");
    unit_with_unusable_store(MEDIUM_COUNTER_CORRUPT);
    release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = 8});
    stores = medium_counter_store_calls();
    crux_update_counter_recovery_request_t r = request(false, false, 0);
    route = service_route(&r, no_cut);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_SERVICE_OR_QUARANTINE, route.check);
    expect_untouched(&route, stores);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_SERVICE_OR_QUARANTINE,
              crux_update_counter_recovery_finish(&r, &value));
    CHECK_INT(0, medium_op_count());

    CASE("recovery_d: an authenticated service session without M still writes nothing");
    unit_with_unusable_store(MEDIUM_COUNTER_CORRUPT);
    stores = medium_counter_store_calls();
    r = request(true, false, 0);
    route = service_route(&r, no_cut);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_SERVICE_OR_QUARANTINE, route.check);
    expect_untouched(&route, stores);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_SERVICE_OR_QUARANTINE,
              crux_update_counter_recovery_finish(&r, &value));
    CHECK_INT(0, medium_op_count());
    CHECK_INT(stores, medium_counter_store_calls());

    CASE("recovery_d: an M without an authenticated session is refused, nothing written");
    unit_with_unusable_store(MEDIUM_COUNTER_CORRUPT);
    stores = medium_counter_store_calls();
    r = request(false, true, MINIMUM);
    route = service_route(&r, no_cut);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_NOT_AUTHENTICATED, route.check);
    expect_untouched(&route, stores);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_NOT_AUTHENTICATED,
              crux_update_counter_recovery_finish(&r, &value));
    CHECK_INT(0, medium_op_count());
}

static void refusals(void)
{
    const crux_update_counter_recovery_request_t r = request(true, true, MINIMUM);
    uint32_t value = 0;

    CASE("recovery: a usable store is not reset (NOT_NEEDED), nothing written");
    unit_with_unusable_store(MEDIUM_COUNTER_OK);
    medium_counter_set(MEDIUM_COUNTER_OK, 9);
    release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = 8});
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_NOT_NEEDED, check(&r, release, release_size));
    CHECK_INT(0, medium_op_count());
    CHECK_INT(9, stored_value());

    /* Present behaviour: an unreadable copy hides the valid one, so only the minimum protects it.
     */
    for (uint32_t valid = 0; valid < MEDIUM_COUNTER_COPIES; valid++) {
        CASE(valid == 0 ? "recovery: copy 0 valid, copy 1 unreadable: only the minimum decides"
                        : "recovery: copy 0 unreadable, copy 1 valid: only the minimum decides");
        unit_with_unusable_store(MEDIUM_COUNTER_IO);
        medium_counter_copy_set(valid, MEDIUM_COUNTER_OK, 12);
        release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = 8});
        CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_OK, check(&r, release, release_size));
        const crux_update_counter_recovery_request_t covering = request(true, true, 12);
        CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_BELOW_MINIMUM,
                  check(&covering, release, release_size));
        CHECK_INT(0, medium_op_count());
        CHECK_INT(0, medium_counter_store_calls());
        CHECK_INT(MEDIUM_COUNTER_OK, medium_counter_copy_get(valid, &value));
        CHECK_INT(12, value);
    }

    CASE("recovery: a release image that does not verify is refused before any write");
    unit_with_unusable_store(MEDIUM_COUNTER_CORRUPT);
    release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = 8});
    medium_image_sign_with_untrusted_key(release, release_size);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_IMAGE, check(&r, release, release_size));
    CHECK_INT(0, medium_op_count());

    CASE("recovery: a release image without a counter entry is refused before any write");
    unit_with_unusable_store(MEDIUM_COUNTER_CORRUPT);
    medium_image_spec_t spec = medium_image_default(1, 3, 0);
    spec.counter_entry = MEDIUM_COUNTER_ENTRY_NONE;
    release_size = medium_image_build(&spec, release, sizeof(release));
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_IMAGE, check(&r, release, release_size));

    CASE(
        "recovery: a source longer than the image is refused: the service writes what was checked");
    unit_with_unusable_store(MEDIUM_COUNTER_CORRUPT);
    release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = 8});
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_IMAGE, check(&r, release, release_size + 16u));

    CASE("recovery: a source that cannot be read is IMAGE, nothing written");
    unit_with_unusable_store(MEDIUM_COUNTER_CORRUPT);
    medium_source_t state;
    crux_update_source_t source = medium_source(&state, release, release_size);
    state.fail_reads = true;
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_IMAGE, crux_update_counter_recovery_check(&r, &source));
    CHECK(state.reads > 0);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_IMAGE, crux_update_counter_recovery_check(&r, NULL));
    source = medium_source(&state, release, release_size);
    source.read = NULL;
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_IMAGE, crux_update_counter_recovery_check(&r, &source));
#if SIZE_MAX > UINT32_MAX
    source = medium_source(&state, release, release_size);
    source.size = (size_t)UINT32_MAX + 1u;
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_IMAGE, crux_update_counter_recovery_check(&r, &source));
    CHECK_INT(0, state.reads);
#endif
    CHECK_INT(0, medium_op_count());
    CHECK_INT(0, medium_counter_store_calls());

    CASE("recovery: the finish is IMAGE when the running image cannot be read, nothing written");
    unit_with_unusable_store(MEDIUM_COUNTER_EMPTY);
    medium_running_read_fails(true);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_IMAGE, crux_update_counter_recovery_finish(&r, &value));
    medium_running_read_fails(false);
    CHECK_INT(0, medium_counter_store_calls());

    CASE("recovery: the finish refuses a store whose copies were not both erased");
    unit_with_unusable_store(MEDIUM_COUNTER_CORRUPT);
    medium_counter_copy_set(0, MEDIUM_COUNTER_EMPTY, 0);
    release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = 8});
    medium_slot_load(running_slot_now(), release, release_size, true);
    reboot_and_start();
    size_t stores = medium_counter_store_calls();
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_FAILED, crux_update_counter_recovery_finish(&r, &value));
    CHECK_INT(stores, medium_counter_store_calls());

    CASE("recovery: a failed provisioning write is FAILED; a retry then succeeds");
    unit_with_unusable_store(MEDIUM_COUNTER_EMPTY);
    medium_slot_load(running_slot_now(), release, release_size, true);
    reboot_and_start();
    medium_counter_fail_next_store(true);
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_FAILED, crux_update_counter_recovery_finish(&r, &value));
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_OK, crux_update_counter_recovery_finish(&r, &value));
    CHECK_INT(8, value);

    CASE("recovery: before start, the check and the finish are NOT_READY");
    medium_init();
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY, check(&r, release, release_size));
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY,
              crux_update_counter_recovery_finish(&r, &value));
    CHECK_INT(0, medium_op_count());
}

/* The unit after the service steps: the release image runs, confirmed, and the store is erased. */
static void unit_ready_to_finish(void)
{
    unit_with_unusable_store(MEDIUM_COUNTER_EMPTY);
    release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = 8});
    medium_slot_load(running_slot_now(), release, release_size, true);
    reboot_and_start();
}

/*
 * The finish loads both copies, writes them and loads both again. A fault in that second pair
 * gives FAILED and leaves *stored alone, although every write reported success.
 */
static void read_back(void)
{
    const crux_update_counter_recovery_request_t r = request(true, true, MINIMUM);
    const uint32_t untouched = 0xA5A5A5A5u;
    uint32_t value = 0;

    for (uint32_t copy = 0; copy < MEDIUM_COUNTER_COPIES; copy++) {
        const size_t faulty_load = MEDIUM_COUNTER_COPIES + copy + 1u;

        CASE(copy == 0 ? "recovery: copy 0 cannot be read back: FAILED, stored untouched"
                       : "recovery: copy 1 cannot be read back: FAILED, stored untouched");
        unit_ready_to_finish();
        size_t loads = medium_counter_load_calls();
        medium_counter_fault_load(faulty_load, MEDIUM_COUNTER_IO, 0);
        value = untouched;
        CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_FAILED,
                  crux_update_counter_recovery_finish(&r, &value));
        CHECK_INT(untouched, value);
        CHECK_INT(loads + faulty_load, medium_counter_load_calls());
        CHECK_INT(MEDIUM_COUNTER_COPIES, medium_counter_store_calls());

        CASE(copy == 0 ? "recovery: copy 0 reads back M, below the value written: FAILED"
                       : "recovery: copy 1 reads back M, below the value written: FAILED");
        unit_ready_to_finish();
        loads = medium_counter_load_calls();
        medium_counter_fault_load(faulty_load, MEDIUM_COUNTER_OK, MINIMUM);
        value = untouched;
        CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_FAILED,
                  crux_update_counter_recovery_finish(&r, &value));
        CHECK_INT(untouched, value);
        CHECK_INT(loads + faulty_load, medium_counter_load_calls());
        CHECK_INT(MEDIUM_COUNTER_COPIES, medium_counter_store_calls());
        CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_OK, crux_update_counter_recovery_finish(&r, &value));
        CHECK_INT(8, value);

        /* The store should then hold 12, the valid copy, and not the running counter 8. */
        CASE(copy == 0 ? "recovery: copy 0 reads back below the higher valid copy: FAILED"
                       : "recovery: copy 1 reads back below the higher valid copy: FAILED");
        unit_ready_to_finish();
        medium_counter_copy_set(0, MEDIUM_COUNTER_OK, 12);
        medium_counter_fault_load(faulty_load, MEDIUM_COUNTER_OK, 8);
        value = untouched;
        CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_FAILED,
                  crux_update_counter_recovery_finish(&r, &value));
        CHECK_INT(untouched, value);
        CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_OK, crux_update_counter_recovery_finish(&r, &value));
        CHECK_INT(12, value);
    }
}

/*
 * recovery_e: a cut at every write and erase of the route, service steps and device steps, in
 * every mode. After the cut and the next boot: either the state before the route, or a store at or
 * above M; never a store below M that accepts an update. The service then runs the route again
 * from the start, and the store ends at the release image's counter.
 */
static void cut_sweep(void)
{
    const crux_update_counter_recovery_request_t r = request(true, true, MINIMUM);
    static const medium_cut_t modes[] = {MEDIUM_CUT_LANDS, MEDIUM_CUT_TORN, MEDIUM_CUT_LOST};
    static const medium_counter_state_t starts[] = {MEDIUM_COUNTER_CORRUPT, MEDIUM_COUNTER_EMPTY};
    unsigned cases = 0;
    bool every_allowed = true;
    bool resumed = true;
    char failure[160] = "";

    CASE("recovery_e: a cut at every write and erase of the route, then the route again");
    for (size_t st = 0; st < sizeof(starts) / sizeof(starts[0]); st++) {
        /* The device's finish operations, counted on an uncut route. */
        unit_with_unusable_store(starts[st]);
        release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = 8});
        route_t uncut = service_route(&r, no_cut);
        CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_OK, uncut.finish);
        /* The finish writes copy 0 and copy 1 of the store: every one of its operations is cut. */
        CHECK_INT(FINISH_OPS, medium_op_count());

        cut_t cuts[3u * 3u + FINISH_OPS * 3u];
        size_t n = 0;
        for (int step = STEP_PROGRAM; step <= STEP_ERASE_1; step++) {
            for (size_t m = 0; m < 3; m++) {
                cuts[n++] = (cut_t){(step_t)step, modes[m], 0};
            }
        }
        for (size_t op = 1; op <= FINISH_OPS; op++) {
            for (size_t m = 0; m < 3; m++) {
                cuts[n++] = (cut_t){STEP_FINISH, modes[m], op};
            }
        }
        for (size_t c = 0; c < n; c++) {
            unit_with_unusable_store(starts[st]);
            release_size = build_counter(release, (counter_image_t){.minor = 3, .counter = 8});
            uint32_t before_value = 0;
            medium_counter_state_t before = medium_counter_get(&before_value);
            route_t route = service_route(&r, cuts[c]);
            if (!route.cut && route.finish != CRUX_UPDATE_COUNTER_RECOVERY_OK) {
                every_allowed = false;
            }
            medium_reboot();
            bool started = crux_update_start(&medium_config) == CRUX_UPDATE_OK;
            uint32_t after_value = 0;
            medium_counter_state_t after = medium_counter_get(&after_value);
            uint32_t best = 0;
            bool any_valid = best_copy(&best);
            bool store_unchanged = after == before && after_value == before_value;
#if defined(CRUX_UPDATE_AGENT_COUNTER_PROVISIONED)
            /* With the option, the unusable store that service found refuses every update. */
            bool before_route = store_unchanged;
#else
            /* Without it, only the unit exactly as service found it: the old image still runs. */
            bool before_route =
                store_unchanged && cuts[c].step == STEP_PROGRAM && cuts[c].mode == MEDIUM_CUT_LOST;
#endif
            /* Never a valid store below M, and never an accepted candidate below M, except in
             * the state before the route. The probe stages nothing when it is refused. */
            bool ok = !(any_valid && best < MINIMUM) &&
                      (before_route || !started || !accepts(MINIMUM - 1u));
            if (!ok) {
                every_allowed = false;
                snprintf(failure, sizeof(failure),
                         "start %d step %d mode %d op %zu: store %d/%u, started %d",
                         (int)starts[st], (int)cuts[c].step, (int)cuts[c].mode, cuts[c].agent_op,
                         (int)after, (unsigned)after_value, started);
            }
            /* The service runs the route again from the start. */
            medium_reboot();
            if (crux_update_start(&medium_config) != CRUX_UPDATE_OK) {
                medium_slot_load(0, old_image, old_size, true); /* reprogrammed by service */
                medium_reboot();
                (void)crux_update_start(&medium_config);
            }
            route_t again = service_route(&r, no_cut);
            uint32_t final_value = 0;
            bool done = again.check == CRUX_UPDATE_COUNTER_RECOVERY_NOT_NEEDED
                            ? best_copy(&final_value) && final_value == 8u
                            : again.finish == CRUX_UPDATE_COUNTER_RECOVERY_OK && again.stored == 8u;
            if (!done) {
                resumed = false;
            }
            cases++;
        }
    }
    if (!every_allowed) {
        printf("  first disallowed result: %s\n", failure);
    }
    CHECK(cases > 0);
    CHECK(every_allowed);
    CHECK(resumed);
    printf("  route cut sweep: %u cases\n", cases);
}

int main(void)
{
    with_minimum();
    without_minimum();
    refusals();
    read_back();
    cut_sweep();
    return harness_finish("UpdateAgent.counter_recovery");
}
