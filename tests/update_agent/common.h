/* SPDX-License-Identifier: Apache-2.0 */
/* Helpers shared by the update agent suites. */
#ifndef CRUX_UPDATE_AGENT_TEST_COMMON_H
#define CRUX_UPDATE_AGENT_TEST_COMMON_H

#include "harness.h"
#include "image_state_host.h"
#include "medium.h"

#include <crux/update_agent.h>

#include <stdio.h>
#include <string.h>

static inline crux_update_status_t status_now(void)
{
    crux_update_status_t status = {0};
    CHECK_INT(CRUX_UPDATE_OK, crux_update_status_get(&status));
    return status;
}

static inline crux_update_state_t state_now(void)
{
    return status_now().state;
}

static inline void start_ok(void)
{
    CHECK_INT(CRUX_UPDATE_OK, crux_update_start(&medium_config));
}

/* A reset, then the agent starts again. */
static inline void reboot_and_start(void)
{
    medium_reboot();
    start_ok();
}

static inline size_t build_image(uint8_t *out, uint8_t major, uint8_t minor, uint16_t revision)
{
    medium_image_spec_t spec = medium_image_default(major, minor, revision);
    return medium_image_build(&spec, out, (size_t)MEDIUM_IMAGE_MAX);
}

static inline crux_image_slot_t running_slot_now(void)
{
    crux_image_boot_record_t record = {0};
    CHECK_INT(CRUX_IMAGE_OK, crux_image_boot_record_get(&record));
    return record.running_slot;
}

/*
 * The mode of a suite that runs twice. Without an argument the bootloader model erases a slot that
 * it refuses. With the argument "keep" it leaves the slot as it is. Any other argument is an error.
 */
static inline bool refused_slot_mode(int argc, char **argv, bool *keep)
{
    *keep = argc == 2 && strcmp(argv[1], "keep") == 0;
    if (argc > 1 && !*keep) {
        printf("usage: %s [keep]\n", argv[0]);
        return false;
    }
    image_state_host_set_refused_slot_kept(*keep);
    return true;
}

/*
 * A reset. A bootloader that keeps a refused slot changes no image byte. The medium holds a trailer
 * as the double's slot view and not as bytes, so a suite checks the trailer through the slot state.
 */
static inline void reboot_checked(bool keep)
{
    static uint8_t before[CRUX_IMAGE_SLOT_COUNT][MEDIUM_SLOT_SIZE];
    for (crux_image_slot_t s = 0; s < CRUX_IMAGE_SLOT_COUNT; s++) {
        memcpy(before[s], medium_slot_bytes(s), sizeof(before[s]));
    }
    medium_reboot();
    for (crux_image_slot_t s = 0; keep && s < CRUX_IMAGE_SLOT_COUNT; s++) {
        CHECK(memcmp(before[s], medium_slot_bytes(s), sizeof(before[s])) == 0);
    }
}

#endif /* CRUX_UPDATE_AGENT_TEST_COMMON_H */
