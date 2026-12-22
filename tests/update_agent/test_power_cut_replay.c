/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Power-cut replay of the update agent over the simulated medium, for one slot geometry per build.
 * An uncut attempt is counted once; then, for every medium operation of it and each of the three
 * cut modes (lands, torn, lost), the attempt runs again from the same start with the cut armed, the
 * device resets (the image state double's hand model of the bootloader runs) and the agent starts
 * again. The run fails closed when:
 *
 *  - the agent never reports success over a slot that does not hold the whole image;
 *  - a whole header magic is never over a torn header;
 *  - after the reset either the old image runs, confirmed, with the staging slot empty or holding
 *    a whole image, or the new image runs on trial and its slot holds every byte of it;
 *  - with the argument "keep", where the bootloader model leaves a slot that it refuses, the reset
 *    changes no image byte of either slot (the trailer is checked through the slot state), and a
 *    kept slot holds every byte of the new image or of the refused image that it replaces;
 *  - when the old image runs, a tampered image offered after the cut is refused with no medium
 *    operation;
 *  - when the old image runs, a retry with the valid image then succeeds and boots on trial.
 *
 * The geometry comes from compile definitions (tests/update_agent/CMakeLists.txt): sector size,
 * sector count, trailer size, header size and write block. These values are provisional until plan
 * decision D8 fixes the slot layout. The simulated medium keeps each slot in its own buffer, so a
 * slot offset is not a parameter here. In the emmc512 geometry (write block 512, header 512,
 * trailer 1024) a torn slot write lands no bytes, because half of a 512-byte write rounds down to
 * zero write blocks, so for slot writes a torn cut and a lost cut leave the same bytes. A torn
 * erase or a torn contract write can differ from a lost one; it equals it when the sector is
 * already blank or when neither flag condition of the contract write holds. Record store and clear
 * treat a torn cut as a lost one in every geometry.
 *
 * These are results over a simulated medium and a hand model of the bootloader. They do not show
 * how a real eMMC device or flash part behaves on a power cut (write caching, reordering, torn
 * sectors), and they say nothing about the real bootloader.
 */
#include "common.h"

#include <stdio.h>
#include <string.h>

#ifndef REPLAY_WRITE_BLOCK
#define REPLAY_WRITE_BLOCK 1u
#endif
#ifndef REPLAY_LABEL
#define REPLAY_LABEL "default geometry"
#endif

/* PRIOR_TRIED and PRIOR_STAGED are slots that the bootloader refused and kept, for "keep" only. */
typedef enum { PRIOR_EMPTY, PRIOR_STANDBY, PRIOR_TRIED, PRIOR_STAGED } prior_t;

static uint8_t candidate[MEDIUM_IMAGE_MAX];
static size_t candidate_size;
static uint8_t tampered[MEDIUM_IMAGE_MAX];
static uint8_t standby[MEDIUM_IMAGE_MAX];
static size_t standby_size;
static uint8_t refused_image[MEDIUM_IMAGE_MAX]; /* 1.0.5, refused and kept, or size 0 */
static size_t refused_size;
static crux_image_slot_state_t refused_state;
static uint8_t old_image[MEDIUM_IMAGE_MAX];
static size_t old_image_size;
static bool keep; /* the bootloader leaves a slot that it refuses, instead of erasing it */
static unsigned kept_slots;

static crux_update_result_t begin(const uint8_t *data, size_t size)
{
    medium_source_t state;
    crux_update_source_t source = medium_source(&state, data, size);
    return crux_update_begin(&source);
}

/* A refused slot that the bootloader kept: an unconfirmed trial, or an image never requested. */
static void leave_refused_slot(prior_t prior)
{
    refused_size = build_image(refused_image, 1, 0, 5);
    if (prior == PRIOR_TRIED) {
        refused_state = CRUX_IMAGE_SLOT_TRIED;
        CHECK_INT(CRUX_UPDATE_OK, begin(refused_image, refused_size));
        reboot_and_start();
        CHECK_INT(1, running_slot_now());
    } else {
        refused_state = CRUX_IMAGE_SLOT_STAGED;
        image_state_host_fail_nth_write(1);
        medium_fail_next_slot_erase(true);
        CHECK_INT(CRUX_UPDATE_ERR_REQUEST, begin(refused_image, refused_size));
    }
    reboot_and_start();
    CHECK_INT(0, running_slot_now());
    CHECK_INT(refused_state, medium_slot_state(1));
}

/*
 * Running slot 0 with 1.0.0 confirmed; slot 1 empty, an older confirmed standby (0.9.0), or a
 * refused and kept 1.0.5.
 */
static void fresh(prior_t prior)
{
    medium_init();
    medium_set_write_block(REPLAY_WRITE_BLOCK);
    old_image_size = build_image(old_image, 1, 0, 0);
    candidate_size = build_image(candidate, 1, 1, 0);
    memcpy(tampered, candidate, candidate_size);
    tampered[MEDIUM_HEADER_SIZE + 17u] ^= 0x01u;
    standby_size = 0;
    refused_size = 0;
    if (prior == PRIOR_STANDBY) {
        standby_size = build_image(standby, 0, 9, 0);
        medium_slot_load(1, standby, standby_size, true);
    }
    start_ok();
    if (prior == PRIOR_TRIED || prior == PRIOR_STAGED) {
        leave_refused_slot(prior);
    }
}

static bool slot1_holds(const uint8_t *data, size_t size)
{
    return size != 0 && memcmp(medium_slot_bytes(1), data, size) == 0;
}

/* At the cut, before the reset. */
static void check_at_the_cut(crux_update_result_t result)
{
    const uint8_t *slot = medium_slot_bytes(1);
    if (result == CRUX_UPDATE_OK || state_now() == CRUX_UPDATE_STATE_WAITING_RESET) {
        CHECK(slot1_holds(candidate, candidate_size));
    }
    if (memcmp(slot, candidate, 4) == 0) { /* a whole magic is never over a torn header */
        CHECK(memcmp(slot, candidate, MEDIUM_HEADER_SIZE) == 0 ||
              (standby_size != 0 && memcmp(slot, standby, MEDIUM_HEADER_SIZE) == 0) ||
              (refused_size != 0 && memcmp(slot, refused_image, MEDIUM_HEADER_SIZE) == 0));
    }
    if (memcmp(slot, candidate, MEDIUM_HEADER_SIZE) == 0) {
        /* the agent writes the body before the header, so a whole header means a whole image */
        CHECK(slot1_holds(candidate, candidate_size));
    }
}

/* After the reset: the old image runs and nothing half-written is valid, or the new one runs. */
static void check_after_the_reset(void)
{
    crux_image_boot_record_t record = {0};
    CHECK_INT(CRUX_IMAGE_OK, crux_image_boot_record_get(&record));
    CHECK(memcmp(medium_slot_bytes(0), old_image, old_image_size) == 0);
    crux_update_status_t status = status_now();
    crux_image_slot_state_t slot1 = medium_slot_state(1);
    if (record.running_slot == 1) {
        CHECK(slot1_holds(candidate, candidate_size)); /* every byte of what runs */
        CHECK_INT(1, record.running_version.minor);
        CHECK_INT(CRUX_UPDATE_STATE_TESTING, status.state);
        CHECK_INT(CRUX_IMAGE_OUTCOME_TESTING, status.outcome);
        return;
    }
    CHECK_INT(0, record.running_slot);
    CHECK(record.running_confirmed);
    CHECK_INT(1, record.running_version.major);
    CHECK_INT(0, record.running_version.minor);
    CHECK(status.state == CRUX_UPDATE_STATE_IDLE || status.state == CRUX_UPDATE_STATE_OUTCOME);
    if (refused_size != 0 && slot1 == refused_state && slot1_holds(refused_image, refused_size)) {
        return; /* the cut came before the erase: still refused, still whole */
    }
    if (keep && (slot1 == CRUX_IMAGE_SLOT_STAGED || slot1 == CRUX_IMAGE_SLOT_INVALID)) {
        /* not requested, or a torn request: refused and kept, never a partial image */
        CHECK(slot1_holds(candidate, candidate_size));
        kept_slots++;
        return;
    }
    CHECK(slot1 == CRUX_IMAGE_SLOT_EMPTY || slot1 == CRUX_IMAGE_SLOT_STANDBY_CONFIRMED);
    if (slot1 == CRUX_IMAGE_SLOT_STANDBY_CONFIRMED) {
        /* a valid header is never over a partial image: only the untouched older standby */
        CHECK(slot1_holds(standby, standby_size));
    }
}

/*
 * When the new image runs, it is confirmed. When the old image runs, a tampered image is refused
 * with no operation; then the valid image stages and boots.
 */
static void check_recovery(void)
{
    if (running_slot_now() == 1) {
        CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
        return;
    }
    crux_update_state_t state = state_now();
    size_t ops = medium_op_count();
    CHECK_INT(CRUX_UPDATE_ERR_HASH, begin(tampered, candidate_size));
    CHECK_INT(ops, medium_op_count());
    CHECK_INT(state, state_now());

    CHECK_INT(CRUX_UPDATE_OK, begin(candidate, candidate_size));
    reboot_and_start();
    CHECK_INT(1, running_slot_now());
    CHECK(slot1_holds(candidate, candidate_size));
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
}

static void replay(prior_t prior, const char *label)
{
    static const medium_cut_t modes[3] = {MEDIUM_CUT_LANDS, MEDIUM_CUT_TORN, MEDIUM_CUT_LOST};
    static char name[160];

    fresh(prior);
    CHECK_INT(CRUX_UPDATE_OK, begin(candidate, candidate_size));
    const size_t total = medium_op_count();
    CHECK(total > 5u);
    /* an image that is replaced is erased first, so the cuts below fall into its erase too */
    CHECK((prior != PRIOR_EMPTY) == (medium_op_find(MEDIUM_OP_SLOT_ERASE, 0) != 0));

    for (size_t op = 1; op <= total; op++) {
        for (unsigned m = 0; m < 3u; m++) {
            (void)snprintf(name, sizeof(name), "replay (%s, %s): cut at op %zu of %zu, mode %u",
                           REPLAY_LABEL, label, op, total, m);
            CASE(name);
            fresh(prior);
            medium_cut_at(op, modes[m]);
            crux_update_result_t result = begin(candidate, candidate_size);
            CHECK(medium_power_lost());
            check_at_the_cut(result);
            reboot_checked(keep);
            start_ok();
            check_after_the_reset();
            check_recovery();
        }
    }
}

int main(int argc, char **argv)
{
    if (!refused_slot_mode(argc, argv, &keep)) {
        return 2;
    }
    replay(PRIOR_EMPTY, "slot empty");
    replay(PRIOR_STANDBY, "older standby");
    if (keep) {
        replay(PRIOR_TRIED, "kept failed trial");
        replay(PRIOR_STAGED, "kept image without a request");
    }
    CASE("the keep mode met at least one refused slot that was kept");
    CHECK(keep == (kept_slots > 0u));
    return harness_finish(keep ? "update_agent_power_cut_replay keep"
                               : "update_agent_power_cut_replay");
}
