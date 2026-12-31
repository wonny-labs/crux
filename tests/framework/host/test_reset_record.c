/* SPDX-License-Identifier: Apache-2.0 */

/* The reset record of the framework (reset_record.h, specification section 5.7) on a medium in
 * RAM that can fail a read or a write and lose its power inside each write. The cases S1 to S7 are
 * those of the table in the specification. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "reset_port.h"
#include "reset_record.h"

static int failures;
static int checks;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

/* The medium. A write erases its copy first, so a cut inside it leaves some of the new bytes and
 * the erased value behind them. */
static uint8_t medium[RESET_RECORD_COPIES][RESET_RECORD_SIZE];
static bool read_fails[RESET_RECORD_COPIES];
static bool write_fails[RESET_RECORD_COPIES];
static unsigned writes[RESET_RECORD_COPIES];
static unsigned writes_total;
static bool powered = true;
/* The write that the power fails in, from 1, and the bytes of it that arrive. 0 is none. */
static unsigned cut_at;
static size_t cut_bytes;

bool crux_framework_reset_port_read(unsigned copy, uint8_t *data, size_t size)
{
    CHECK(copy < RESET_RECORD_COPIES && size == RESET_RECORD_SIZE);
    if (!powered || read_fails[copy]) {
        return false;
    }
    memcpy(data, medium[copy], size);
    return true;
}

bool crux_framework_reset_port_write(unsigned copy, const uint8_t *data, size_t size)
{
    CHECK(copy < RESET_RECORD_COPIES && size == RESET_RECORD_SIZE);
    if (!powered) {
        return false;
    }
    writes[copy]++;
    writes_total++;
    if (write_fails[copy]) {
        /* The erase worked and the write did not. */
        memset(medium[copy], 0xff, size);
        medium[copy][0] = 0x5a;
        return false;
    }
    memset(medium[copy], 0xff, size);
    if (writes_total == cut_at) {
        memcpy(medium[copy], data, cut_bytes);
        powered = false;
        return false;
    }
    memcpy(medium[copy], data, size);
    return true;
}

/* What a copy can hold at a start. */
typedef enum {
    COPY_BLANK_FF,
    COPY_BLANK_00,
    COPY_DAMAGED,
    COPY_UNREADABLE,
    COPY_NONE,
    COPY_PREPARED,
    COPY_STARTED,
    COPY_ENDED,
    COPY_ERASED,
    COPY_REQUESTED,
    COPY_FAILED,
} copy_t;

static bool open_state(copy_t what)
{
    return what == COPY_REQUESTED || what == COPY_FAILED;
}

static reset_record_t record_of(copy_t what)
{
    switch (what) {
    case COPY_PREPARED:
        return (reset_record_t){.state = RESET_STATE_PREPARED, .reported = true, .number = 4u};
    case COPY_STARTED:
        return (reset_record_t){.state = RESET_STATE_STARTED,
                                .operation = RESET_OPERATION_RESET,
                                .source = RESET_SOURCE_INPUT,
                                .number = 5u};
    case COPY_ENDED:
        return (reset_record_t){.state = RESET_STATE_ENDED,
                                .operation = RESET_OPERATION_RESET,
                                .source = RESET_SOURCE_COMMAND,
                                .result = RESET_RESULT_DONE,
                                .method = RESET_METHOD_ACCOUNTS,
                                .number = 6u};
    case COPY_ERASED:
        return (reset_record_t){.state = RESET_STATE_ERASED,
                                .operation = RESET_OPERATION_ERASE,
                                .source = RESET_SOURCE_COMMAND,
                                .result = RESET_RESULT_DONE,
                                .number = 7u};
    case COPY_REQUESTED:
        return (reset_record_t){.state = RESET_STATE_REQUESTED,
                                .operation = RESET_OPERATION_ERASE,
                                .source = RESET_SOURCE_COMMAND,
                                .number = 7u};
    case COPY_FAILED:
        return (reset_record_t){.state = RESET_STATE_FAILED,
                                .operation = RESET_OPERATION_ERASE,
                                .source = RESET_SOURCE_COMMAND,
                                .result = RESET_RESULT_FAILED,
                                .number = 7u};
    default:
        return (reset_record_t){.state = RESET_STATE_NONE, .reported = true};
    }
}

/* What a copy holds. */
typedef struct {
    copy_t what;
    uint32_t sequence;
} slot_t;

static void place(unsigned copy, slot_t slot)
{
    read_fails[copy] = slot.what == COPY_UNREADABLE;
    switch (slot.what) {
    case COPY_BLANK_FF:
        memset(medium[copy], 0xff, RESET_RECORD_SIZE);
        break;
    case COPY_BLANK_00:
    case COPY_UNREADABLE:
        memset(medium[copy], 0, RESET_RECORD_SIZE);
        break;
    default: {
        const reset_record_t record = record_of(slot.what);

        crux_framework_reset_encode(copy, &record, slot.sequence, medium[copy]);
        if (slot.what == COPY_DAMAGED) {
            medium[copy][9] ^= 0x10u;
        }
        break;
    }
    }
}

static void medium_works(void)
{
    memset(read_fails, 0, sizeof read_fails);
    memset(write_fails, 0, sizeof write_fails);
    memset(writes, 0, sizeof writes);
    writes_total = 0u;
    cut_at = 0u;
    powered = true;
}

/* The two copies of a start: the first of the pair is the newer one, in the copy newer. */
static void start_with(unsigned newer, const copy_t pair[2])
{
    medium_works();
    place(newer, (slot_t){pair[0], 21u});
    place(newer ^ 1u, (slot_t){pair[1], 20u});
}

static bool copies_equal(void)
{
    reset_record_t record[RESET_RECORD_COPIES];
    uint32_t sequence[RESET_RECORD_COPIES];

    memset(record, 0, sizeof record);
    for (unsigned copy = 0; copy < RESET_RECORD_COPIES; copy++) {
        if (!crux_framework_reset_decode(medium[copy], copy, &record[copy], &sequence[copy])) {
            return false;
        }
    }
    return sequence[0] == sequence[1] && record[0].state == record[1].state &&
           record[0].operation == record[1].operation && record[0].source == record[1].source &&
           record[0].result == record[1].result && record[0].method == record[1].method &&
           record[0].reported == record[1].reported && record[0].number == record[1].number;
}

/* What both copies hold. */
static reset_record_t stored(void)
{
    reset_record_t record = {.state = RESET_STATE_NONE};
    uint32_t sequence;

    CHECK(copies_equal());
    CHECK(crux_framework_reset_decode(medium[0], 0u, &record, &sequence));
    return record;
}

static reset_verdict_t check(bool *repaired)
{
    *repaired = false;
    const reset_verdict_t verdict = crux_framework_reset_check(repaired);

    CHECK(crux_framework_reset_verdict() == verdict);
    return verdict;
}

static reset_state_t state_now(void)
{
    reset_record_t record;

    crux_framework_reset_get(&record);
    return record.state;
}

/* Before the first check nothing is allowed. */
static void test_unread(void)
{
    medium_works();
    CHECK(crux_framework_reset_verdict() == RESET_VERDICT_UNREAD);
    CHECK(!crux_framework_reset_begin(RESET_SOURCE_INPUT));
    CHECK(!crux_framework_reset_prepare());
    CHECK(writes_total == 0u);
}

static void test_codec(void)
{
    const reset_record_t in = {.state = RESET_STATE_ENDED,
                               .operation = RESET_OPERATION_RESET,
                               .source = RESET_SOURCE_INPUT,
                               .result = RESET_RESULT_FAILED,
                               .method = RESET_METHOD_STORE,
                               .reported = true,
                               .number = 0x01020304u};
    uint8_t data[RESET_RECORD_SIZE];
    reset_record_t out = {.state = RESET_STATE_NONE};
    uint32_t sequence = 0u;

    crux_framework_reset_encode(1u, &in, 0xa1b2c3d4u, data);
    CHECK(crux_framework_reset_decode(data, 1u, &out, &sequence));
    CHECK(sequence == 0xa1b2c3d4u);
    CHECK(out.state == in.state && out.operation == in.operation && out.source == in.source);
    CHECK(out.result == in.result && out.method == in.method && out.reported);
    CHECK(out.number == in.number);
    /* The bytes of the other copy are not a record of this one. */
    CHECK(!crux_framework_reset_decode(data, 0u, &out, &sequence));
    /* Any one flipped bit is found. */
    for (size_t bit = 0; bit < (size_t)RESET_RECORD_SIZE * 8u; bit++) {
        data[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));
        CHECK(!crux_framework_reset_decode(data, 1u, &out, &sequence));
        data[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));
    }
    /* The stored layout: a change of it needs a new format and a migration. */
    static const uint8_t stored[RESET_RECORD_SIZE] = {
        'C', 'R', 'S',  'T',  1,    1,    4, 1, 1, 2, 2, 1, 4, 3,
        2,   1,   0xd4, 0xc3, 0xb2, 0xa1, 0, 0, 0, 0, 0, 0, 0, 0};

    CHECK(memcmp(data, stored, RESET_RECORD_SIZE - 4u) == 0);
}

/* A state that this image does not know, with a good checksum. */
static void test_unknown_state(void)
{
    reset_record_t record = record_of(COPY_ENDED);
    uint8_t data[RESET_RECORD_SIZE];
    uint32_t sequence;

    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange): deliberate out-of-range value
    record.state = (reset_state_t)8;
    crux_framework_reset_encode(0u, &record, 1u, data);
    CHECK(!crux_framework_reset_decode(data, 0u, &record, &sequence));
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange): deliberate out-of-range value
    record.state = (reset_state_t)0;
    crux_framework_reset_encode(0u, &record, 1u, data);
    CHECK(!crux_framework_reset_decode(data, 0u, &record, &sequence));
}

/* S1 and S2: a new device, also after a cut in its first write. */
static void test_blank(void)
{
    static const copy_t pairs[][2] = {
        {COPY_BLANK_FF, COPY_BLANK_FF}, {COPY_BLANK_00, COPY_BLANK_00},
        {COPY_BLANK_FF, COPY_BLANK_00}, {COPY_BLANK_FF, COPY_DAMAGED},
        {COPY_DAMAGED, COPY_BLANK_FF},  {COPY_DAMAGED, COPY_BLANK_00},
    };
    bool repaired;

    for (size_t pair = 0; pair < sizeof pairs / sizeof pairs[0]; pair++) {
        start_with(0u, pairs[pair]);
        CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
        CHECK(repaired);
        CHECK(copies_equal());
        CHECK(state_now() == RESET_STATE_NONE);
    }
}

/* S3: nothing is written. */
static void test_both_closed(void)
{
    bool repaired;

    for (copy_t what = COPY_NONE; what <= COPY_ERASED; what++) {
        medium_works();
        place(0u, (slot_t){what, 9u});
        place(1u, (slot_t){what, 9u});
        CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
        CHECK(repaired);
        CHECK(writes_total == 0u);
        CHECK(state_now() == record_of(what).state);
    }
}

/* S4: the other copy is written again, and a failure of that does not stop the start. */
static void test_closed_beside_older(void)
{
    bool repaired;

    for (copy_t newest = COPY_NONE; newest < COPY_ERASED; newest++) {
        for (copy_t other = COPY_BLANK_FF; other <= COPY_ERASED; other++) {
            for (unsigned newer = 0; newer < RESET_RECORD_COPIES; newer++) {
                start_with(newer, (const copy_t[]){newest, other});
                CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
                CHECK(state_now() == record_of(newest).state);
                CHECK(writes[newer] == 0u && writes[newer ^ 1u] == 1u);
                /* An unreadable copy fails its read-back too. */
                CHECK(repaired == (other != COPY_UNREADABLE));
                CHECK(copies_equal() || other == COPY_UNREADABLE);

                start_with(newer, (const copy_t[]){newest, other});
                write_fails[newer ^ 1u] = true;
                CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
                CHECK(!repaired);
                CHECK(writes[newer] == 0u);
                CHECK(state_now() == record_of(newest).state);
            }
        }
    }
}

/* Two copies of "erase done" that differ: a cut while the erase was marked as reported. */
static void test_erased_beside_erased(void)
{
    bool repaired;

    for (unsigned newer = 0; newer < RESET_RECORD_COPIES; newer++) {
        start_with(newer, (const copy_t[]){COPY_ERASED, COPY_ERASED});
        CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
        CHECK(repaired && copies_equal());
        CHECK(writes[newer] == 0u);

        start_with(newer, (const copy_t[]){COPY_ERASED, COPY_ERASED});
        write_fails[newer ^ 1u] = true;
        CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
        CHECK(!repaired);
    }
}

/* S5: the other copy first, and no volume until that works. */
static void test_other_copy_first(void)
{
    bool repaired;

    for (copy_t newest = COPY_NONE; newest <= COPY_ERASED; newest++) {
        for (copy_t other = COPY_BLANK_FF; other <= COPY_FAILED; other++) {
            const bool contradicts =
                open_state(other) || (newest == COPY_ERASED && other != COPY_ERASED);

            if (!contradicts) {
                continue;
            }
            for (unsigned newer = 0; newer < RESET_RECORD_COPIES; newer++) {
                start_with(newer, (const copy_t[]){newest, other});
                if (other != COPY_UNREADABLE) {
                    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
                    CHECK(repaired && copies_equal());
                } else {
                    CHECK(check(&repaired) == RESET_VERDICT_UNSETTLED);
                    CHECK(!repaired);
                }
                CHECK(writes[newer] == 0u);

                start_with(newer, (const copy_t[]){newest, other});
                write_fails[newer ^ 1u] = true;
                CHECK(check(&repaired) == RESET_VERDICT_UNSETTLED);
                CHECK(!repaired);
                CHECK(writes[newer] == 0u);
                CHECK(!crux_framework_reset_begin(RESET_SOURCE_INPUT));
                CHECK(!crux_framework_reset_prepare());
                CHECK(writes[newer] == 0u);
            }
        }
    }
}

/* S6: an open erase wins over whatever the other copy says, and is left as it is. */
static void test_open(void)
{
    bool repaired;

    for (copy_t newest = COPY_REQUESTED; newest <= COPY_FAILED; newest++) {
        for (copy_t other = COPY_BLANK_FF; other <= COPY_FAILED; other++) {
            for (unsigned newer = 0; newer < RESET_RECORD_COPIES; newer++) {
                start_with(newer, (const copy_t[]){newest, other});
                CHECK(check(&repaired) == RESET_VERDICT_OPEN);
                CHECK(state_now() == record_of(newest).state);
                CHECK(!crux_framework_reset_begin(RESET_SOURCE_INPUT));
                CHECK(!crux_framework_reset_end(RESET_RESULT_DONE, RESET_METHOD_ACCOUNTS));
                CHECK(!crux_framework_reset_prepare());
                CHECK(!crux_framework_reset_reported());
                CHECK(writes_total == 0u);
            }
        }
    }
}

/* S7: nothing is written, and a later good read starts normally. */
static void test_damaged(void)
{
    static const copy_t pairs[][2] = {
        {COPY_DAMAGED, COPY_DAMAGED},     {COPY_UNREADABLE, COPY_UNREADABLE},
        {COPY_UNREADABLE, COPY_DAMAGED},  {COPY_DAMAGED, COPY_UNREADABLE},
        {COPY_UNREADABLE, COPY_BLANK_FF}, {COPY_BLANK_00, COPY_UNREADABLE},
    };
    bool repaired;

    for (size_t pair = 0; pair < sizeof pairs / sizeof pairs[0]; pair++) {
        start_with(0u, pairs[pair]);
        CHECK(check(&repaired) == RESET_VERDICT_DAMAGED);
        CHECK((int)state_now() == 0);
        CHECK(!crux_framework_reset_begin(RESET_SOURCE_INPUT));
        CHECK(!crux_framework_reset_prepare());
        CHECK(writes_total == 0u);
    }
    medium_works();
    place(0u, (slot_t){COPY_ENDED, 3u});
    place(1u, (slot_t){COPY_ENDED, 3u});
    read_fails[0] = true;
    read_fails[1] = true;
    CHECK(check(&repaired) == RESET_VERDICT_DAMAGED);
    medium_works();
    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
    CHECK(state_now() == RESET_STATE_ENDED);
}

/* Two valid copies whose order cannot be told: neither is trusted. */
static void test_no_order(void)
{
    bool repaired;

    medium_works();
    place(0u, (slot_t){COPY_ENDED, 9u});
    place(1u, (slot_t){COPY_REQUESTED, 9u});
    CHECK(check(&repaired) == RESET_VERDICT_DAMAGED);
    place(0u, (slot_t){COPY_ENDED, 9u});
    place(1u, (slot_t){COPY_REQUESTED, 9u + 0x80000000u});
    CHECK(check(&repaired) == RESET_VERDICT_DAMAGED);
    CHECK(writes_total == 0u);
}

static void test_sequence_wraps(void)
{
    bool repaired;

    medium_works();
    place(0u, (slot_t){COPY_STARTED, 0u});
    place(1u, (slot_t){COPY_REQUESTED, 0xffffffffu});
    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
    CHECK(state_now() == RESET_STATE_STARTED);
    CHECK(copies_equal());
}

/* A new device, two resets, and what each step leaves for the next start. */
static void test_life(void)
{
    reset_record_t record;
    bool repaired;

    start_with(0u, (const copy_t[]){COPY_BLANK_FF, COPY_BLANK_FF});
    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
    crux_framework_reset_get(&record);
    CHECK(record.number == 0u && record.reported);

    CHECK(crux_framework_reset_begin(RESET_SOURCE_INPUT));
    record = stored();
    CHECK(record.state == RESET_STATE_STARTED && record.operation == RESET_OPERATION_RESET);
    CHECK(record.source == RESET_SOURCE_INPUT && record.result == RESET_RESULT_NONE);
    CHECK(record.number == 1u && !record.reported);

    CHECK(crux_framework_reset_end(RESET_RESULT_DONE, RESET_METHOD_STORE));
    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
    crux_framework_reset_get(&record);
    CHECK(record.state == RESET_STATE_ENDED && record.source == RESET_SOURCE_INPUT);
    CHECK(record.result == RESET_RESULT_DONE && record.method == RESET_METHOD_STORE);
    CHECK(record.number == 1u && !record.reported);

    CHECK(crux_framework_reset_reported());
    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
    crux_framework_reset_get(&record);
    CHECK(record.state == RESET_STATE_ENDED && record.reported && record.number == 1u);

    CHECK(crux_framework_reset_begin(RESET_SOURCE_COMMAND));
    CHECK(crux_framework_reset_end(RESET_RESULT_FAILED, RESET_METHOD_ACCOUNTS));
    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
    crux_framework_reset_get(&record);
    CHECK(record.source == RESET_SOURCE_COMMAND && record.result == RESET_RESULT_FAILED);
    CHECK(record.number == 2u && !record.reported);
}

/* Preparation keeps the number, reports nothing, and writes only once. */
static void test_prepare(void)
{
    reset_record_t record;
    bool repaired;

    medium_works();
    place(0u, (slot_t){COPY_ERASED, 9u});
    place(1u, (slot_t){COPY_ERASED, 9u});
    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
    CHECK(crux_framework_reset_prepare());
    CHECK(copies_equal());
    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
    crux_framework_reset_get(&record);
    CHECK(record.state == RESET_STATE_PREPARED && record.operation == RESET_OPERATION_NONE);
    CHECK(record.reported && record.number == 7u);
    const unsigned before = writes_total;

    CHECK(crux_framework_reset_prepare());
    CHECK(writes_total == before);

    /* A copy that is behind is no preparation in both. */
    start_with(0u, (const copy_t[]){COPY_PREPARED, COPY_ENDED});
    write_fails[1] = true;
    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
    CHECK(!crux_framework_reset_prepare());
}

/* After a failed write of one copy the other one is not touched. */
static void test_failed_write_stops(void)
{
    reset_record_t record;
    uint8_t before[RESET_RECORD_SIZE];
    bool repaired;

    for (unsigned newer = 0; newer < RESET_RECORD_COPIES; newer++) {
        start_with(newer, (const copy_t[]){COPY_ENDED, COPY_STARTED});
        CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
        /* Both copies are equal now; the change starts with the one written before the other. */
        medium_works();
        write_fails[newer ^ 1u] = true;
        memcpy(before, medium[newer], sizeof before);
        CHECK(!crux_framework_reset_begin(RESET_SOURCE_INPUT));
        CHECK(writes[newer] == 0u);
        CHECK(memcmp(before, medium[newer], sizeof before) == 0);
        /* The record is still the old one, and the next change tries the same copy again. */
        crux_framework_reset_get(&record);
        CHECK(record.state == RESET_STATE_ENDED && record.number == 6u);
        write_fails[newer ^ 1u] = false;
        CHECK(crux_framework_reset_begin(RESET_SOURCE_INPUT));
        CHECK(copies_equal());
    }
}

/* A start that could not be written: the end still names its own operation, not the one before. An
 * operation of an earlier start cannot be ended, because nothing knows how it ended. */
static void test_end_names_its_own_reset(void)
{
    reset_record_t record;
    bool repaired;

    start_with(0u, (const copy_t[]){COPY_ENDED, COPY_ENDED});
    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
    CHECK(!crux_framework_reset_end(RESET_RESULT_DONE, RESET_METHOD_ACCOUNTS));
    write_fails[1] = true;
    CHECK(!crux_framework_reset_begin(RESET_SOURCE_INPUT));
    write_fails[1] = false;
    CHECK(crux_framework_reset_end(RESET_RESULT_FAILED, RESET_METHOD_ACCOUNTS));
    record = stored();
    CHECK(record.state == RESET_STATE_ENDED && record.number == 7u && !record.reported);
    CHECK(record.source == RESET_SOURCE_INPUT && record.result == RESET_RESULT_FAILED);

    CHECK(crux_framework_reset_begin(RESET_SOURCE_COMMAND));
    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
    CHECK(!crux_framework_reset_end(RESET_RESULT_DONE, RESET_METHOD_ACCOUNTS));
    CHECK(stored().state == RESET_STATE_STARTED);
}

/* A copy that cannot be read back after its write does not count as written. */
static void test_read_back(void)
{
    bool repaired;

    medium_works();
    place(0u, (slot_t){COPY_ENDED, 9u});
    place(1u, (slot_t){COPY_ENDED, 9u});
    CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
    read_fails[0] = true;
    read_fails[1] = true;
    CHECK(!crux_framework_reset_begin(RESET_SOURCE_INPUT));
    CHECK(writes_total == 1u);
}

/* The power fails at every byte of every write of a life. No start finds the record damaged, none
 * refuses the volume, and the record is that of the last change or of the one before it. */
static void test_power_cuts(void)
{
    enum { LAST_WRITE = 12 };
    static const size_t arrived[] = {0u, 1u, 4u, 5u, 12u, 27u, 28u, 31u, 32u};
    bool repaired;

    for (unsigned cut = 1; cut <= LAST_WRITE; cut++) {
        for (size_t bytes = 0; bytes < sizeof arrived / sizeof arrived[0]; bytes++) {
            reset_record_t record;

            start_with(0u, (const copy_t[]){COPY_BLANK_FF, COPY_BLANK_FF});
            cut_at = cut;
            cut_bytes = arrived[bytes];
            (void)crux_framework_reset_check(&repaired);
            (void)crux_framework_reset_begin(RESET_SOURCE_INPUT);
            (void)crux_framework_reset_end(RESET_RESULT_DONE, RESET_METHOD_ACCOUNTS);
            (void)crux_framework_reset_reported();
            (void)crux_framework_reset_begin(RESET_SOURCE_COMMAND);
            (void)crux_framework_reset_end(RESET_RESULT_DONE, RESET_METHOD_ACCOUNTS);
            CHECK(!powered);

            medium_works();
            CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
            CHECK(repaired && copies_equal());
            crux_framework_reset_get(&record);
            const unsigned change = (cut - 1u) / 2u; /* two writes for each change */
            const bool second = (cut - 1u) % 2u == 1u || arrived[bytes] == RESET_RECORD_SIZE;
            const unsigned done = second ? change + 1u : change;
            static const struct {
                reset_state_t state;
                uint32_t number;
                bool reported;
            } life[] = {
                {RESET_STATE_NONE, 0u, true},     {RESET_STATE_NONE, 0u, true},
                {RESET_STATE_STARTED, 1u, false}, {RESET_STATE_ENDED, 1u, false},
                {RESET_STATE_ENDED, 1u, true},    {RESET_STATE_STARTED, 2u, false},
                {RESET_STATE_ENDED, 2u, false},
            };

            CHECK(record.state == life[done].state && record.number == life[done].number &&
                  record.reported == life[done].reported);
        }
    }
}

/* A cut in the repair of S2 and S4 leaves a record that the next start repairs. */
static void test_cut_in_repair(void)
{
    static const copy_t pairs[][2] = {
        {COPY_BLANK_FF, COPY_DAMAGED}, {COPY_DAMAGED, COPY_BLANK_FF}, {COPY_ENDED, COPY_DAMAGED},
        {COPY_ENDED, COPY_STARTED},    {COPY_ERASED, COPY_REQUESTED}, {COPY_ERASED, COPY_ERASED},
    };
    bool repaired;

    for (size_t pair = 0; pair < sizeof pairs / sizeof pairs[0]; pair++) {
        for (unsigned newer = 0; newer < RESET_RECORD_COPIES; newer++) {
            for (unsigned cut = 1; cut <= 2u; cut++) {
                start_with(newer, pairs[pair]);
                cut_at = cut;
                cut_bytes = 7u;
                (void)crux_framework_reset_check(&repaired);
                medium_works();
                CHECK(check(&repaired) == RESET_VERDICT_CLOSED);
                CHECK(repaired && copies_equal());
            }
        }
    }
}

int main(void)
{
    test_unread();
    test_codec();
    test_unknown_state();
    test_blank();
    test_both_closed();
    test_closed_beside_older();
    test_erased_beside_erased();
    test_other_copy_first();
    test_open();
    test_damaged();
    test_no_order();
    test_sequence_wraps();
    test_life();
    test_prepare();
    test_failed_write_stops();
    test_end_names_its_own_reset();
    test_read_back();
    test_power_cuts();
    test_cut_in_repair();
    printf("reset record: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
