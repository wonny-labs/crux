/* SPDX-License-Identifier: Apache-2.0 */
/*
 * crux_update_previous_verify(): the content of the previous image, before a reset that returns to
 * it. Runs over the default core and over the core with the security counter check. The digest and
 * the signature are the medium's fakes, so nothing here is evidence about PSA Crypto or MCUboot.
 */
#include "common.h"
#include "update_agent_port.h"

static uint8_t image[MEDIUM_IMAGE_MAX];
static uint8_t previous[MEDIUM_IMAGE_MAX];
static medium_source_t source_state;
static crux_update_source_t source;

/* 1.0.0 is confirmed in slot 0, and 1.1.0 runs on trial from slot 1. */
static void on_trial(void)
{
    medium_init();
    start_ok();
    source = medium_source(&source_state, image, build_image(image, 1, 1, 0));
    CHECK_INT(CRUX_UPDATE_OK, crux_update_begin(&source));
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    CHECK_INT(1, running_slot_now());
}

/* The previous image becomes @p size bytes of previous[], with the trailer of a confirmed one. */
static void previous_is(size_t size)
{
    medium_slot_load(0, previous, size, true);
}

static void intact(void)
{
    CASE("PREVIOUS: an intact image verifies, and nothing is written or changed");
    on_trial();
    const size_t operations = medium_op_count();
    const size_t reports = medium_progress_count();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_previous_verify());
    CHECK_INT(operations, medium_op_count());
    CHECK(medium_progress_count() > reports + 2u);
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    CHECK_INT(CRUX_UPDATE_OK, crux_update_previous_verify());
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());

    CASE("PREVIOUS: an image without a security counter entry, or with a lower one, verifies");
    on_trial();
    medium_image_spec_t spec = medium_image_default(1, 0, 0);
    spec.counter_entry = MEDIUM_COUNTER_ENTRY_NONE;
    previous_is(medium_image_build(&spec, previous, sizeof(previous)));
    CHECK_INT(CRUX_UPDATE_OK, crux_update_previous_verify());
    spec = medium_image_default(1, 0, 0);
    spec.security_counter = 0;
    previous_is(medium_image_build(&spec, previous, sizeof(previous)));
    CHECK_INT(CRUX_UPDATE_OK, crux_update_previous_verify());
}

static void expect_refused(void)
{
    const size_t operations = medium_op_count();
    CHECK_INT(CRUX_UPDATE_ERR_VERIFY, crux_update_previous_verify());
    CHECK_INT(operations, medium_op_count());
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
}

static void damaged(void)
{
    CASE("PREVIOUS: one changed bit anywhere is found, and the trial goes on");
    on_trial();
    const size_t size = build_image(previous, 1, 0, 0);
    /* The magic, the header, the first and a middle byte of the body, and the end of the tail. */
    const size_t offsets[] = {0, 20, MEDIUM_HEADER_SIZE, size / 2u, size - 1u};
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        previous[offsets[i]] ^= 0x01u;
        previous_is(size);
        /* The state of the slot reads the magic only, so it does not show the other changes. */
        CHECK(i == 0 || medium_slot_state(0) == CRUX_IMAGE_SLOT_STANDBY_CONFIRMED);
        expect_refused();
        previous[offsets[i]] ^= 0x01u;
    }

    CASE("PREVIOUS: a new digest over changed bytes does not help without the key");
    previous[MEDIUM_HEADER_SIZE] ^= 0x01u;
    medium_image_reseal_digest(previous, size);
    previous_is(size);
    expect_refused();

    CASE("PREVIOUS: an image of a key that the agent does not trust is refused");
    (void)build_image(previous, 1, 0, 0);
    medium_image_sign_with_untrusted_key(previous, size);
    previous_is(size);
    expect_refused();

    CASE("PREVIOUS: a length beyond the slot is refused");
    (void)build_image(previous, 1, 0, 0);
    previous[14] = 0x7Fu; /* the third byte of the image size */
    previous_is(size);
    expect_refused();

    CASE("PREVIOUS: a slot that cannot be read is refused");
    (void)build_image(previous, 1, 0, 0);
    previous_is(size);
    medium_fail_slot_reads(true);
    expect_refused();
    medium_fail_slot_reads(false);

    CASE("PREVIOUS: an erased slot is refused, and the running image can still be confirmed");
    for (uint32_t sector = 0; sector < MEDIUM_SECTOR_COUNT; sector++) {
        medium_slot_erase_sector(0, sector);
    }
    expect_refused();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
}

/* MCUboot takes the key from the key-hash entry in front of the signature entry. Without it the
 * bootloader refuses an image whose digest and signature are right. */
static void key_hash(void)
{
    CASE("PREVIOUS: a changed bit in the key-hash entry is found: its value, then its type");
    on_trial();
    const size_t size = build_image(previous, 1, 0, 0);
    const size_t value = medium_image_tlv_value_offset(previous, size, 0x01u);
    const size_t offsets[] = {value, value + CRUX_UPDATE_DIGEST_SIZE - 1u, value - 4u};
    CHECK(value != 0);
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        previous[offsets[i]] ^= 0x04u;
        previous_is(size);
        expect_refused();
        previous[offsets[i]] ^= 0x04u;
    }
    previous_is(size);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_previous_verify());

    CASE("PREVIOUS: no key-hash entry, two, a short one and one after the signature are refused");
    const medium_key_hash_entry_t entries[] = {
        MEDIUM_KEY_HASH_ENTRY_NONE, MEDIUM_KEY_HASH_ENTRY_DUPLICATE, MEDIUM_KEY_HASH_ENTRY_SHORT,
        MEDIUM_KEY_HASH_ENTRY_LAST};
    for (size_t i = 0; i < sizeof(entries) / sizeof(entries[0]); i++) {
        medium_image_spec_t spec = medium_image_default(1, 0, 0);
        spec.key_hash_entry = entries[i];
        previous_is(medium_image_build(&spec, previous, sizeof(previous)));
        expect_refused();
    }
}

static void only_on_trial(void)
{
    CASE("PREVIOUS: before the start and in every state but TESTING it reads nothing");
    medium_init();
    const size_t reports = medium_progress_count();
    CHECK_INT(CRUX_UPDATE_ERR_NOT_READY, crux_update_previous_verify());
    start_ok();
    CHECK_INT(CRUX_UPDATE_ERR_STATE, crux_update_previous_verify());
    CHECK_INT(reports, medium_progress_count());
    source = medium_source(&source_state, image, build_image(image, 1, 1, 0));
    CHECK_INT(CRUX_UPDATE_OK, crux_update_begin(&source));
    CHECK_INT(CRUX_UPDATE_STATE_WAITING_RESET, state_now());
    CHECK_INT(CRUX_UPDATE_ERR_STATE, crux_update_previous_verify());
}

static bool inside;

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the progress port fixes this signature
static void during_the_check(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, phase);
    CHECK_INT(0, done);
    CHECK_INT(0, total);
    inside = true;
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_confirm());
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_reset_prepare());
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_previous_verify());
}

static void holds_the_lock(void)
{
    CASE("PREVIOUS: it is busy while the agent is held, and holds the agent itself");
    on_trial();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_previous_verify());
    crux_update_reset_abandon();
    inside = false;
    medium_set_progress_hook(during_the_check);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_previous_verify());
    medium_set_progress_hook(NULL);
    CHECK(inside);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
}

int main(void)
{
    intact();
    damaged();
    key_hash();
    only_on_trial();
    holds_the_lock();
    return harness_finish("update_agent_previous");
}
