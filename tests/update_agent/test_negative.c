/*
 * Negative tests of the checks of TR6: tampered images, a wrong signing key, truncated or
 * malformed headers and metadata, and a slot geometry that cannot hold the image. Every case must
 * fail closed: the agent refuses the image with the expected code, makes no medium operation, and
 * leaves the active slot, the staging slot, the attempt record and its state as they were. Where a
 * case says so, a reset follows and the old image still runs, confirmed.
 *
 * The digest and the signature are those of the Host fakes (medium.c), not SHA-256 and ECDSA. A
 * wrong key here is a second fake key; the native_sim suite (tests/update_agent/zephyr) refuses an
 * image signed with a real foreign ECDSA key. Rollback protection is not enabled, so no case here
 * covers it. This suite runs the default core, without the security counter check; the counter
 * cases are in test_counter.c.
 */
#include "common.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The image layout of medium_image_build() with the default spec. */
#define BODY_SIZE 3000u
#define PROTECTED_SIZE 12u
#define TLV_INFO (MEDIUM_HEADER_SIZE + BODY_SIZE + PROTECTED_SIZE)
#define TYPE_SHA256 0x10u
#define TYPE_SIGNATURE 0x22u
#define SIGNATURE_ENTRY 68u /* 4 bytes of type and length, 64 of value */

static uint8_t image[MEDIUM_IMAGE_MAX];
static uint8_t other[MEDIUM_IMAGE_MAX];

typedef struct {
    crux_update_state_t state;
    bool record_present;
    crux_image_attempt_t record;
    crux_image_slot_t running;
    crux_image_slot_state_t slot_state[CRUX_IMAGE_SLOT_COUNT];
    size_t writes[CRUX_IMAGE_SLOT_COUNT];
    size_t ops;
    uint8_t bytes[CRUX_IMAGE_SLOT_COUNT][MEDIUM_SLOT_SIZE];
} snapshot_t;

static snapshot_t before;

static void snapshot_take(snapshot_t *s)
{
    s->state = state_now();
    s->record = (crux_image_attempt_t){0};
    s->record_present = medium_record_get(&s->record);
    s->running = running_slot_now();
    s->ops = medium_op_count();
    for (crux_image_slot_t slot = 0; slot < CRUX_IMAGE_SLOT_COUNT; slot++) {
        s->slot_state[slot] = medium_slot_state(slot);
        s->writes[slot] = medium_slot_write_count(slot);
        memcpy(s->bytes[slot], medium_slot_bytes(slot), sizeof(s->bytes[slot]));
    }
}

static bool records_equal(const crux_image_attempt_t *a, const crux_image_attempt_t *b)
{
    return a->slot == b->slot && a->requested == b->requested &&
           crux_image_version_compare(&a->version, &b->version) == 0 &&
           a->version.build == b->version.build;
}

/* Everything the snapshot holds is as it was, and no medium operation was made. */
static void check_unchanged(const snapshot_t *s)
{
    crux_image_attempt_t record = {0};
    bool present = medium_record_get(&record);
    CHECK_INT(s->ops, medium_op_count());
    CHECK_INT(s->state, state_now());
    CHECK_INT(s->record_present, present);
    CHECK(!present || records_equal(&s->record, &record));
    CHECK_INT(s->running, running_slot_now());
    for (crux_image_slot_t slot = 0; slot < CRUX_IMAGE_SLOT_COUNT; slot++) {
        CHECK_INT(s->slot_state[slot], medium_slot_state(slot));
        CHECK_INT(s->writes[slot], medium_slot_write_count(slot));
        CHECK(memcmp(s->bytes[slot], medium_slot_bytes(slot), sizeof(s->bytes[slot])) == 0);
    }
}

static void expect_fail_closed_source(const crux_update_source_t *source,
                                      crux_update_result_t expected)
{
    snapshot_take(&before);
    CHECK_INT(expected, crux_update_begin(source));
    CHECK_INT(expected, status_now().last_result);
    check_unchanged(&before);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a size and a result code, distinct roles
static void expect_fail_closed(const uint8_t *data, size_t size, crux_update_result_t expected)
{
    medium_source_t state;
    crux_update_source_t source = medium_source(&state, data, size);
    expect_fail_closed_source(&source, expected);
}

/* After a refusal from IDLE, a reset boots the old image, confirmed, and slot 1 is as it was. */
static void expect_old_image_after_reset(void)
{
    crux_image_slot_state_t slot1 = medium_slot_state(1);
    reboot_and_start();
    crux_image_boot_record_t record = {0};
    CHECK_INT(CRUX_IMAGE_OK, crux_image_boot_record_get(&record));
    CHECK_INT(0, record.running_slot);
    CHECK(record.running_confirmed);
    CHECK_INT(1, record.running_version.major);
    CHECK_INT(0, record.running_version.minor);
    CHECK_INT(CRUX_UPDATE_STATE_IDLE, state_now());
    CHECK_INT(slot1, medium_slot_state(1));
}

/* The untampered image is still accepted: the refusals left nothing behind. */
static void expect_valid_image_accepted(void)
{
    size_t size = build_image(other, 1, 1, 0);
    medium_source_t state;
    crux_update_source_t source = medium_source(&state, other, size);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_begin(&source));
    CHECK_INT(CRUX_UPDATE_STATE_WAITING_RESET, state_now());
}

static void fresh(void)
{
    medium_init();
    start_ok();
    CHECK_INT(CRUX_UPDATE_STATE_IDLE, state_now());
}

static size_t fresh_image(void)
{
    fresh();
    return build_image(image, 1, 1, 0);
}

static void put_u16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

/* The type and length of the entry whose value starts at @p value. */
static uint8_t *entry_of(size_t value)
{
    return &image[value - 4u];
}

/* Appends a copy of an entry to the metadata area: the image then carries it twice. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a size and an entry type, distinct roles
static size_t append_copy_of_entry(size_t size, uint16_t type)
{
    size_t value = medium_image_tlv_value_offset(image, size, type);
    uint16_t length = get_u16(&entry_of(value)[2]);
    memcpy(&image[size], entry_of(value), 4u + length);
    put_u16(&image[TLV_INFO + 2u], get_u16(&image[TLV_INFO + 2u]) + 4u + length);
    return size + 4u + length;
}

static void tampered_images(void)
{
    size_t size;

    CASE("Tampered body: the first body byte changed is refused (hash)");
    size = fresh_image();
    image[MEDIUM_HEADER_SIZE] ^= 0x01u;
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_HASH);
    expect_old_image_after_reset();

    CASE("Tampered body: the last body byte changed is refused (hash)");
    size = fresh_image();
    image[MEDIUM_HEADER_SIZE + BODY_SIZE - 1u] ^= 0x80u;
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_HASH);

    CASE("Tampered body with the SHA-256 entry written again is refused (signature)");
    size = fresh_image();
    image[MEDIUM_HEADER_SIZE + 1234u] ^= 0x10u;
    medium_image_reseal_digest(image, size);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_SIGNATURE);
    expect_old_image_after_reset();
    expect_valid_image_accepted();

    CASE("A raised version with the SHA-256 entry written again is refused (signature)");
    size = fresh_image();
    image[21] = 9; /* 1.1.0 becomes 1.9.0 */
    medium_image_reseal_digest(image, size);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_SIGNATURE);

    CASE("A changed protected area with the SHA-256 entry written again is refused (signature)");
    size = fresh_image();
    image[MEDIUM_HEADER_SIZE + BODY_SIZE + 8u] ^= 0x01u;
    medium_image_reseal_digest(image, size);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_SIGNATURE);

    CASE("A tampered image refused over an older standby leaves the standby as it was");
    fresh();
    {
        size_t standby_size = build_image(other, 0, 9, 0);
        medium_slot_load(1, other, standby_size, true);
        size = build_image(image, 1, 1, 0);
        image[MEDIUM_HEADER_SIZE + 7u] ^= 0x01u;
        medium_image_reseal_digest(image, size);
        expect_fail_closed(image, size, CRUX_UPDATE_ERR_SIGNATURE);
        CHECK_INT(CRUX_IMAGE_SLOT_STANDBY_CONFIRMED, medium_slot_state(1));
        expect_old_image_after_reset();
    }
}

static void wrong_signatures(void)
{
    size_t size;
    size_t value;

    CASE("Wrong signing key: a signature over the right digest by an untrusted key is refused");
    size = fresh_image();
    medium_image_sign_with_untrusted_key(image, size);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_SIGNATURE);
    expect_old_image_after_reset();
    expect_valid_image_accepted();

    CASE("Wrong signing key: a tampered image resealed and signed by an untrusted key is refused");
    size = fresh_image();
    image[MEDIUM_HEADER_SIZE + 99u] ^= 0x01u;
    medium_image_reseal_digest(image, size);
    medium_image_sign_with_untrusted_key(image, size);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_SIGNATURE);

    CASE("A trusted signature copied from another image is refused");
    size = fresh_image();
    {
        size_t other_size = build_image(other, 1, 2, 0);
        size_t from = medium_image_tlv_value_offset(other, other_size, TYPE_SIGNATURE);
        value = medium_image_tlv_value_offset(image, size, TYPE_SIGNATURE);
        CHECK(from != 0 && value != 0);
        memcpy(&image[value], &other[from], SIGNATURE_ENTRY - 4u);
    }
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_SIGNATURE);

    CASE("A signature of all zero bytes is refused");
    size = fresh_image();
    value = medium_image_tlv_value_offset(image, size, TYPE_SIGNATURE);
    memset(&image[value], 0, SIGNATURE_ENTRY - 4u);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_SIGNATURE);

    CASE("A signature one byte short (a shortened entry) is refused");
    size = fresh_image();
    value = medium_image_tlv_value_offset(image, size, TYPE_SIGNATURE);
    CHECK_INT(size, value + SIGNATURE_ENTRY - 4u); /* the signature is the last entry */
    put_u16(&entry_of(value)[2], SIGNATURE_ENTRY - 5u);
    put_u16(&image[TLV_INFO + 2u], get_u16(&image[TLV_INFO + 2u]) - 1u);
    expect_fail_closed(image, size - 1u, CRUX_UPDATE_ERR_SIGNATURE);

    CASE("A signature entry of an unknown type counts as no signature");
    size = fresh_image();
    value = medium_image_tlv_value_offset(image, size, TYPE_SIGNATURE);
    put_u16(entry_of(value), TYPE_SIGNATURE + 1u);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_SIGNATURE);

    CASE("Two signature entries are refused (format)");
    size = fresh_image();
    size = append_copy_of_entry(size, TYPE_SIGNATURE);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_FORMAT);

    CASE("Two SHA-256 entries are refused (format)");
    size = fresh_image();
    size = append_copy_of_entry(size, TYPE_SHA256);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_FORMAT);

    CASE("A SHA-256 entry of an unknown type counts as no digest (hash)");
    size = fresh_image();
    value = medium_image_tlv_value_offset(image, size, TYPE_SHA256);
    put_u16(entry_of(value), TYPE_SHA256 + 1u);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_HASH);
}

static void truncated_and_malformed(void)
{
    static char name[96];
    size_t size;

    CASE("Truncated image: every length shorter than the image is refused, nothing written");
    size = fresh_image();
    for (size_t length = 0; length < size; length++) {
        (void)snprintf(name, sizeof(name), "Truncated image: %zu of %zu bytes", length, size);
        CASE(name);
        expect_fail_closed(image, length,
                           length < 32u ? CRUX_UPDATE_ERR_FORMAT : CRUX_UPDATE_ERR_LENGTH);
    }
    expect_old_image_after_reset();
    expect_valid_image_accepted();

    CASE("A blank (erased) header is refused (format)");
    size = fresh_image();
    memset(image, 0xFF, MEDIUM_HEADER_SIZE);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_FORMAT);

    CASE("An all-zero header is refused (format)");
    size = fresh_image();
    memset(image, 0x00, MEDIUM_HEADER_SIZE);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_FORMAT);

    CASE("A header size below the header fields is refused, even when it matches the config");
    medium_init();
    {
        const crux_update_config_t config = {16, MEDIUM_LOAD_ADDRESS};
        CHECK_INT(CRUX_UPDATE_OK, crux_update_start(&config));
    }
    size = build_image(image, 1, 1, 0);
    put_u16(&image[8], 16);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_FORMAT);

    CASE("A header size that is not a whole number of write blocks is refused");
    medium_init();
    medium_set_write_block(8);
    {
        const crux_update_config_t config = {MEDIUM_HEADER_SIZE + 4u, MEDIUM_LOAD_ADDRESS};
        CHECK_INT(CRUX_UPDATE_OK, crux_update_start(&config));
    }
    size = build_image(image, 1, 1, 0);
    put_u16(&image[8], MEDIUM_HEADER_SIZE + 4u);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_FORMAT);

    CASE("A metadata area larger than the agent copies is refused (format)");
    size = fresh_image();
    put_u16(&image[TLV_INFO + 2u], 0xFFFFu);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_FORMAT);

    CASE("A metadata area smaller than its own information header is refused (format)");
    size = fresh_image();
    put_u16(&image[TLV_INFO + 2u], 2u);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_FORMAT);

    CASE("A metadata entry whose length runs past the area is refused (format)");
    size = fresh_image();
    put_u16(&image[TLV_INFO + 6u], 0x0FFFu); /* the first entry, the key hash */
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_FORMAT);

#if SIZE_MAX > UINT32_MAX
    CASE("A source larger than 4 GiB is refused before it is read (length)");
    size = fresh_image();
    {
        medium_source_t state;
        crux_update_source_t source = medium_source(&state, image, size);
        source.size = (size_t)UINT32_MAX + 1u;
        expect_fail_closed_source(&source, CRUX_UPDATE_ERR_LENGTH);
        CHECK_INT(0, state.reads);
    }
#endif
}

static void wrong_slot_geometry(void)
{
    size_t size;

    CASE("Wrong slot size: a slot port that reports no geometry refuses before any write");
    size = fresh_image();
    medium_fail_slot_geometry(true);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_WRITE);
    medium_fail_slot_geometry(false);
    expect_valid_image_accepted();

    CASE("Wrong slot size: a slot of zero bytes is refused");
    size = fresh_image();
    medium_set_reported_geometry(0, MEDIUM_SECTOR_SIZE, 0);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_WRITE);

    CASE("Wrong slot size: a sector size of zero is refused");
    size = fresh_image();
    medium_set_reported_geometry(MEDIUM_SLOT_SIZE, 0, MEDIUM_TRAILER_SIZE);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_WRITE);

    CASE("Wrong slot size: a slot that is not a whole number of sectors is refused");
    size = fresh_image();
    medium_set_reported_geometry(MEDIUM_SLOT_SIZE + 100u, MEDIUM_SECTOR_SIZE, MEDIUM_TRAILER_SIZE);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_WRITE);

    CASE("Wrong slot size: a trailer as large as the slot is refused");
    size = fresh_image();
    medium_set_reported_geometry(MEDIUM_SLOT_SIZE, MEDIUM_SECTOR_SIZE, MEDIUM_SLOT_SIZE);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_WRITE);

    CASE("Wrong slot size: a trailer larger than the slot is refused");
    size = fresh_image();
    medium_set_reported_geometry(MEDIUM_SLOT_SIZE, MEDIUM_SECTOR_SIZE, MEDIUM_SLOT_SIZE * 2u);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_WRITE);

    CASE("Wrong slot size: a sector that is not a whole number of write blocks is refused");
    size = fresh_image();
    medium_set_write_block(256);
    medium_set_reported_geometry(384u * 40u, 384u, 384u);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_WRITE);

    CASE("Wrong slot size: a slot of four sectors cannot hold the image (too large)");
    size = fresh_image();
    medium_set_reported_geometry(4u * MEDIUM_SECTOR_SIZE, MEDIUM_SECTOR_SIZE, MEDIUM_TRAILER_SIZE);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_TOO_LARGE);
    expect_old_image_after_reset();

    CASE("Wrong slot size: room for the image less one byte before the trailer is refused");
    size = fresh_image();
    medium_set_reported_geometry(MEDIUM_SLOT_SIZE, MEDIUM_SECTOR_SIZE,
                                 (uint32_t)((size_t)MEDIUM_SLOT_SIZE - (size - 1u)));
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_TOO_LARGE);

    CASE("Slot size boundary: room for exactly the image is accepted (the control)");
    size = fresh_image();
    medium_set_reported_geometry(MEDIUM_SLOT_SIZE, MEDIUM_SECTOR_SIZE,
                                 (uint32_t)((size_t)MEDIUM_SLOT_SIZE - size));
    {
        medium_source_t state;
        crux_update_source_t source = medium_source(&state, image, size);
        CHECK_INT(CRUX_UPDATE_OK, crux_update_begin(&source));
    }
}

/* A refusal from a state other than IDLE leaves that state, its outcome and the record alone. */
static void refusals_from_other_states(void)
{
    size_t size;

    CASE("A refusal in FAILED keeps FAILED, the reason of the refusal, and no record");
    size = fresh_image();
    medium_record_fail_next_store(true);
    {
        medium_source_t state;
        crux_update_source_t source = medium_source(&state, image, size);
        CHECK_INT(CRUX_UPDATE_ERR_RECORD, crux_update_begin(&source));
    }
    CHECK_INT(CRUX_UPDATE_STATE_FAILED, state_now());
    medium_image_sign_with_untrusted_key(image, size);
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_SIGNATURE);
    expect_valid_image_accepted();

    CASE("A refusal in OUTCOME keeps OUTCOME, its outcome, and the record as it was");
    size = fresh_image();
    medium_cut_at(1, MEDIUM_CUT_LANDS); /* the record store lands, then the power goes (PC2) */
    {
        medium_source_t state;
        crux_update_source_t source = medium_source(&state, image, size);
        (void)crux_update_begin(&source);
    }
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_STATE_OUTCOME, state_now());
    CHECK_INT(CRUX_IMAGE_OUTCOME_NOT_BOOTED, status_now().outcome);
    image[MEDIUM_HEADER_SIZE + 3u] ^= 0x01u;
    expect_fail_closed(image, size, CRUX_UPDATE_ERR_HASH);
    CHECK_INT(CRUX_IMAGE_OUTCOME_NOT_BOOTED, status_now().outcome);
    expect_valid_image_accepted();
}

int main(void)
{
    tampered_images();
    wrong_signatures();
    truncated_and_malformed();
    wrong_slot_geometry();
    refusals_from_other_states();
    return harness_finish("update_agent_negative");
}
