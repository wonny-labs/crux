/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The attempt record store over record slots (src/update_agent_attempt_store.h), the record port
 * for a medium with a write block of up to 512 bytes, over the fake medium of fake_slot_medium.h:
 * write blocks of 1 and 512 bytes, both erased values (0xFF and 0x00), and a power cut at every
 * write and erase of a store and a clear, in every cut mode, and torn after every byte.
 */
#include "harness.h"

#include "fake_slot_medium.h"
#include "update_agent_attempt_store.h"
#include "update_agent_record_codec.h"

#include <stdio.h>
#include <string.h>

static crux_image_attempt_t attempt_of(uint8_t minor, bool requested)
{
    crux_image_attempt_t a = {
        .slot = 1,
        .version = {.major = 1, .minor = minor, .revision = 300, .build = 70000u + minor},
        .requested = requested,
    };
    return a;
}

static bool same_attempt(const crux_image_attempt_t *a, const crux_image_attempt_t *b)
{
    return a->slot == b->slot && a->requested == b->requested &&
           a->version.major == b->version.major && a->version.minor == b->version.minor &&
           a->version.revision == b->version.revision && a->version.build == b->version.build;
}

/* What load() reports, as one comparable value. */
typedef struct {
    bool ok;
    bool present;
    crux_image_attempt_t attempt;
} view_t;

static view_t load_view(void)
{
    update_counter_medium_t m = medium();
    view_t v = {0};
    v.ok = update_attempt_store_load(&m, &v.present, &v.attempt);
    return v;
}

static bool same_view(const view_t *a, const view_t *b)
{
    if (a->ok != b->ok) {
        return false;
    }
    if (!a->ok) {
        return true;
    }
    return a->present == b->present && (!a->present || same_attempt(&a->attempt, &b->attempt));
}

static bool store(const crux_image_attempt_t *attempt)
{
    update_counter_medium_t m = medium();
    return update_attempt_store_store(&m, attempt);
}

static bool clear(void)
{
    update_counter_medium_t m = medium();
    return update_attempt_store_clear(&m);
}

static uint8_t *slot_bytes(uint32_t copy, uint32_t slot)
{
    static uint8_t outside[4096];
    update_counter_medium_t m = medium();
    uint32_t offset = 0;
    if (!update_counter_slot_offset(&m, copy, slot, &offset)) {
        CHECK(!"the slot lies inside the area");
        memset(outside, 0xFF, sizeof(outside));
        return outside;
    }
    return &fake.bytes[offset];
}

static void encoding(void)
{
    crux_image_attempt_t a = attempt_of(4, true);
    uint8_t bytes[UPDATE_ATTEMPT_SLOT_SIZE];

    CASE("record: encode then decode returns the sequence and the attempt");
    update_attempt_slot_encode(1, 0, 77u, &a, bytes);
    uint32_t sequence = 0;
    bool present = false;
    crux_image_attempt_t out = {0};
    CHECK(update_attempt_slot_decode(bytes, 1, 0, &sequence, &present, &out));
    CHECK_INT(77, sequence);
    CHECK(present);
    CHECK(same_attempt(&a, &out));

    CASE("record: the layout is magic, format, copy, slot, kind, attempt record, CRC-32");
    CHECK_INT(0x41, bytes[0]);
    CHECK_INT(0x54, bytes[1]);
    CHECK_INT(0x52, bytes[2]);
    CHECK_INT(0x43, bytes[3]);
    CHECK_INT(UPDATE_ATTEMPT_SLOT_FORMAT, bytes[4]);
    CHECK_INT(1, bytes[5]);
    CHECK_INT(0, bytes[6]);
    CHECK_INT(1, bytes[7]);
    crux_image_attempt_t inner = {0};
    uint32_t inner_sequence = 0;
    CHECK(update_record_decode(&bytes[8], UPDATE_RECORD_ENCODED_SIZE, &inner, &inner_sequence));
    CHECK(same_attempt(&a, &inner));
    CHECK_INT(77, inner_sequence);
    uint32_t crc = (uint32_t)bytes[28] | ((uint32_t)bytes[29] << 8) | ((uint32_t)bytes[30] << 16) |
                   ((uint32_t)bytes[31] << 24);
    CHECK(crc == update_record_crc32(bytes, 28));

    CASE("record: a clear decodes as no attempt and leaves the attempt unchanged");
    update_attempt_slot_encode(0, 1, 78u, NULL, bytes);
    crux_image_attempt_t untouched = attempt_of(9, false);
    present = true;
    CHECK(update_attempt_slot_decode(bytes, 0, 1, &sequence, &present, &untouched));
    CHECK(!present);
    CHECK_INT(78, sequence);
    CHECK_INT(0, bytes[7]);
    crux_image_attempt_t nine = attempt_of(9, false);
    CHECK(same_attempt(&nine, &untouched));

    CASE("record: a record written for another copy or slot is refused");
    update_attempt_slot_encode(0, 0, 5u, &a, bytes);
    CHECK(!update_attempt_slot_decode(bytes, 1, 0, &sequence, &present, &out));
    CHECK(!update_attempt_slot_decode(bytes, 0, 1, &sequence, &present, &out));

    CASE("record: every single-bit flip is refused, and a refusal changes nothing");
    bool all_refused = true;
    for (uint32_t bit = 0; bit < UPDATE_ATTEMPT_SLOT_SIZE * 8u; bit++) {
        update_attempt_slot_encode(0, 0, 5u, &a, bytes);
        bytes[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));
        uint32_t s = 123;
        bool p = true;
        crux_image_attempt_t o = attempt_of(2, false);
        crux_image_attempt_t two = attempt_of(2, false);
        if (update_attempt_slot_decode(bytes, 0, 0, &s, &p, &o) || s != 123 || !p ||
            !same_attempt(&o, &two)) {
            all_refused = false;
        }
    }
    CHECK(all_refused);

    CASE("record: a kind other than 0 or 1 is refused even with matching CRCs");
    update_attempt_slot_encode(0, 0, 5u, &a, bytes);
    bytes[7] = 2;
    uint32_t outer = update_record_crc32(bytes, 28);
    bytes[28] = (uint8_t)outer;
    bytes[29] = (uint8_t)(outer >> 8);
    bytes[30] = (uint8_t)(outer >> 16);
    bytes[31] = (uint8_t)(outer >> 24);
    CHECK(!update_attempt_slot_decode(bytes, 0, 0, &sequence, &present, &out));

    CASE("record: neither erased pattern decodes");
    memset(bytes, 0xFF, sizeof(bytes));
    CHECK(!update_attempt_slot_decode(bytes, 0, 0, &sequence, &present, &out));
    memset(bytes, 0x00, sizeof(bytes));
    CHECK(!update_attempt_slot_decode(bytes, 0, 0, &sequence, &present, &out));
}

/* The geometries of the sweeps: a 512-byte write block (one eMMC sector) and a write block of 1. */
typedef struct {
    uint32_t page;
    uint32_t write_block;
} geometry_t;

static const geometry_t geometries[] = {{512, 512}, {4096, 512}, {64, 1}};
#define GEOMETRIES (sizeof(geometries) / sizeof(geometries[0]))
static const uint8_t erase_values[] = {0xFF, 0x00};

static void fresh_and_basic(void)
{
    char name[160];
    for (size_t g = 0; g < GEOMETRIES; g++) {
        for (size_t e = 0; e < sizeof(erase_values); e++) {
            snprintf(name, sizeof(name),
                     "basic: page %u, write block %u, erased 0x%02X: empty, store, store, clear, "
                     "store",
                     (unsigned)geometries[g].page, (unsigned)geometries[g].write_block,
                     erase_values[e]);
            CASE(name);
            fake_setup(4, geometries[g].page, geometries[g].write_block, erase_values[e],
                       erase_values[e]);
            view_t v = load_view();
            CHECK(v.ok);
            CHECK(!v.present);

            crux_image_attempt_t a = attempt_of(1, false);
            crux_image_attempt_t b = attempt_of(2, true);
            crux_image_attempt_t c = attempt_of(3, false);
            CHECK(store(&a));
            v = load_view();
            CHECK(v.ok && v.present && same_attempt(&v.attempt, &a));
            CHECK(store(&b));
            v = load_view();
            CHECK(v.ok && v.present && same_attempt(&v.attempt, &b));
            CHECK(clear());
            v = load_view();
            CHECK(v.ok && !v.present);
            CHECK(store(&c));
            v = load_view();
            CHECK(v.ok && v.present && same_attempt(&v.attempt, &c));
        }
    }

    CASE("basic: a store writes both copies, each with one erase and one write of whole blocks");
    fake_setup(4, 4096, 512, 0xFF, 0xFF);
    crux_image_attempt_t a = attempt_of(1, false);
    CHECK(store(&a));
    CHECK_INT(4, fake.ops);
    CHECK_INT(2, fake.erases);
    CHECK_INT(2, fake.writes);
    CHECK_INT(4096, fake.op_length[0]);
    CHECK_INT(512, fake.op_length[1]);

    CASE("basic: the first store fills slot 0 of each copy; the next one slot 1, keeping slot 0");
    uint8_t first[UPDATE_ATTEMPT_SLOT_SIZE];
    memcpy(first, slot_bytes(0, 0), sizeof(first));
    uint32_t sequence = 0;
    bool present = false;
    crux_image_attempt_t out = {0};
    CHECK(update_attempt_slot_decode(slot_bytes(0, 0), 0, 0, &sequence, &present, &out));
    CHECK(update_attempt_slot_decode(slot_bytes(1, 0), 1, 0, &sequence, &present, &out));
    crux_image_attempt_t b = attempt_of(2, true);
    CHECK(store(&b));
    CHECK(memcmp(first, slot_bytes(0, 0), sizeof(first)) == 0);
    CHECK(update_attempt_slot_decode(slot_bytes(0, 1), 0, 1, &sequence, &present, &out));
    CHECK(same_attempt(&out, &b));

    CASE("basic: the record area is padded with zero bytes to the write block");
    bool padded = true;
    for (uint32_t i = UPDATE_ATTEMPT_SLOT_SIZE; i < 512u; i++) {
        padded = padded && slot_bytes(0, 1)[i] == 0x00;
    }
    CHECK(padded);
}

static void damage_and_failures(void)
{
    crux_image_attempt_t a = attempt_of(1, false);
    crux_image_attempt_t b = attempt_of(2, true);

    CASE("damage: the newest record of one copy damaged, the other copy still returns it");
    fake_setup(4, 4096, 512, 0xFF, 0xFF);
    CHECK(store(&a));
    CHECK(store(&b));
    slot_bytes(0, 1)[10] ^= 0x40u;
    view_t v = load_view();
    CHECK(v.ok && v.present && same_attempt(&v.attempt, &b));

    CASE("damage: the newest record damaged in both copies returns the previous record");
    slot_bytes(1, 1)[10] ^= 0x40u;
    v = load_view();
    CHECK(v.ok && v.present && same_attempt(&v.attempt, &a));

    CASE("damage: no valid record and a damaged slot fails the load (record_lost)");
    fake_setup(4, 4096, 512, 0xFF, 0xFF);
    CHECK(store(&a));
    slot_bytes(0, 0)[3] ^= 0x01u;
    slot_bytes(1, 0)[3] ^= 0x01u;
    v = load_view();
    CHECK(!v.ok);

    CASE("damage: one stray byte in an erased slot is damage, not an erased slot");
    fake_setup(4, 512, 512, 0x00, 0x00);
    slot_bytes(1, 1)[200] = 0x5A;
    v = load_view();
    CHECK(!v.ok);

    CASE("damage: a valid record with a non-zero padding byte is damage");
    fake_setup(4, 512, 512, 0xFF, 0xFF);
    CHECK(store(&a));
    slot_bytes(0, 0)[100] = 0x01;
    slot_bytes(1, 0)[100] = 0x01;
    v = load_view();
    CHECK(!v.ok);

    CASE("damage: a store over a damaged area writes a record that then loads");
    CHECK(store(&b));
    v = load_view();
    CHECK(v.ok && v.present && same_attempt(&v.attempt, &b));

    CASE("io: an unreadable page fails the load, the store and the clear");
    fake_setup(4, 4096, 512, 0xFF, 0xFF);
    CHECK(store(&a));
    for (int page = 0; page < 4; page++) {
        fake_boot();
        fake.read_fail_page = page;
        v = load_view();
        CHECK(!v.ok);
        unsigned ops = fake.ops;
        CHECK(!store(&b));
        CHECK(!clear());
        CHECK_INT(ops, fake.ops);
    }
    fake_boot();
    v = load_view();
    CHECK(v.ok && v.present && same_attempt(&v.attempt, &a));

    CASE("io: a failed erase or write fails the store, and the previous record stays");
    fake_boot();
    fake.erase_fail = true;
    CHECK(!store(&b));
    fake_boot();
    fake.write_fail = true;
    CHECK(!clear());
    fake_boot();
    v = load_view();
    CHECK(v.ok && v.present && same_attempt(&v.attempt, &a));

    CASE("io: a write that stores other bytes is caught by the read-back");
    fake_boot();
    fake.write_wrong = true;
    CHECK(!store(&b));

    CASE("geometry: an area of three pages, or a page smaller than the record area, is refused");
    fake_setup(3, 4096, 512, 0xFF, 0xFF);
    v = load_view();
    CHECK(!v.ok);
    CHECK(!store(&a));
    CHECK(!clear());
    CHECK_INT(0, fake.ops);
    fake_setup(4, 16, 16, 0xFF, 0xFF);
    v = load_view();
    CHECK(!v.ok);
    CHECK(!store(&a));
    CHECK_INT(0, fake.ops);
}

/* The starting states of the sweeps, each reached through the store itself. */
typedef enum {
    START_EMPTY,
    START_ONE,
    START_TWO,
    START_CLEARED,
    START_DIVERGED, /* copy 0 holds a newer record than copy 1: a store cut before copy 1 */
    STARTS
} start_t;

static const char *const start_names[STARTS] = {"empty", "one", "two", "cleared", "diverged"};

static void prepare(start_t start)
{
    crux_image_attempt_t a = attempt_of(1, false);
    crux_image_attempt_t b = attempt_of(2, true);
    switch (start) {
    case START_EMPTY:
        break;
    case START_ONE:
        CHECK(store(&a));
        break;
    case START_TWO:
        CHECK(store(&a));
        CHECK(store(&b));
        break;
    case START_CLEARED:
        CHECK(store(&a));
        CHECK(clear());
        break;
    case START_DIVERGED:
        CHECK(store(&a));
        fake.cut_at = (int)fake.ops + 2; /* the erase of copy 1 */
        fake.mode = CUT_LOST;
        CHECK(!store(&b));
        fake_boot();
        break;
    default:
        break;
    }
    fake.ops = 0;
}

typedef enum { ACTION_STORE, ACTION_CLEAR, ACTIONS } action_t;

static bool act(action_t action)
{
    crux_image_attempt_t c = attempt_of(3, true);
    return action == ACTION_STORE ? store(&c) : clear();
}

static view_t expected_after(action_t action)
{
    view_t v = {.ok = true, .present = action == ACTION_STORE};
    if (v.present) {
        v.attempt = attempt_of(3, true);
    }
    return v;
}

/* After a cut: the previous record or the new one; a load failure (record_lost, a detected torn
 * store) only where no valid record existed before. Never another record. */
static bool allowed_after_cut(const view_t *before, const view_t *after, const view_t *after_new,
                              bool had_valid)
{
    if (same_view(after, before) || same_view(after, after_new)) {
        return true;
    }
    return !after->ok && !had_valid;
}

typedef struct {
    unsigned cases;
    bool every_allowed;
    bool retry_ok;
    bool cut_reached;
    char failure[220];
} sweep_t;

/* One cut case: the starting state, a cut at operation @p at, the next boot's load, a retry. */
static void one_cut(sweep_t *s, const geometry_t *g, uint8_t erase_value, start_t start,
                    action_t action, unsigned at, cut_mode_t mode, uint32_t tear)
{
    fake_setup(4, g->page, g->write_block, 0xFF, erase_value);
    prepare(start);
    view_t before = load_view();
    bool had_valid = before.ok && start != START_EMPTY;
    fake.cut_at = (int)at;
    fake.mode = mode;
    fake.tear_bytes = tear;
    if (act(action) || !fake.off) {
        s->cut_reached = false;
    }
    fake_boot();
    view_t after = load_view();
    view_t after_new = expected_after(action);
    if (!allowed_after_cut(&before, &after, &after_new, had_valid)) {
        s->every_allowed = false;
        snprintf(s->failure, sizeof(s->failure),
                 "page %u wb %u erase 0x%02X start %s %s op %u mode %s tear %u: ok %d present %d",
                 (unsigned)g->page, (unsigned)g->write_block, erase_value, start_names[start],
                 action == ACTION_STORE ? "store" : "clear", at, cut_names[mode], (unsigned)tear,
                 after.ok, after.present);
    }
    view_t retried = {0};
    if (act(action)) {
        retried = load_view();
    }
    if (!same_view(&retried, &after_new)) {
        s->retry_ok = false;
    }
    s->cases++;
}

static void cut_sweeps(void)
{
    sweep_t s = {.every_allowed = true, .retry_ok = true, .cut_reached = true};

    CASE("cut sweep: a store and a clear, a cut at every operation, in every mode");
    for (size_t g = 0; g < GEOMETRIES; g++) {
        for (size_t e = 0; e < sizeof(erase_values); e++) {
            for (int start = 0; start < STARTS; start++) {
                for (int action = 0; action < ACTIONS; action++) {
                    fake_setup(4, geometries[g].page, geometries[g].write_block, 0xFF,
                               erase_values[e]);
                    prepare((start_t)start);
                    CHECK(act((action_t)action));
                    unsigned total = fake.ops;
                    CHECK_INT(4, total);
                    for (unsigned at = 0; at < total; at++) {
                        for (int mode = 0; mode < CUT_MODES; mode++) {
                            one_cut(&s, &geometries[g], erase_values[e], (start_t)start,
                                    (action_t)action, at, (cut_mode_t)mode, UINT32_MAX);
                        }
                    }
                }
            }
        }
    }
    if (!s.every_allowed) {
        printf("  first disallowed result: %s\n", s.failure);
    }
    CHECK(s.cases > 0);
    CHECK(s.cut_reached);
    CHECK(s.every_allowed);
    CHECK(s.retry_ok);
    printf("  cut sweep: %u cases\n", s.cases);

    sweep_t t = {.every_allowed = true, .retry_ok = true, .cut_reached = true};
    CASE("cut sweep: every write and erase torn after every byte");
    static const geometry_t torn_geometries[] = {{512, 512}, {64, 1}};
    for (size_t g = 0; g < 2; g++) {
        for (size_t e = 0; e < sizeof(erase_values); e++) {
            for (int start = 0; start < STARTS; start++) {
                for (int action = 0; action < ACTIONS; action++) {
                    fake_setup(4, torn_geometries[g].page, torn_geometries[g].write_block, 0xFF,
                               erase_values[e]);
                    prepare((start_t)start);
                    CHECK(act((action_t)action));
                    unsigned total = fake.ops;
                    uint32_t lengths[8];
                    memcpy(lengths, fake.op_length, sizeof(lengths));
                    for (unsigned at = 0; at < total && at < 8u; at++) {
                        for (uint32_t n = 0; n <= lengths[at]; n++) {
                            one_cut(&t, &torn_geometries[g], erase_values[e], (start_t)start,
                                    (action_t)action, at, CUT_TEAR, n);
                        }
                    }
                }
            }
        }
    }
    if (!t.every_allowed) {
        printf("  first disallowed result: %s\n", t.failure);
    }
    CHECK(t.cases > 0);
    CHECK(t.every_allowed);
    CHECK(t.retry_ok);
    printf("  torn-prefix sweep: %u cases\n", t.cases);
}

int main(void)
{
    encoding();
    fresh_and_basic();
    damage_and_failures();
    cut_sweeps();
    return harness_finish("UpdateAgent.attempt_store");
}
