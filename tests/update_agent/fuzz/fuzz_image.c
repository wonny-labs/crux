/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Fuzz target of the update agent's image parser. The input is a candidate image, which comes from
 * outside the device and is untrusted: its header, its protected and unprotected metadata areas
 * (16-bit type, 16-bit length, value) and the lookups of the SHA-256, signature and security
 * counter entries. The target runs over the Host test composition (medium.h), so the parser is
 * reached through crux_update_begin() as in a product, and the fake digest and signature stand in
 * for SHA-256 and ECDSA.
 *
 * Each input runs twice: as it is, and resealed (the SHA-256 and signature entries written again
 * for the bytes they cover, where the harness finds them), so that a mutated image also reaches the
 * checks after G6 and G7 and the staging path. Fixing a checksum in the target is a common way to
 * let a fuzzer past it (libFuzzer documentation, "Fuzzer-friendly build mode", read).
 *
 * Properties, each aborting on failure (FUZZ_REQUIRE):
 * - no read or write outside a buffer, and no undefined behaviour (the sanitizers of a libFuzzer
 *   build; the replay build has none);
 * - update_image_tlv_find() returns what a separate reference walk of the same area returns, on the
 *   whole input, on its unprotected area and on its protected area;
 * - the DER conversion of the signature entry accepts only the minimal encoding of non-zero r, s;
 * - crux_update_begin() returns success or a refusal of TR6, never another failure, over a source
 *   and a medium that do not fail;
 * - a refusal performs no medium operation, writes no record, leaves the staging slot blank and the
 *   state IDLE, and reports itself as the last result;
 * - an accepted image is well formed by the reference walk: header magic, header size and load
 *   address of the composition, metadata that ends exactly at the end of the source, one SHA-256
 *   entry equal to the digest of the bytes it covers, one signature entry, and with the security
 *   counter check one 4-byte counter entry in the protected area; and the staging slot holds it.
 */
#include "fuzz_support.h"
#include "medium.h"
#include "update_agent_image.h"
#include "update_agent_port.h"

#include <crux/update_agent.h>

#include <string.h>

#define FAKE_SIGNATURE_SIZE 64u
#define COUNTER_VALUE_SIZE 4u
#define STORED_MINIMUM 1u /* the counter store that medium_init() leaves */

static const uint16_t lookup_types[] = {UPDATE_IMAGE_TLV_SHA256, UPDATE_IMAGE_TLV_ECDSA_SIG,
                                        UPDATE_IMAGE_TLV_SEC_CNT};

static uint16_t le16(const uint8_t *bytes)
{
    return (uint16_t)((unsigned)bytes[0] | ((unsigned)bytes[1] << 8));
}

static uint32_t le32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) |
           ((uint32_t)bytes[3] << 24);
}

/* ---- the reference: the layout and the entries, read without the core ---- */

typedef struct {
    size_t protected_start;
    size_t protected_size;
    size_t tlv_start; /* the unprotected area's information header */
} layout_t;

/* The areas' offsets from the header, when the unprotected information header is in the input. */
static bool layout_read(const uint8_t *image, size_t size, layout_t *layout)
{
    if (size < UPDATE_IMAGE_HEADER_FIELDS_SIZE) {
        return false;
    }
    const uint64_t protected_start = (uint64_t)le16(&image[8]) + le32(&image[12]);
    const uint64_t tlv_start = protected_start + le16(&image[10]);
    if (tlv_start + UPDATE_IMAGE_TLV_INFO_SIZE > size) {
        return false;
    }
    layout->protected_start = (size_t)protected_start;
    layout->protected_size = le16(&image[10]);
    layout->tlv_start = (size_t)tlv_start;
    return true;
}

/* The bytes of the unprotected area that the input holds: its declared total, cut at the end. */
static size_t tlv_area_size(const uint8_t *image, size_t size, const layout_t *layout)
{
    const size_t total = le16(&image[layout->tlv_start + 2u]);
    const size_t available = size - layout->tlv_start;
    return total < available ? total : available;
}

typedef struct {
    size_t count;
    size_t value_at; /* the last entry's value, from the start of the area */
    uint16_t length;
} entries_t;

/*
 * Walks the entries of an area after its information header and counts those of @p type. False
 * when the entries do not fill the area exactly.
 */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a size and an entry type, distinct roles
static bool entries_find(const uint8_t *area, size_t size, uint16_t type, entries_t *found)
{
    memset(found, 0, sizeof(*found));
    size_t at = UPDATE_IMAGE_TLV_INFO_SIZE;
    while (at < size) {
        if (size - at < UPDATE_IMAGE_TLV_ENTRY_HEADER_SIZE) {
            return false;
        }
        const uint16_t entry_type = le16(&area[at]);
        const uint16_t entry_length = le16(&area[at + 2u]);
        at += UPDATE_IMAGE_TLV_ENTRY_HEADER_SIZE;
        if (size - at < entry_length) {
            return false;
        }
        if (entry_type == type) {
            found->count++;
            found->value_at = at;
            found->length = entry_length;
        }
        at += entry_length;
    }
    return true;
}

/* ---- the parser's lookups against the reference ---- */

static void check_lookup(const uint8_t *area, size_t size, uint16_t type)
{
    if (size < UPDATE_IMAGE_TLV_INFO_SIZE) {
        return; /* the lookup's contract: the area holds an information header */
    }
    const uint8_t *value = NULL;
    uint16_t length = 0;
    const int found = update_image_tlv_find(area, size, type, &value, &length);
    entries_t reference;
    const bool whole = entries_find(area, size, type, &reference);
    if (!whole || reference.count > 1u) {
        FUZZ_REQUIRE(found == -1);
        return;
    }
    FUZZ_REQUIRE(found == (int)reference.count);
    if (found == 1) {
        FUZZ_REQUIRE(value == &area[reference.value_at]);
        FUZZ_REQUIRE(length == reference.length);
    }
}

static void check_area(const uint8_t *area, size_t size)
{
    for (size_t i = 0; i < sizeof(lookup_types) / sizeof(lookup_types[0]); i++) {
        check_lookup(area, size, lookup_types[i]);
    }
}

static void check_lookups(const uint8_t *data, size_t size)
{
    check_area(data, size);
    layout_t layout;
    if (!layout_read(data, size, &layout)) {
        return;
    }
    const uint8_t *tlv = &data[layout.tlv_start];
    const size_t tlv_size = tlv_area_size(data, size, &layout);
    check_area(tlv, tlv_size);
    check_area(&data[layout.protected_start], layout.protected_size);

    const uint8_t *value = NULL;
    uint16_t length = 0;
    if (tlv_size >= UPDATE_IMAGE_TLV_INFO_SIZE &&
        update_image_tlv_find(tlv, tlv_size, UPDATE_IMAGE_TLV_ECDSA_SIG, &value, &length) == 1) {
        fuzz_check_signature(value, length); /* what the verify provider over PSA Crypto does */
    }
}

/* ---- the whole check path ---- */

static void fake_digest(const uint8_t *image, size_t length,
                        uint8_t digest[CRUX_UPDATE_DIGEST_SIZE])
{
    FUZZ_REQUIRE(crux_update_port_hash_begin(CRUX_UPDATE_HASH_COPY));
    FUZZ_REQUIRE(crux_update_port_hash_update(CRUX_UPDATE_HASH_COPY, image, length));
    FUZZ_REQUIRE(crux_update_port_hash_finish(CRUX_UPDATE_HASH_COPY, digest));
}

static bool is_refusal(crux_update_result_t result)
{
    switch (result) {
    case CRUX_UPDATE_ERR_FORMAT:
    case CRUX_UPDATE_ERR_LOAD_ADDRESS:
    case CRUX_UPDATE_ERR_LENGTH:
    case CRUX_UPDATE_ERR_TOO_LARGE:
    case CRUX_UPDATE_ERR_NOT_NEWER:
    case CRUX_UPDATE_ERR_HASH:
    case CRUX_UPDATE_ERR_SIGNATURE:
    case CRUX_UPDATE_ERR_COUNTER:
        return true;
    default:
        return false;
    }
}

static crux_update_status_t status_now(void)
{
    crux_update_status_t status;
    memset(&status, 0, sizeof(status));
    FUZZ_REQUIRE(crux_update_status_get(&status) == CRUX_UPDATE_OK);
    return status;
}

static void check_refused(crux_update_result_t result)
{
    FUZZ_REQUIRE(medium_op_count() == 0);
    FUZZ_REQUIRE(!medium_record_get(NULL));
    FUZZ_REQUIRE(medium_slot_blank(1));
    const crux_update_status_t status = status_now();
    FUZZ_REQUIRE(status.state == CRUX_UPDATE_STATE_IDLE);
    FUZZ_REQUIRE(status.last_result == result);
}

static void check_accepted(const uint8_t *image, size_t size)
{
    layout_t layout;
    FUZZ_REQUIRE(layout_read(image, size, &layout));
    FUZZ_REQUIRE(le32(&image[0]) == UPDATE_IMAGE_MAGIC);
    FUZZ_REQUIRE(le32(&image[4]) == medium_config.load_address);
    FUZZ_REQUIRE(le16(&image[8]) == medium_config.header_size);
    FUZZ_REQUIRE((le32(&image[16]) & UPDATE_IMAGE_FLAG_RAM_LOAD) != 0);
    FUZZ_REQUIRE(size <= MEDIUM_SLOT_SIZE - MEDIUM_TRAILER_SIZE); /* write block 1 */

    const uint8_t *tlv = &image[layout.tlv_start];
    FUZZ_REQUIRE(le16(tlv) == UPDATE_IMAGE_TLV_INFO_MAGIC);
    FUZZ_REQUIRE(layout.tlv_start + le16(&tlv[2]) == size);
    const size_t tlv_size = size - layout.tlv_start;
    entries_t entry;
    uint8_t digest[CRUX_UPDATE_DIGEST_SIZE];
    fake_digest(image, layout.tlv_start, digest);
    FUZZ_REQUIRE(entries_find(tlv, tlv_size, UPDATE_IMAGE_TLV_SHA256, &entry));
    FUZZ_REQUIRE(entry.count == 1u && entry.length == CRUX_UPDATE_DIGEST_SIZE);
    FUZZ_REQUIRE(memcmp(&tlv[entry.value_at], digest, sizeof(digest)) == 0);
    FUZZ_REQUIRE(entries_find(tlv, tlv_size, UPDATE_IMAGE_TLV_ECDSA_SIG, &entry));
    FUZZ_REQUIRE(entry.count == 1u && entry.length == FAKE_SIGNATURE_SIZE);

    const uint8_t *protected_area = &image[layout.protected_start];
    if (layout.protected_size != 0) {
        FUZZ_REQUIRE(le16(protected_area) == UPDATE_IMAGE_TLV_PROT_INFO_MAGIC);
        FUZZ_REQUIRE(le16(&protected_area[2]) == layout.protected_size);
    }
#if defined(CRUX_UPDATE_AGENT_COUNTER)
    FUZZ_REQUIRE(layout.protected_size != 0);
    FUZZ_REQUIRE(
        entries_find(protected_area, layout.protected_size, UPDATE_IMAGE_TLV_SEC_CNT, &entry));
    FUZZ_REQUIRE(entry.count == 1u && entry.length == COUNTER_VALUE_SIZE);
    FUZZ_REQUIRE(le32(&protected_area[entry.value_at]) >= STORED_MINIMUM);
#endif

    FUZZ_REQUIRE(status_now().state == CRUX_UPDATE_STATE_WAITING_RESET);
    FUZZ_REQUIRE(memcmp(medium_slot_bytes(1), image, size) == 0);
}

static void run_begin(const uint8_t *image, size_t size)
{
    medium_init();
    FUZZ_REQUIRE(crux_update_start(&medium_config) == CRUX_UPDATE_OK);
    medium_source_t state;
    const crux_update_source_t source = medium_source(&state, image, size);
    const crux_update_result_t result = crux_update_begin(&source);
    if (result == CRUX_UPDATE_OK) {
        check_accepted(image, size);
        return;
    }
    FUZZ_REQUIRE(is_refusal(result));
    check_refused(result);
}

/*
 * Writes the SHA-256 entries of 32 bytes and the signature entries of 64 bytes again, for the
 * bytes before the unprotected area. The fake signature is the digest, then its complement
 * (fake_signature() in medium.c, with the trusted fake key). True when it wrote an entry.
 */
static bool reseal(uint8_t *image, size_t size)
{
    layout_t layout;
    if (!layout_read(image, size, &layout)) {
        return false;
    }
    uint8_t digest[CRUX_UPDATE_DIGEST_SIZE];
    fake_digest(image, layout.tlv_start, digest);
    const size_t end = layout.tlv_start + tlv_area_size(image, size, &layout);
    bool written = false;
    size_t at = layout.tlv_start + UPDATE_IMAGE_TLV_INFO_SIZE;
    while (at <= end && end - at >= UPDATE_IMAGE_TLV_ENTRY_HEADER_SIZE) {
        const uint16_t type = le16(&image[at]);
        const uint16_t length = le16(&image[at + 2u]);
        at += UPDATE_IMAGE_TLV_ENTRY_HEADER_SIZE;
        if (end - at < length) {
            break;
        }
        if (type == UPDATE_IMAGE_TLV_SHA256 && length == CRUX_UPDATE_DIGEST_SIZE) {
            memcpy(&image[at], digest, sizeof(digest));
            written = true;
        } else if (type == UPDATE_IMAGE_TLV_ECDSA_SIG && length == FAKE_SIGNATURE_SIZE) {
            for (size_t i = 0; i < CRUX_UPDATE_DIGEST_SIZE; i++) {
                image[at + i] = digest[i];
                image[at + CRUX_UPDATE_DIGEST_SIZE + i] = (uint8_t)~digest[i];
            }
            written = true;
        }
        at += length;
    }
    return written;
}

static uint8_t resealed[MEDIUM_IMAGE_MAX];

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    check_lookups(data, size);
    run_begin(data, size);
    if (size == 0 || size > sizeof(resealed)) {
        return 0;
    }
    memcpy(resealed, data, size);
    if (reseal(resealed, size) && memcmp(resealed, data, size) != 0) {
        run_begin(resealed, size);
    }
    return 0;
}
