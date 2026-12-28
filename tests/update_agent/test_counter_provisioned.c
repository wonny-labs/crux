/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The security counter check with the provisioned-product option
 * (CRUX_UPDATE_AGENT_COUNTER_PROVISIONED): after provisioning, a store whose two copies read empty
 * refuses every update even when the running image verifies, and a store with no valid copy and a
 * copy that fails its integrity check refuses every update and still reports it. Provisioning
 * refuses an empty store, except in a manufacturing build
 * (CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING), where it writes it; the suite runs in both builds. The
 * rest of the check is unchanged: a valid copy still works and is repaired, and crux_update_start()
 * still reads nothing. A refusal leaves everything untouched.
 */
#include "common.h"
#include "update_agent_port.h"

#include <crux/update_agent_service.h>

static uint8_t image[MEDIUM_IMAGE_MAX];
static uint8_t running[MEDIUM_IMAGE_MAX];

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

/* Running 1.running_minor.0, confirmed and verified, with its counter; the store as given. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): version, counter, store, value
static void fresh(uint8_t running_minor, uint32_t running_counter, medium_counter_state_t store,
                  uint32_t stored)
{
    medium_init();
    counter_image_t id = {.minor = running_minor, .counter = running_counter};
    size_t size = build_counter(running, id);
    medium_slot_load(0, running, size, true);
    medium_counter_set(store, stored);
    start_ok();
    CHECK_INT(CRUX_UPDATE_STATE_IDLE, state_now());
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

static void empty_store(void)
{
    size_t size;

    CASE("provisioned_empty_store_refuses: verified running image, higher candidate, COUNTER_IO");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    size = build_counter(image, (counter_image_t){.minor = 6, .counter = 9});
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(0, medium_counter_corrupt_calls());
    CHECK(!status_now().stored_minimum_reset);

    CASE("provisioned_empty_store_refuses: a candidate equal to the running counter too");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    size = build_counter(image, (counter_image_t){.minor = 6, .counter = 5});
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);

    CASE("provisioned_empty_store_refuses: again in the next boot, nothing written meanwhile");
    reboot_and_start();
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    uint32_t value = 0;
    CHECK_INT(MEDIUM_COUNTER_EMPTY, medium_counter_get(&value));

    CASE("provisioned_empty_store: an empty copy beside a valid one is still repaired");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    medium_counter_copy_set(1, MEDIUM_COUNTER_EMPTY, 0);
    size = build_counter(image, (counter_image_t){.minor = 6, .counter = 5});
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(MEDIUM_COUNTER_OK, medium_counter_get(&value));
    CHECK_INT(5, value);
}

static void damaged_store(void)
{
    size_t size;

    CASE("provisioned_corrupt_store_refuses: verified running image, COUNTER_IO, one report");
    fresh(5, 5, MEDIUM_COUNTER_CORRUPT, 0);
    size = build_counter(image, (counter_image_t){.minor = 6, .counter = 9});
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(1, medium_counter_corrupt_calls());
    CHECK(!medium_counter_corrupt_recovered());
    CHECK_INT(0, medium_counter_corrupt_value());
    CHECK(!status_now().stored_minimum_reset);

    CASE("provisioned_corrupt_store_refuses: once per boot, and again after a reboot");
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(1, medium_counter_corrupt_calls());
    reboot_and_start();
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(2, medium_counter_corrupt_calls());

    CASE("provisioned_corrupt_store: a damaged copy beside an empty one refuses and reports");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    medium_counter_copy_set(0, MEDIUM_COUNTER_CORRUPT, 0);
    size = build_counter(image, (counter_image_t){.minor = 6, .counter = 9});
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
    CHECK_INT(1, medium_counter_corrupt_calls());
    CHECK(!medium_counter_corrupt_recovered());

    CASE("provisioned_corrupt_store: a damaged copy beside a valid one uses the valid copy");
    fresh(5, 5, MEDIUM_COUNTER_OK, 7);
    medium_counter_copy_set(1, MEDIUM_COUNTER_CORRUPT, 0);
    size = build_counter(image, (counter_image_t){.minor = 6, .counter = 6});
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER);
    size = build_counter(image, (counter_image_t){.minor = 6, .counter = 7});
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(0, medium_counter_corrupt_calls());

    CASE("provisioned_corrupt_store: provisioning still refuses a damaged store");
    fresh(5, 5, MEDIUM_COUNTER_CORRUPT, 0);
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER_IO, crux_update_counter_provision());
    CHECK_INT(0, medium_counter_store_calls());
}

#if defined(CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING)
/* The manufacturing build: provisioning writes the first value into an empty store. */
static void provisioning(void)
{
    uint32_t value = 0;

    CASE("provisioned_manufacturing_provisioning_writes_an_empty_store, and begin then stages");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_counter_provision());
    CHECK_INT(MEDIUM_COUNTER_OK, medium_counter_get(&value));
    CHECK_INT(5, value);
    size_t size = build_counter(image, (counter_image_t){.minor = 6, .counter = 5});
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    CHECK_INT(CRUX_UPDATE_STATE_WAITING_RESET, state_now());
}
#else
/*
 * A field build: provisioning refuses an empty store, because it would rebuild the floor from the
 * running image with no minimum. Only a manufacturing build or the counter recovery writes it.
 */
static void provisioning(void)
{
    uint32_t value = 0;
    size_t size;

    CASE("provisioned_field_provisioning_refuses_an_empty_store: COUNTER_IO, nothing written");
    fresh(5, 5, MEDIUM_COUNTER_EMPTY, 0);
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER_IO, crux_update_counter_provision());
    CHECK_INT(0, medium_counter_store_calls());
    CHECK_INT(MEDIUM_COUNTER_EMPTY, medium_counter_get(&value));
    CHECK_INT(0, medium_counter_corrupt_calls());
    size = build_counter(image, (counter_image_t){.minor = 6, .counter = 5});
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO); /* the store is still unusable */

    CASE("provisioned_field_provisioning_refuses_an_empty_store: a running image without a counter "
         "too");
    medium_init();
    medium_image_spec_t spec = medium_image_default(1, 5, 0);
    spec.counter_entry = MEDIUM_COUNTER_ENTRY_NONE;
    size = medium_image_build(&spec, running, sizeof(running));
    medium_slot_load(0, running, size, true);
    medium_counter_set(MEDIUM_COUNTER_EMPTY, 0);
    start_ok();
    CHECK_INT(CRUX_UPDATE_ERR_COUNTER_IO, crux_update_counter_provision());
    CHECK_INT(0, medium_counter_store_calls());

    CASE("provisioned_field_provisioning: an empty copy beside a valid one is still repaired");
    fresh(5, 7, MEDIUM_COUNTER_OK, 6);
    medium_counter_copy_set(1, MEDIUM_COUNTER_EMPTY, 0);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_counter_provision());
    for (uint32_t c = 0; c < MEDIUM_COUNTER_COPIES; c++) {
        CHECK_INT(MEDIUM_COUNTER_OK, medium_counter_copy_get(c, &value));
        CHECK_INT(7, value);
    }
}
#endif

static void confirm_writes_nothing(void)
{
    size_t size;
    uint32_t value = 0;

    CASE("provisioned: the raise after confirm writes nothing to an empty store");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, (counter_image_t){.minor = 6, .counter = 7});
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    medium_counter_set(MEDIUM_COUNTER_EMPTY, 0); /* the store is erased during the trial */
    size_t stores = medium_counter_store_calls();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    CHECK_INT(stores, medium_counter_store_calls());
    CHECK_INT(MEDIUM_COUNTER_EMPTY, medium_counter_get(&value));

    CASE("provisioned: the raise after confirm writes nothing to a damaged store, and reports it");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, (counter_image_t){.minor = 6, .counter = 7});
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    medium_counter_set(MEDIUM_COUNTER_CORRUPT, 0);
    stores = medium_counter_store_calls();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    CHECK_INT(stores, medium_counter_store_calls());
    CHECK_INT(1, medium_counter_corrupt_calls());
    CHECK(!medium_counter_corrupt_recovered());
    CHECK(!status_now().stored_minimum_reset);

    CASE("provisioned: the raise after confirm still raises a valid store");
    fresh(5, 5, MEDIUM_COUNTER_OK, 5);
    size = build_counter(image, (counter_image_t){.minor = 6, .counter = 7});
    CHECK_INT(CRUX_UPDATE_OK, begin(image, size));
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    CHECK_INT(MEDIUM_COUNTER_OK, medium_counter_get(&value));
    CHECK_INT(7, value);
}

static void unchanged(void)
{
    CASE("provisioned: crux_update_start() reads and writes no counter, whatever the store");
    medium_init();
    size_t size = build_counter(running, (counter_image_t){.minor = 5, .counter = 5});
    medium_slot_load(0, running, size, true);
    medium_counter_set(MEDIUM_COUNTER_CORRUPT, 0);
    start_ok();
    CHECK_INT(0, medium_counter_load_calls());
    CHECK_INT(0, medium_counter_store_calls());
    CHECK_INT(0, medium_counter_corrupt_calls());
    CHECK_INT(CRUX_UPDATE_STATE_IDLE, state_now());

    CASE("provisioned: an unreadable copy still refuses with COUNTER_IO");
    fresh(5, 5, MEDIUM_COUNTER_IO, 0);
    size = build_counter(image, (counter_image_t){.minor = 6, .counter = 9});
    expect_refusal(size, CRUX_UPDATE_ERR_COUNTER_IO);
}

int main(void)
{
    empty_store();
    damaged_store();
    provisioning();
    confirm_writes_nothing();
    unchanged();
#if defined(CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING)
    return harness_finish("UpdateAgent.counter_provisioned.manufacturing");
#else
    return harness_finish("UpdateAgent.counter_provisioned");
#endif
}
