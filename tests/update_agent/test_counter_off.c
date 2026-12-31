/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The default core, built without CRUX_UPDATE_AGENT_COUNTER: the security counter check is absent.
 * No counter port is called, and an image is accepted whatever its counter, as before the check
 * existed. The other suites of the default core (gates, table, power cut, negative, replay) are
 * the rest of this evidence.
 */
#include "common.h"

static uint8_t image[MEDIUM_IMAGE_MAX];

static crux_update_result_t begin(size_t size)
{
    medium_source_t state;
    crux_update_source_t source = medium_source(&state, image, size);
    return crux_update_begin(&source);
}

static void expect_no_counter_port_called(void)
{
    CHECK_INT(0, medium_counter_load_calls());
    CHECK_INT(0, medium_counter_store_calls());
    CHECK_INT(0, medium_running_read_calls());
    CHECK_INT(0, medium_counter_corrupt_calls());
    CHECK_INT(0, medium_counter_unreadable_calls());
    CHECK(!status_now().stored_minimum_behind);
    CHECK(!status_now().stored_minimum_reset);
}

int main(void)
{
    medium_image_spec_t spec;

    CASE("check_off_matches_today: a lower counter and an unreadable store are not consulted");
    medium_init();
    medium_counter_set(MEDIUM_COUNTER_IO, 0);
    start_ok();
    spec = medium_image_default(1, 1, 0);
    spec.security_counter = 0;
    CHECK_INT(CRUX_UPDATE_OK, begin(medium_image_build(&spec, image, sizeof(image))));
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    expect_no_counter_port_called();

    CASE("check_off_matches_today: an image without a counter entry is accepted");
    medium_init();
    medium_counter_set(MEDIUM_COUNTER_CORRUPT, 0);
    start_ok();
    spec = medium_image_default(1, 1, 0);
    spec.counter_entry = MEDIUM_COUNTER_ENTRY_NONE;
    CHECK_INT(CRUX_UPDATE_OK, begin(medium_image_build(&spec, image, sizeof(image))));
    expect_no_counter_port_called();

    CASE("check_off_matches_today: a protected area over 1024 bytes is accepted as before");
    medium_init();
    start_ok();
    spec = medium_image_default(1, 1, 0);
    spec.protected_extra = 1100;
    CHECK_INT(CRUX_UPDATE_OK, begin(medium_image_build(&spec, image, sizeof(image))));
    expect_no_counter_port_called();

    return harness_finish("update_agent_counter_off");
}
