/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The two-copy security counter store (src/update_agent_counter_store.h) over a fake medium that
 * can fail a read, a write or an erase, and can cut the power at any write or erase: the operation
 * then lands whole, lands torn, garbles its whole page, or is lost, and every later operation fails
 * until the next simulated boot. The fake models what the store relies on and nothing more: it is
 * not an eMMC device, and a pass shows nothing about how a real part tears a write.
 */
#include "harness.h"

#include "update_agent_counter_store.h"
#include "update_agent_record_codec.h"

#include <stdio.h>
#include <string.h>

#define MEDIUM_MAX (8u * 4096u)

typedef enum {
    CUT_LAND = 0,   /* the operation completes, but its caller sees a failure */
    CUT_TEAR = 1,   /* the first part of the range is written, the rest keeps its bytes */
    CUT_GARBLE = 2, /* the range reads as neither old nor new bytes */
    CUT_PAGE = 3,   /* the whole page of the operation reads as garbage (a native-unit tear) */
    CUT_LOST = 4,   /* nothing is written */
    CUT_MODES = 5
} cut_mode_t;

static const char *const cut_names[CUT_MODES] = {"land", "tear", "garble", "page", "lost"};

static struct {
    uint8_t bytes[MEDIUM_MAX];
    uint32_t size;
    uint32_t page;
    uint32_t write_block;
    uint32_t native_unit;
    uint8_t erase_value; /* what an erase writes */
    unsigned ops;        /* writes and erases since the last boot */
    int cut_at;          /* the operation index that the cut hits, or -1 */
    cut_mode_t mode;
    uint32_t tear_bytes;   /* the bytes a CUT_TEAR writes, or UINT32_MAX for half the range */
    uint32_t op_length[8]; /* the length of each of the first operations since the last boot */
    bool off;
    int read_fail_page; /* reads that touch this page fail, or -1 */
    bool write_fail;
    bool erase_fail;
    bool write_wrong; /* a write reports success but stores other bytes */
    unsigned writes;
    unsigned erases;
    uint32_t garble_seed;
} fake;

static uint8_t garble_byte(void)
{
    fake.garble_seed = fake.garble_seed * 1103515245u + 12345u;
    uint8_t b = (uint8_t)(fake.garble_seed >> 16);
    return b == 0x00 || b == 0xFF ? 0x5A : b;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): geometry, then contents, in that order
static void fake_setup(uint32_t pages, uint32_t page, uint32_t write_block, uint8_t fill,
                       uint8_t erase_value)
{
    memset(&fake, 0, sizeof(fake));
    fake.size = pages * page;
    fake.page = page;
    fake.write_block = write_block;
    fake.native_unit = page;
    fake.erase_value = erase_value;
    fake.cut_at = -1;
    fake.tear_bytes = UINT32_MAX;
    fake.read_fail_page = -1;
    fake.garble_seed = 7u;
    memset(fake.bytes, fill, fake.size);
}

/* A new boot: the power is back, nothing is armed, and the medium keeps its bytes. */
static void fake_boot(void)
{
    fake.off = false;
    fake.cut_at = -1;
    fake.ops = 0;
    fake.read_fail_page = -1;
    fake.write_fail = false;
    fake.erase_fail = false;
    fake.write_wrong = false;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): offset then length, as the medium
static bool in_range(uint32_t offset, uint32_t length)
{
    return offset <= fake.size && length <= fake.size - offset;
}

static bool fake_read(void *context, uint32_t offset, void *data, uint32_t length)
{
    (void)context;
    if (fake.off || !in_range(offset, length) || offset % fake.write_block != 0 ||
        length % fake.write_block != 0) {
        return false;
    }
    if (fake.read_fail_page >= 0) {
        uint32_t first = offset / fake.page;
        uint32_t last = (offset + length - 1u) / fake.page;
        if ((uint32_t)fake.read_fail_page >= first && (uint32_t)fake.read_fail_page <= last) {
            return false;
        }
    }
    memcpy(data, &fake.bytes[offset], length);
    return true;
}

/* Applies one write (data) or erase (data NULL), with the cut if it hits this operation. */
static bool apply(uint32_t offset, const uint8_t *data, uint32_t length)
{
    if (fake.off) {
        return false;
    }
    unsigned index = fake.ops++;
    if (index < sizeof(fake.op_length) / sizeof(fake.op_length[0])) {
        fake.op_length[index] = length;
    }
    if (fake.cut_at < 0 || index != (unsigned)fake.cut_at) {
        for (uint32_t i = 0; i < length; i++) {
            fake.bytes[offset + i] = data != NULL ? data[i] : fake.erase_value;
        }
        return true;
    }
    fake.off = true;
    switch (fake.mode) {
    case CUT_LAND:
        for (uint32_t i = 0; i < length; i++) {
            fake.bytes[offset + i] = data != NULL ? data[i] : fake.erase_value;
        }
        break;
    case CUT_TEAR: {
        uint32_t written = fake.tear_bytes == UINT32_MAX ? length / 2u
                           : fake.tear_bytes < length    ? fake.tear_bytes
                                                         : length;
        for (uint32_t i = 0; i < written; i++) {
            fake.bytes[offset + i] = data != NULL ? data[i] : fake.erase_value;
        }
        break;
    }
    case CUT_GARBLE:
        for (uint32_t i = 0; i < length; i++) {
            fake.bytes[offset + i] = garble_byte();
        }
        break;
    case CUT_PAGE: {
        uint32_t start = offset - offset % fake.page;
        for (uint32_t i = 0; i < fake.page; i++) {
            fake.bytes[start + i] = garble_byte();
        }
        break;
    }
    default:
        break;
    }
    return false;
}

static bool fake_write(void *context, uint32_t offset, const void *data, uint32_t length)
{
    (void)context;
    fake.writes++;
    if (!in_range(offset, length) || offset % fake.write_block != 0 ||
        length % fake.write_block != 0 || length == 0) {
        return false;
    }
    if (fake.write_fail) {
        return false;
    }
    if (fake.write_wrong) {
        uint8_t other[UPDATE_COUNTER_AREA_MAX];
        if (length > sizeof(other)) {
            return false;
        }
        memcpy(other, data, length);
        other[length - 1u] ^= 0x01u;
        return apply(offset, other, length);
    }
    return apply(offset, data, length);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): update_counter_medium_t fixes it
static bool fake_erase(void *context, uint32_t offset, uint32_t length)
{
    (void)context;
    fake.erases++;
    if (!in_range(offset, length) || offset % fake.page != 0 || length % fake.page != 0 ||
        length == 0) {
        return false;
    }
    if (fake.erase_fail) {
        return false;
    }
    return apply(offset, NULL, length);
}

static update_counter_medium_t medium(void)
{
    update_counter_medium_t m = {
        .context = NULL,
        .read = fake_read,
        .write = fake_write,
        .erase = fake_erase,
        .size = fake.size,
        .page_size = fake.page,
        .write_block = fake.write_block,
        .native_unit = fake.native_unit,
    };
    return m;
}

static uint32_t area_bytes(void)
{
    uint32_t n = (UPDATE_COUNTER_RECORD_SIZE + fake.write_block - 1u) / fake.write_block;
    return n * fake.write_block;
}

/* Puts a record, or a pattern, straight into a slot of the fake, as a test fixture. */
typedef enum {
    SLOT_VALID,
    SLOT_ERASED_FF,
    SLOT_ERASED_00,
    SLOT_DAMAGED,
    SLOT_FOREIGN /* a valid record written for the other slot */
} slot_fixture_t;

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): copy, then slot, as in the record
static uint32_t slot_offset(uint32_t copy, uint32_t slot)
{
    update_counter_medium_t m = medium();
    uint32_t offset = 0;
    if (!update_counter_slot_offset(&m, copy, slot, &offset)) {
        return UINT32_MAX;
    }
    return offset;
}

/* The bytes of a slot, or a scratch area of erased bytes when the geometry has no such slot, so a
 * failing layout fails the checks and never reads outside the fake. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): copy, then slot, as in the record
static uint8_t *slot_bytes(uint32_t copy, uint32_t slot)
{
    static uint8_t outside[4096];
    uint32_t offset = slot_offset(copy, slot);
    if (offset == UINT32_MAX || offset > fake.size || fake.size - offset < fake.page) {
        CHECK(!"the slot lies inside the area");
        memset(outside, 0xFF, sizeof(outside));
        return outside;
    }
    return &fake.bytes[offset];
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): fields in record order
static void put_slot(uint32_t copy, uint32_t slot, slot_fixture_t kind, uint32_t sequence,
                     uint32_t counter)
{
    uint8_t *area = slot_bytes(copy, slot);
    memset(area, kind == SLOT_ERASED_00 ? 0x00 : 0xFF, fake.page);
    if (kind == SLOT_VALID || kind == SLOT_DAMAGED || kind == SLOT_FOREIGN) {
        memset(area, 0, area_bytes());
        update_counter_record_encode(copy, kind == SLOT_FOREIGN ? 1u - slot : slot, sequence,
                                     counter, area);
        if (kind == SLOT_DAMAGED) {
            area[13] ^= 0x10u;
        }
    }
}

static crux_update_port_counter_result_t load(uint32_t copy, uint32_t *value)
{
    update_counter_medium_t m = medium();
    *value = 0xDEADBEEFu;
    return update_counter_store_load(&m, copy, value);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the port fixes copy, then value
static bool store(uint32_t copy, uint32_t value)
{
    update_counter_medium_t m = medium();
    return update_counter_store_store(&m, copy, value);
}

/* ---------------------------------------------------------------------------------------------- */

static void record_encoding(void)
{
    CASE("record: encode then decode returns the sequence and the counter");
    uint8_t bytes[UPDATE_COUNTER_RECORD_SIZE];
    update_counter_record_encode(1, 0, 0x01020304u, 0xA1B2C3D4u, bytes);
    uint32_t sequence = 0;
    uint32_t counter = 0;
    CHECK(update_counter_record_decode(bytes, 1, 0, &sequence, &counter));
    CHECK_INT(0x01020304u, sequence);
    CHECK_INT(0xA1B2C3D4u, counter);

    CASE("record: the layout is magic, format, copy, slot, reserved, sequence, counter, CRC-32");
    CHECK_INT(0x43, bytes[0]);
    CHECK_INT(0x4E, bytes[1]);
    CHECK_INT(0x54, bytes[2]);
    CHECK_INT(0x52, bytes[3]);
    CHECK_INT(UPDATE_COUNTER_RECORD_FORMAT, bytes[4]);
    CHECK_INT(1, bytes[5]);
    CHECK_INT(0, bytes[6]);
    CHECK_INT(0, bytes[7]);
    CHECK_INT(0x04, bytes[8]);
    CHECK_INT(0xD4, bytes[12]);
    uint32_t crc = (uint32_t)bytes[16] | ((uint32_t)bytes[17] << 8) | ((uint32_t)bytes[18] << 16) |
                   ((uint32_t)bytes[19] << 24);
    CHECK_INT(update_record_crc32(bytes, 16), crc);

    CASE("record: a record written for another copy or slot is refused");
    CHECK(!update_counter_record_decode(bytes, 0, 0, &sequence, &counter));
    CHECK(!update_counter_record_decode(bytes, 1, 1, &sequence, &counter));

    CASE("record: every single-bit flip is refused, and a refusal changes nothing");
    bool all_refused = true;
    for (unsigned bit = 0; bit < UPDATE_COUNTER_RECORD_SIZE * 8u; bit++) {
        uint8_t flipped[UPDATE_COUNTER_RECORD_SIZE];
        memcpy(flipped, bytes, sizeof(flipped));
        flipped[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));
        uint32_t s = 77;
        uint32_t c = 88;
        if (update_counter_record_decode(flipped, 1, 0, &s, &c) || s != 77 || c != 88) {
            all_refused = false;
        }
    }
    CHECK(all_refused);

    CASE("record: a wrong format or reserved byte is refused even with a matching CRC");
    uint8_t bad[UPDATE_COUNTER_RECORD_SIZE];
    memcpy(bad, bytes, sizeof(bad));
    bad[4] = 2;
    uint32_t c2 = update_record_crc32(bad, 16);
    bad[16] = (uint8_t)c2;
    bad[17] = (uint8_t)(c2 >> 8);
    bad[18] = (uint8_t)(c2 >> 16);
    bad[19] = (uint8_t)(c2 >> 24);
    CHECK(!update_counter_record_decode(bad, 1, 0, &sequence, &counter));
    memcpy(bad, bytes, sizeof(bad));
    bad[7] = 1;
    c2 = update_record_crc32(bad, 16);
    bad[16] = (uint8_t)c2;
    bad[17] = (uint8_t)(c2 >> 8);
    bad[18] = (uint8_t)(c2 >> 16);
    bad[19] = (uint8_t)(c2 >> 24);
    CHECK(!update_counter_record_decode(bad, 1, 0, &sequence, &counter));

    CASE("record: neither erased pattern decodes");
    uint8_t ff[UPDATE_COUNTER_RECORD_SIZE];
    uint8_t zero[UPDATE_COUNTER_RECORD_SIZE];
    memset(ff, 0xFF, sizeof(ff));
    memset(zero, 0x00, sizeof(zero));
    CHECK(!update_counter_record_decode(ff, 0, 0, &sequence, &counter));
    CHECK(!update_counter_record_decode(zero, 0, 0, &sequence, &counter));
}

static void geometry(void)
{
    CASE("geometry: copy 0 in the first two pages, copy 1 in the last two");
    fake_setup(8, 4096, 512, 0xFF, 0xFF);
    CHECK_INT(0, slot_offset(0, 0));
    CHECK_INT(4096, slot_offset(0, 1));
    CHECK_INT(6u * 4096u, slot_offset(1, 0));
    CHECK_INT(7u * 4096u, slot_offset(1, 1));

    CASE("geometry: four pages is the smallest area");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    CHECK_INT(1024, slot_offset(1, 0));
    update_counter_medium_t m = medium();
    m.size = 3u * 512u;
    uint32_t offset = 0;
    CHECK(!update_counter_slot_offset(&m, 0, 0, &offset));

    CASE("geometry: a size that is not whole pages, a bad write block or a small page is refused");
    m = medium();
    m.size = 4u * 512u + 1u;
    CHECK(!update_counter_slot_offset(&m, 0, 0, &offset));
    m = medium();
    m.write_block = 0;
    CHECK(!update_counter_slot_offset(&m, 0, 0, &offset));
    m = medium();
    m.write_block = 1024;
    m.page_size = 4096;
    m.size = 4u * 4096u;
    CHECK(!update_counter_slot_offset(&m, 0, 0, &offset));
    m = medium();
    m.page_size = 16;
    m.write_block = 16;
    m.size = 4u * 16u;
    CHECK(!update_counter_slot_offset(&m, 0, 0, &offset));
    m = medium();
    m.page_size = 768;
    m.write_block = 512;
    m.size = 4u * 768u;
    CHECK(!update_counter_slot_offset(&m, 0, 0, &offset));
    m = medium();
    CHECK(!update_counter_slot_offset(&m, 2, 0, &offset));
    CHECK(!update_counter_slot_offset(&m, 0, 2, &offset));

    CASE("geometry: a page that is not a whole number of native units is refused");
    m = medium();
    m.native_unit = 0;
    CHECK(!update_counter_slot_offset(&m, 0, 0, &offset));
    m = medium();
    m.native_unit = 4096; /* a 512-byte page inside a 4 KiB native unit: slots would share it */
    CHECK(!update_counter_slot_offset(&m, 0, 0, &offset));
    m = medium();
    m.page_size = 6144;
    m.size = 4u * 6144u;
    m.native_unit = 4096;
    CHECK(!update_counter_slot_offset(&m, 0, 0, &offset));
    m = medium();
    m.page_size = 8192;
    m.size = 4u * 8192u;
    m.native_unit = 4096;
    CHECK(update_counter_slot_offset(&m, 1, 1, &offset));
    CHECK_INT(3u * 8192u, offset);

    CASE("geometry: a refused geometry loads as IO and stores nothing");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    m = medium();
    m.size = 3u * 512u;
    uint32_t value = 0;
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_IO, update_counter_store_load(&m, 0, &value));
    CHECK(!update_counter_store_store(&m, 0, 1));
    CHECK_INT(0, fake.writes + fake.erases);
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_IO, load(2, &value));
    CHECK(!store(2, 1));
}

static void fresh_media(void)
{
    static const uint8_t fills[] = {0xFF, 0x00};
    for (size_t i = 0; i < sizeof(fills); i++) {
        char name[96];
        snprintf(name, sizeof(name),
                 "fresh: an area that reads 0x%02X throughout is EMPTY in both "
                 "copies",
                 fills[i]);
        CASE(name);
        fake_setup(4, 4096, 512, fills[i], 0xFF);
        uint32_t value = 0;
        CHECK_INT(CRUX_UPDATE_PORT_COUNTER_EMPTY, load(0, &value));
        CHECK_INT(CRUX_UPDATE_PORT_COUNTER_EMPTY, load(1, &value));
        CHECK_INT(0, fake.writes + fake.erases);
    }

    CASE("fresh: a first store over a 0x00 medium reads back, and the other copy stays EMPTY");
    fake_setup(4, 4096, 512, 0x00, 0xFF);
    CHECK(store(0, 5));
    uint32_t value = 0;
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_OK, load(0, &value));
    CHECK_INT(5, value);
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_EMPTY, load(1, &value));
}

static void store_and_load(void)
{
    CASE("store: a stored value loads, and only the stored copy's pages change");
    fake_setup(6, 4096, 512, 0xFF, 0xFF);
    static uint8_t before[MEDIUM_MAX];
    memcpy(before, fake.bytes, fake.size);
    CHECK(store(1, 42));
    uint32_t value = 0;
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_OK, load(1, &value));
    CHECK_INT(42, value);
    const size_t untouched = (size_t)4u * 4096u; /* copy 0's pages and the gap */
    CHECK(memcmp(before, fake.bytes, untouched) == 0);
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_EMPTY, load(0, &value));

    CASE("store: a higher value and an equal value are accepted");
    CHECK(store(1, 43));
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_OK, load(1, &value));
    CHECK_INT(43, value);
    CHECK(store(1, 43));
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_OK, load(1, &value));
    CHECK_INT(43, value);

    CASE("store: a lower value is refused with no write or erase");
    fake.writes = 0;
    fake.erases = 0;
    CHECK(!store(1, 42));
    CHECK_INT(0, fake.writes + fake.erases);
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_OK, load(1, &value));
    CHECK_INT(43, value);

    CASE("store: successive stores alternate the slots and keep the previous record");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    CHECK(store(0, 1));
    uint32_t s0 = 0;
    uint32_t c0 = 0;
    CHECK(update_counter_record_decode(slot_bytes(0, 0), 0, 0, &s0, &c0));
    CHECK_INT(1, c0);
    CHECK(store(0, 2));
    uint32_t s1 = 0;
    uint32_t c1 = 0;
    CHECK(update_counter_record_decode(slot_bytes(0, 1), 0, 1, &s1, &c1));
    CHECK_INT(2, c1);
    CHECK_INT(s0 + 1u, s1);
    CHECK(update_counter_record_decode(slot_bytes(0, 0), 0, 0, &s0, &c0));
    CHECK_INT(1, c0); /* the previous record is still there */
    CHECK(store(0, 3));
    CHECK(update_counter_record_decode(slot_bytes(0, 0), 0, 0, &s0, &c0));
    CHECK_INT(3, c0);
    CHECK_INT(s1 + 1u, s0);

    CASE("store: the record area is padded with zero bytes to the write block");
    CHECK_INT(0, slot_bytes(0, 0)[UPDATE_COUNTER_RECORD_SIZE]);
    CHECK_INT(0, slot_bytes(0, 0)[511]);

    CASE("store: a write block of 1 and of 8 work the same");
    static const uint32_t blocks[] = {1, 8};
    for (size_t i = 0; i < 2; i++) {
        fake_setup(4, 64, blocks[i], 0xFF, 0xFF);
        CHECK(store(0, 9));
        CHECK(store(0, 10));
        CHECK_INT(CRUX_UPDATE_PORT_COUNTER_OK, load(0, &value));
        CHECK_INT(10, value);
    }
}

static void slot_combinations(void)
{
    /* Every pair of slot states of one copy, and the copy result. */
    struct {
        const char *name;
        slot_fixture_t a;
        uint32_t seq_a;
        uint32_t value_a;
        slot_fixture_t b;
        uint32_t seq_b;
        uint32_t value_b;
        crux_update_port_counter_result_t result;
        uint32_t value;
    } rows[] = {
        {"valid, valid same", SLOT_VALID, 1, 5, SLOT_VALID, 2, 5, CRUX_UPDATE_PORT_COUNTER_OK, 5},
        {"valid, valid newer higher", SLOT_VALID, 1, 5, SLOT_VALID, 2, 7,
         CRUX_UPDATE_PORT_COUNTER_OK, 7},
        {"valid newer higher, valid", SLOT_VALID, 9, 7, SLOT_VALID, 8, 5,
         CRUX_UPDATE_PORT_COUNTER_OK, 7},
        {"valid, valid newer lower: the higher wins", SLOT_VALID, 1, 7, SLOT_VALID, 2, 5,
         CRUX_UPDATE_PORT_COUNTER_OK, 7},
        {"valid, erased 0xFF", SLOT_VALID, 1, 5, SLOT_ERASED_FF, 0, 0, CRUX_UPDATE_PORT_COUNTER_OK,
         5},
        {"erased 0x00, valid", SLOT_ERASED_00, 0, 0, SLOT_VALID, 3, 6, CRUX_UPDATE_PORT_COUNTER_OK,
         6},
        {"valid, damaged", SLOT_VALID, 1, 5, SLOT_DAMAGED, 2, 9, CRUX_UPDATE_PORT_COUNTER_OK, 5},
        {"damaged, valid", SLOT_DAMAGED, 4, 9, SLOT_VALID, 3, 5, CRUX_UPDATE_PORT_COUNTER_OK, 5},
        {"erased 0xFF, erased 0xFF", SLOT_ERASED_FF, 0, 0, SLOT_ERASED_FF, 0, 0,
         CRUX_UPDATE_PORT_COUNTER_EMPTY, 0},
        {"erased 0x00, erased 0xFF", SLOT_ERASED_00, 0, 0, SLOT_ERASED_FF, 0, 0,
         CRUX_UPDATE_PORT_COUNTER_EMPTY, 0},
        {"erased 0x00, erased 0x00", SLOT_ERASED_00, 0, 0, SLOT_ERASED_00, 0, 0,
         CRUX_UPDATE_PORT_COUNTER_EMPTY, 0},
        {"damaged, erased", SLOT_DAMAGED, 1, 5, SLOT_ERASED_FF, 0, 0,
         CRUX_UPDATE_PORT_COUNTER_CORRUPT, 0},
        {"erased, damaged", SLOT_ERASED_00, 0, 0, SLOT_DAMAGED, 1, 5,
         CRUX_UPDATE_PORT_COUNTER_CORRUPT, 0},
        {"damaged, damaged", SLOT_DAMAGED, 1, 5, SLOT_DAMAGED, 2, 6,
         CRUX_UPDATE_PORT_COUNTER_CORRUPT, 0},
        {"foreign, erased: a record of the other slot is damage", SLOT_FOREIGN, 1, 5,
         SLOT_ERASED_FF, 0, 0, CRUX_UPDATE_PORT_COUNTER_CORRUPT, 0},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        for (uint32_t copy = 0; copy < 2; copy++) {
            char name[160];
            snprintf(name, sizeof(name), "slots: %s (copy %u)", rows[i].name, (unsigned)copy);
            CASE(name);
            fake_setup(4, 512, 512, 0xFF, 0xFF);
            put_slot(copy, 0, rows[i].a, rows[i].seq_a, rows[i].value_a);
            put_slot(copy, 1, rows[i].b, rows[i].seq_b, rows[i].value_b);
            uint32_t value = 0;
            crux_update_port_counter_result_t result = load(copy, &value);
            CHECK_INT(rows[i].result, result);
            if (rows[i].result == CRUX_UPDATE_PORT_COUNTER_OK) {
                CHECK_INT(rows[i].value, value);
            }
            uint32_t other = 0;
            CHECK_INT(CRUX_UPDATE_PORT_COUNTER_EMPTY, load(1u - copy, &other));
        }
    }

    CASE("slots: one stray byte in an erased record area makes the slot damaged, not erased");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    slot_bytes(0, 0)[300] = 0x00;
    uint32_t value = 0;
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_CORRUPT, load(0, &value));

    CASE("slots: a valid record with a non-zero padding byte is damaged");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    put_slot(0, 0, SLOT_VALID, 1, 5);
    slot_bytes(0, 0)[511] = 0x01;
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_CORRUPT, load(0, &value));
    put_slot(0, 1, SLOT_VALID, 2, 4);
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_OK, load(0, &value));
    CHECK_INT(4, value);

    CASE("slots: a store over a CORRUPT copy writes slot 0 and the copy then loads the value");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    put_slot(0, 0, SLOT_DAMAGED, 1, 5);
    put_slot(0, 1, SLOT_DAMAGED, 2, 6);
    CHECK(store(0, 3));
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_OK, load(0, &value));
    CHECK_INT(3, value);

    CASE("slots: a store keeps the slot with the higher counter even when the other is newer");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    put_slot(0, 0, SLOT_VALID, 1, 7);
    put_slot(0, 1, SLOT_VALID, 2, 5);
    CHECK(store(0, 7));
    {
        uint32_t kept_seq = 0;
        uint32_t kept = 0;
        CHECK(update_counter_record_decode(slot_bytes(0, 0), 0, 0, &kept_seq, &kept));
        CHECK_INT(1, kept_seq);
        CHECK_INT(7, kept);
        CHECK(update_counter_record_decode(slot_bytes(0, 1), 0, 1, &kept_seq, &kept));
        CHECK_INT(3, kept_seq); /* the newest sequence plus 1 */
        CHECK_INT(7, kept);
    }

    CASE("slots: a store writes the slot that does not hold the higher counter");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    put_slot(1, 0, SLOT_VALID, 8, 5);
    put_slot(1, 1, SLOT_VALID, 7, 4);
    CHECK(store(1, 6));
    uint32_t s = 0;
    uint32_t c = 0;
    CHECK(update_counter_record_decode(slot_bytes(1, 1), 1, 1, &s, &c));
    CHECK_INT(9, s);
    CHECK_INT(6, c);
    CHECK(update_counter_record_decode(slot_bytes(1, 0), 1, 0, &s, &c));
    CHECK_INT(5, c);

    CASE("slots: with equal counters, the newer sequence across the wrap is kept");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    put_slot(0, 0, SLOT_VALID, 0xFFFFFFFFu, 5);
    put_slot(0, 1, SLOT_VALID, 0, 5);
    CHECK(store(0, 5));
    CHECK(update_counter_record_decode(slot_bytes(0, 0), 0, 0, &s, &c));
    CHECK_INT(1, s);
    CHECK(update_counter_record_decode(slot_bytes(0, 1), 0, 1, &s, &c));
    CHECK_INT(0, s);

    CASE("slots: a store refuses a value below the higher valid slot");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    put_slot(0, 0, SLOT_VALID, 1, 7);
    put_slot(0, 1, SLOT_VALID, 2, 5);
    CHECK(!store(0, 6));
    CHECK(store(0, 7));
}

static void failures(void)
{
    uint32_t value = 0;
    for (uint32_t slot = 0; slot < 2; slot++) {
        char name[128];
        snprintf(name, sizeof(name),
                 "io: an unreadable slot %u loads IO even beside a valid slot, and store refuses",
                 (unsigned)slot);
        CASE(name);
        fake_setup(4, 512, 512, 0xFF, 0xFF);
        put_slot(0, 0, SLOT_VALID, 1, 5);
        put_slot(0, 1, SLOT_VALID, 2, 6);
        fake.read_fail_page = (int)(slot_offset(0, slot) / fake.page);
        CHECK_INT(CRUX_UPDATE_PORT_COUNTER_IO, load(0, &value));
        fake.writes = 0;
        fake.erases = 0;
        CHECK(!store(0, 9));
        CHECK_INT(0, fake.writes + fake.erases);
        CHECK_INT(CRUX_UPDATE_PORT_COUNTER_EMPTY, load(1, &value));
    }

    CASE("io: a failed erase fails the store, and the copy keeps its value");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    CHECK(store(0, 5));
    fake.erase_fail = true;
    CHECK(!store(0, 6));
    fake_boot();
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_OK, load(0, &value));
    CHECK_INT(5, value);

    CASE("io: a failed write fails the store, and the copy keeps its value");
    fake.write_fail = true;
    CHECK(!store(0, 6));
    fake_boot();
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_OK, load(0, &value));
    CHECK_INT(5, value);

    CASE("io: a write that stores other bytes is caught by the read-back");
    fake.write_wrong = true;
    CHECK(!store(0, 6));
    fake_boot();
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_OK, load(0, &value));
    CHECK_INT(5, value);

    CASE("io: a write that lands unacknowledged fails the store; the next boot reads the value");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    CHECK(store(0, 5));
    /* The store erases slot 1's page (operation 0), writes it (operation 1) and reads it back. The
     * cut lands the write and then fails every access, the read-back included. */
    fake_boot();
    fake.cut_at = 1;
    fake.mode = CUT_LAND;
    CHECK(!store(0, 6));
    fake_boot();
    CHECK_INT(CRUX_UPDATE_PORT_COUNTER_OK, load(0, &value));
    CHECK_INT(6, value); /* landed, unacknowledged: the new value */
}

/* The result a copy may show after a cut in a store of @p next over a copy that showed @p before
 * with @p before_value. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): before, the new value, then after
static bool allowed_after_cut(crux_update_port_counter_result_t before, uint32_t before_value,
                              uint32_t next, crux_update_port_counter_result_t after,
                              uint32_t after_value)
{
    if (after == CRUX_UPDATE_PORT_COUNTER_OK && after_value == next) {
        return true;
    }
    if (before == CRUX_UPDATE_PORT_COUNTER_OK) {
        return after == CRUX_UPDATE_PORT_COUNTER_OK && after_value == before_value;
    }
    return after == CRUX_UPDATE_PORT_COUNTER_EMPTY || after == CRUX_UPDATE_PORT_COUNTER_CORRUPT;
}

typedef enum {
    START_EMPTY,
    START_ONE_SLOT,
    START_TWO_SLOTS,
    START_NEWER_LOWER, /* the newer record holds the lower counter */
    START_CORRUPT,
    STARTS
} start_t;
static const char *const start_names[STARTS] = {"empty", "one slot", "two slots", "newer lower",
                                                "corrupt"};

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the start state, then the copy
static void prepare(start_t start, uint32_t copy)
{
    switch (start) {
    case START_ONE_SLOT:
        put_slot(copy, 0, SLOT_VALID, 1, 5);
        break;
    case START_TWO_SLOTS:
        put_slot(copy, 0, SLOT_VALID, 1, 4);
        put_slot(copy, 1, SLOT_VALID, 2, 5);
        break;
    case START_NEWER_LOWER:
        put_slot(copy, 0, SLOT_VALID, 1, 7);
        put_slot(copy, 1, SLOT_VALID, 2, 5);
        break;
    case START_CORRUPT:
        put_slot(copy, 0, SLOT_DAMAGED, 1, 5);
        break;
    default:
        break;
    }
}

/* A cut at every write and erase of one store, in every cut mode, over each starting state, two
 * geometries and both erase values; then the next boot's load and a retried store. */
static void cut_sweep_one_copy(void)
{
    struct {
        uint32_t page;
        uint32_t write_block;
    } geometries[] = {{512, 512}, {4096, 512}, {64, 1}};
    static const uint8_t erase_values[] = {0xFF, 0x00};
    static uint8_t other_before[MEDIUM_MAX];
    unsigned cases = 0;
    bool every_allowed = true;
    bool other_unchanged = true;
    bool retry_ok = true;
    bool cut_reached = true;
    char failure[200] = "";

    CASE("cut sweep: one store, a cut at every operation, in every mode");
    for (size_t g = 0; g < sizeof(geometries) / sizeof(geometries[0]); g++) {
        for (size_t e = 0; e < sizeof(erase_values); e++) {
            for (int start = 0; start < STARTS; start++) {
                for (uint32_t copy = 0; copy < 2; copy++) {
                    for (int mode = 0; mode < CUT_MODES; mode++) {
                        /* An uncut store counts its operations: erase and write. */
                        fake_setup(4, geometries[g].page, geometries[g].write_block, 0xFF,
                                   erase_values[e]);
                        prepare((start_t)start, copy);
                        CHECK(store(copy, 9));
                        unsigned total = fake.ops;
                        for (unsigned at = 0; at < total; at++) {
                            fake_setup(4, geometries[g].page, geometries[g].write_block, 0xFF,
                                       erase_values[e]);
                            prepare((start_t)start, copy);
                            uint32_t before_value = 0;
                            crux_update_port_counter_result_t before = load(copy, &before_value);
                            /* The other copy's two pages, wherever the layout puts them. */
                            uint8_t *other_slot0 = slot_bytes(1u - copy, 0);
                            uint8_t *other_slot1 = slot_bytes(1u - copy, 1);
                            memcpy(other_before, other_slot0, fake.page);
                            memcpy(&other_before[fake.page], other_slot1, fake.page);
                            fake.cut_at = (int)at;
                            fake.mode = (cut_mode_t)mode;
                            bool stored = store(copy, 9);
                            if (stored || !fake.off) {
                                cut_reached = false;
                            }
                            fake_boot();
                            uint32_t after_value = 0;
                            crux_update_port_counter_result_t after = load(copy, &after_value);
                            if (!allowed_after_cut(before, before_value, 9, after, after_value)) {
                                every_allowed = false;
                                snprintf(failure, sizeof(failure),
                                         "page %u wb %u erase 0x%02X start %s copy %u mode %s at "
                                         "%u: before %d/%u after %d/%u",
                                         (unsigned)geometries[g].page,
                                         (unsigned)geometries[g].write_block, erase_values[e],
                                         start_names[start], (unsigned)copy, cut_names[mode], at,
                                         before, (unsigned)before_value, after,
                                         (unsigned)after_value);
                            }
                            if (memcmp(other_before, other_slot0, fake.page) != 0 ||
                                memcmp(&other_before[fake.page], other_slot1, fake.page) != 0) {
                                other_unchanged = false;
                            }
                            uint32_t retried = 0;
                            if (!store(copy, 9) ||
                                load(copy, &retried) != CRUX_UPDATE_PORT_COUNTER_OK ||
                                retried != 9) {
                                retry_ok = false;
                            }
                            cases++;
                        }
                    }
                }
            }
        }
    }
    if (!every_allowed) {
        printf("  first disallowed result: %s\n", failure);
    }
    CHECK(cases > 0);
    CHECK(cut_reached);
    CHECK(every_allowed);
    CHECK(other_unchanged);
    CHECK(retry_ok);
    printf("  one-copy cut sweep: %u cases\n", cases);
}

/* A write or erase torn after every byte: the first n bytes of its range are new and the rest keep
 * their old bytes, for every n from 0 to the whole range, over each starting state, both copies,
 * two geometries and both erase values; then the next boot's load and a retried store. */
static void cut_sweep_torn_prefix(void)
{
    struct {
        uint32_t page;
        uint32_t write_block;
    } geometries[] = {{512, 512}, {64, 1}};
    static const uint8_t erase_values[] = {0xFF, 0x00};
    static uint8_t other_before[MEDIUM_MAX];
    unsigned cases = 0;
    bool every_allowed = true;
    bool other_unchanged = true;
    bool retry_ok = true;
    char failure[200] = "";

    CASE("cut sweep: every write and erase torn after every byte");
    for (size_t g = 0; g < sizeof(geometries) / sizeof(geometries[0]); g++) {
        for (size_t e = 0; e < sizeof(erase_values); e++) {
            for (int start = 0; start < STARTS; start++) {
                for (uint32_t copy = 0; copy < 2; copy++) {
                    fake_setup(4, geometries[g].page, geometries[g].write_block, 0xFF,
                               erase_values[e]);
                    prepare((start_t)start, copy);
                    CHECK(store(copy, 9));
                    unsigned total = fake.ops;
                    uint32_t lengths[8];
                    memcpy(lengths, fake.op_length, sizeof(lengths));
                    for (unsigned at = 0; at < total && at < 8u; at++) {
                        for (uint32_t n = 0; n <= lengths[at]; n++) {
                            fake_setup(4, geometries[g].page, geometries[g].write_block, 0xFF,
                                       erase_values[e]);
                            prepare((start_t)start, copy);
                            uint32_t before_value = 0;
                            crux_update_port_counter_result_t before = load(copy, &before_value);
                            uint8_t *other_slot0 = slot_bytes(1u - copy, 0);
                            uint8_t *other_slot1 = slot_bytes(1u - copy, 1);
                            memcpy(other_before, other_slot0, fake.page);
                            memcpy(&other_before[fake.page], other_slot1, fake.page);
                            fake.cut_at = (int)at;
                            fake.mode = CUT_TEAR;
                            fake.tear_bytes = n;
                            (void)store(copy, 9);
                            fake_boot();
                            uint32_t after_value = 0;
                            crux_update_port_counter_result_t after = load(copy, &after_value);
                            if (!allowed_after_cut(before, before_value, 9, after, after_value)) {
                                every_allowed = false;
                                snprintf(failure, sizeof(failure),
                                         "page %u erase 0x%02X start %s copy %u op %u torn after "
                                         "%u: before %d/%u after %d/%u",
                                         (unsigned)geometries[g].page, erase_values[e],
                                         start_names[start], (unsigned)copy, at, (unsigned)n,
                                         before, (unsigned)before_value, after,
                                         (unsigned)after_value);
                            }
                            if (memcmp(other_before, other_slot0, fake.page) != 0 ||
                                memcmp(&other_before[fake.page], other_slot1, fake.page) != 0) {
                                other_unchanged = false;
                            }
                            uint32_t retried = 0;
                            if (!store(copy, 9) ||
                                load(copy, &retried) != CRUX_UPDATE_PORT_COUNTER_OK ||
                                retried != 9) {
                                retry_ok = false;
                            }
                            cases++;
                        }
                    }
                }
            }
        }
    }
    if (!every_allowed) {
        printf("  first disallowed result: %s\n", failure);
    }
    CHECK(cases > 0);
    CHECK(every_allowed);
    CHECK(other_unchanged);
    CHECK(retry_ok);
    printf("  torn-prefix sweep: %u cases\n", cases);
}

/* The core's order: copy 0, then copy 1, stopping at the first failure. A cut at every operation
 * of both stores, in every mode; afterwards neither copy shows a value other than the old or the
 * new one, and a store that had a value never reads as two copies without one. */
static void cut_sweep_both_copies(void)
{
    static const uint8_t erase_values[] = {0xFF, 0x00};
    unsigned cases = 0;
    bool every_allowed = true;
    bool never_lost = true;
    bool retry_ok = true;

    CASE("cut sweep: both copies in the core's order, a cut at every operation, in every mode");
    for (size_t e = 0; e < sizeof(erase_values); e++) {
        for (int start = 0; start < STARTS; start++) {
            for (int mode = 0; mode < CUT_MODES; mode++) {
                fake_setup(4, 4096, 512, 0xFF, erase_values[e]);
                prepare((start_t)start, 0);
                prepare((start_t)start, 1);
                CHECK(store(0, 9) && store(1, 9));
                unsigned total = fake.ops;
                for (unsigned at = 0; at < total; at++) {
                    fake_setup(4, 4096, 512, 0xFF, erase_values[e]);
                    prepare((start_t)start, 0);
                    prepare((start_t)start, 1);
                    uint32_t before_value[2];
                    crux_update_port_counter_result_t before[2];
                    for (uint32_t c = 0; c < 2; c++) {
                        before[c] = load(c, &before_value[c]);
                    }
                    fake.cut_at = (int)at;
                    fake.mode = (cut_mode_t)mode;
                    if (store(0, 9)) {
                        (void)store(1, 9);
                    }
                    fake_boot();
                    bool any_valid = false;
                    for (uint32_t c = 0; c < 2; c++) {
                        uint32_t value = 0;
                        crux_update_port_counter_result_t after = load(c, &value);
                        if (!allowed_after_cut(before[c], before_value[c], 9, after, value)) {
                            every_allowed = false;
                        }
                        any_valid = any_valid || after == CRUX_UPDATE_PORT_COUNTER_OK;
                    }
                    if ((before[0] == CRUX_UPDATE_PORT_COUNTER_OK ||
                         before[1] == CRUX_UPDATE_PORT_COUNTER_OK) &&
                        !any_valid) {
                        never_lost = false;
                    }
                    for (uint32_t c = 0; c < 2; c++) {
                        uint32_t value = 0;
                        if (!store(c, 9) || load(c, &value) != CRUX_UPDATE_PORT_COUNTER_OK ||
                            value != 9) {
                            retry_ok = false;
                        }
                    }
                    cases++;
                }
            }
        }
    }
    CHECK(cases > 0);
    CHECK(every_allowed);
    CHECK(never_lost);
    CHECK(retry_ok);
    printf("  two-copy cut sweep: %u cases\n", cases);
}

int main(void)
{
    record_encoding();
    geometry();
    fresh_media();
    store_and_load();
    slot_combinations();
    failures();
    cut_sweep_one_copy();
    cut_sweep_torn_prefix();
    cut_sweep_both_copies();
    return harness_finish("UpdateAgent.counter_store");
}
