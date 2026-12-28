/* SPDX-License-Identifier: Apache-2.0 */

/* The crash record (framework/src/crash_record.h) over an area in this file that can lose power at
 * every byte: whatever a reset leaves, a part reads back exactly as it was written or not at all.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "crash_record.h"

#define AREA 2048u
#define ROOM (AREA - CRASH_DUMP_AT)
#define NO_LIMIT SIZE_MAX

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

static uint8_t area[AREA + 1u]; /* one byte more, which nothing may touch */
static size_t left = NO_LIMIT;  /* bytes that are still written before the reset */
static size_t written;
static bool broken; /* every write fails */

static bool memory_read(size_t offset, uint8_t *bytes, size_t size)
{
    CHECK(offset <= AREA && size <= AREA - offset);
    memcpy(bytes, &area[offset], size);
    return true;
}

static bool memory_write(size_t offset, const uint8_t *bytes, size_t size)
{
    CHECK(offset <= AREA && size <= AREA - offset);
    if (broken) {
        return false;
    }
    for (size_t index = 0; index < size && left > 0u; index++) {
        area[offset + index] = bytes[index];
        written++;
        if (left != NO_LIMIT) {
            left--;
        }
    }
    return true;
}

static const crash_memory_t memory = {AREA, memory_read, memory_write};

static crash_cause_t sample_cause(uint32_t seed)
{
    crash_cause_t cause;

    memset(&cause, 0, sizeof cause);
    cause.reason = 25u + seed;
    cause.uptime_ms = 123456u + seed;
    cause.sequence = 7u + seed;
    cause.registers_valid = true;
    for (size_t index = 0; index < CRASH_REG_COUNT; index++) {
        cause.registers[index] = 0x80001000u + (uint32_t)index * 0x01010101u + seed;
    }
    (void)snprintf(cause.name, sizeof cause.name, "worker-%lu", (unsigned long)seed);
    (void)snprintf(cause.image, sizeof cause.image, "commit-%lu-config", (unsigned long)seed);
    return cause;
}

static crash_status_t sample_status(uint32_t seed)
{
    return (crash_status_t){0x00008200u + seed, 0x40000000u, 0xe000ed34u, 0xdead0000u + seed};
}

static uint8_t dump_byte(size_t index, uint32_t seed)
{
    return (uint8_t)(index * 31u + (index >> 8) + seed);
}

/* What a record holds: its values follow from the seed, and its dump has size bytes. */
typedef struct {
    uint32_t seed;
    size_t size;
} sample_t;

/* A whole record, the dump in pieces of uneven length. */
static void write_record(sample_t sample)
{
    const uint32_t seed = sample.seed;
    const size_t size = sample.size;
    crash_writer_t writer;
    const crash_cause_t cause = sample_cause(seed);
    const crash_status_t status = sample_status(seed);
    uint8_t piece[97];

    (void)crux_framework_crash_begin(&writer, &memory);
    crux_framework_crash_put_cause(&writer, &cause);
    for (size_t at = 0; at < size;) {
        size_t take = 1u + at % sizeof piece;

        if (take > size - at) {
            take = size - at;
        }
        for (size_t index = 0; index < take; index++) {
            piece[index] = dump_byte(at + index, seed);
        }
        crux_framework_crash_put_dump(&writer, piece, take);
        at += take;
    }
    crux_framework_crash_end_dump(&writer);
    crux_framework_crash_put_status(&writer, &status);
}

static bool same_cause(const crash_cause_t *a, const crash_cause_t *b)
{
    return a->reason == b->reason && a->uptime_ms == b->uptime_ms && a->sequence == b->sequence &&
           a->registers_valid == b->registers_valid &&
           memcmp(a->registers, b->registers, sizeof a->registers) == 0 &&
           strcmp(a->name, b->name) == 0 && strcmp(a->image, b->image) == 0;
}

static bool same_status(const crash_status_t *a, const crash_status_t *b)
{
    return a->cfsr == b->cfsr && a->hfsr == b->hfsr && a->mmfar == b->mmfar && a->bfar == b->bfar;
}

static bool dump_is(sample_t sample)
{
    for (size_t index = 0; index < sample.size; index++) {
        if (area[CRASH_DUMP_AT + index] != dump_byte(index, sample.seed)) {
            return false;
        }
    }
    return true;
}

static crash_report_t read_area(void)
{
    crash_report_t report;

    memset(&report, 0xa5, sizeof report);
    crux_framework_crash_read(&memory, &report);
    return report;
}

static void reset_area(uint8_t fill)
{
    memset(area, fill, sizeof area);
    left = NO_LIMIT;
    written = 0u;
    broken = false;
}

static void whole_record_reads_back(void)
{
    const crash_cause_t cause = sample_cause(1u);
    const crash_status_t status = sample_status(1u);

    reset_area(0x5a);
    write_record((sample_t){1u, 700u});
    const crash_report_t report = read_area();

    CHECK(report.cause_valid && same_cause(&report.cause, &cause));
    CHECK(report.status_valid && same_status(&report.status, &status));
    CHECK(report.dump_valid && report.dump_stored == 700u && report.dump_full == 700u);
    CHECK(dump_is((sample_t){1u, 700u}));
    CHECK(area[AREA] == 0x5a);
}

static void layout_is_fixed(void)
{
    /* scripts/crash_dump.py reads these places. */
    reset_area(0x00);
    write_record((sample_t){1u, 10u});
    CHECK(memcmp(area, "CRD1", 4u) == 0);
    CHECK(area[8] == (uint8_t)CRASH_CAUSE_SIZE && area[9] == (uint8_t)(CRASH_CAUSE_SIZE >> 8));
    CHECK(area[20] == CRASH_STATUS_SIZE);
    CHECK(area[32] == 10u && area[40] == 10u);
    CHECK(area[CRASH_CAUSE_AT] == 26u); /* the reason */
    CHECK(strcmp((const char *)&area[CRASH_CAUSE_AT + 84u], "worker-1") == 0);
    CHECK(strcmp((const char *)&area[CRASH_CAUSE_AT + 116u], "commit-1-config") == 0);
    CHECK(area[CRASH_STATUS_AT] == 0x01u && area[CRASH_STATUS_AT + 1u] == 0x82u);
}

static void random_or_blank_area_has_nothing(void)
{
    uint32_t state = 1u;

    for (unsigned round = 0; round < 300u; round++) {
        reset_area(round == 0u ? 0x00 : 0xff);
        if (round > 1u) {
            for (size_t index = 0; index < AREA; index++) {
                state = state * 1103515245u + 12345u;
                area[index] = (uint8_t)(state >> 16);
            }
        }
        const crash_report_t report = read_area();

        CHECK(!report.cause_valid && !report.status_valid && !report.dump_valid);
    }
}

/* A reset after every byte that a new record writes over an old one. */
static void reset_at_every_byte(void)
{
    const crash_cause_t old_cause = sample_cause(1u);
    const crash_cause_t new_cause = sample_cause(2u);
    const crash_status_t old_status = sample_status(1u);
    const crash_status_t new_status = sample_status(2u);
    size_t whole;

    reset_area(0x00);
    write_record((sample_t){1u, 300u});
    written = 0u;
    write_record((sample_t){2u, 500u});
    whole = written;
    for (size_t cut = 0; cut <= whole; cut++) {
        reset_area(0x00);
        write_record((sample_t){1u, 300u});
        left = cut;
        write_record((sample_t){2u, 500u});
        left = NO_LIMIT;

        const crash_report_t report = read_area();
        const bool old = report.cause_valid && same_cause(&report.cause, &old_cause);

        CHECK(!report.cause_valid || old || same_cause(&report.cause, &new_cause));
        CHECK(!report.status_valid || same_status(&report.status, &old_status) ||
              same_status(&report.status, &new_status));
        if (report.dump_valid) {
            CHECK((report.dump_stored == 300u && dump_is((sample_t){1u, 300u})) ||
                  (report.dump_stored == 500u && dump_is((sample_t){2u, 500u})));
        }
        /* Never the cause of one fault with the dump or the status of another. */
        if (report.cause_valid && !old) {
            CHECK(!report.dump_valid || report.dump_stored == 500u);
            CHECK(!report.status_valid || same_status(&report.status, &new_status));
        }
        /* The cause is stored before the first byte of the dump. */
        if (memcmp(&area[CRASH_DUMP_AT], (uint8_t[]){dump_byte(0u, 2u)}, 1u) == 0) {
            CHECK(report.cause_valid && !old);
        }
    }
    const crash_report_t last = read_area();

    CHECK(last.cause_valid && last.status_valid && last.dump_valid && last.dump_stored == 500u);
}

static void damaged_byte_invalidates_its_part(void)
{
    static const struct {
        size_t from;
        size_t to;
        int part;
    } ranges[] = {
        {0u, 4u, 3},
        {4u, 16u, 0},
        {16u, 28u, 1},
        {28u, 44u, 2},
        {CRASH_CAUSE_AT, CRASH_CAUSE_AT + CRASH_CAUSE_SIZE, 0},
        {CRASH_STATUS_AT, CRASH_STATUS_AT + CRASH_STATUS_SIZE, 1},
        {CRASH_DUMP_AT, CRASH_DUMP_AT + 200u, 2},
    };

    for (size_t range = 0; range < sizeof ranges / sizeof ranges[0]; range++) {
        for (size_t at = ranges[range].from; at < ranges[range].to; at++) {
            reset_area(0x00);
            write_record((sample_t){1u, 200u});
            area[at] ^= 0x10u;
            const crash_report_t report = read_area();
            const int part = ranges[range].part;

            CHECK(report.cause_valid == (part != 0 && part != 3));
            CHECK(report.status_valid == (part != 1 && part != 3));
            CHECK(report.dump_valid == (part != 2 && part != 3));
        }
    }
}

static void dump_that_does_not_fit_is_cut(void)
{
    static const size_t sizes[] = {ROOM - 1u, ROOM, ROOM + 1u, ROOM + 5000u};

    for (size_t index = 0; index < sizeof sizes / sizeof sizes[0]; index++) {
        const size_t stored = sizes[index] < ROOM ? sizes[index] : ROOM;

        reset_area(0x5a);
        write_record((sample_t){3u, sizes[index]});
        const crash_report_t report = read_area();

        CHECK(report.cause_valid && report.status_valid && report.dump_valid);
        CHECK(report.dump_stored == stored && report.dump_full == sizes[index]);
        CHECK(dump_is((sample_t){3u, stored}));
        CHECK(area[AREA] == 0x5a);
    }
}

static void unfinished_dump_does_not_read(void)
{
    crash_writer_t writer;
    const crash_cause_t cause = sample_cause(1u);

    reset_area(0x00);
    write_record((sample_t){2u, 100u});
    CHECK(crux_framework_crash_begin(&writer, &memory));
    CHECK(!read_area().cause_valid && !read_area().dump_valid && !read_area().status_valid);
    crux_framework_crash_put_cause(&writer, &cause);
    crux_framework_crash_put_dump(&writer, (const uint8_t *)"ZE", 2u);
    const crash_report_t report = read_area();

    CHECK(report.cause_valid && same_cause(&report.cause, &cause));
    CHECK(!report.dump_valid && !report.status_valid);
    crux_framework_crash_end_dump(&writer);
    /* Nothing changes a sealed dump. */
    crux_framework_crash_put_dump(&writer, (const uint8_t *)"later", 5u);
    crux_framework_crash_end_dump(&writer);
    CHECK(read_area().dump_valid && read_area().dump_stored == 2u);
}

/* The PC reads the dump as one stream, so a gap would shift all that follows. */
static void no_gap_after_a_failed_write(void)
{
    crash_writer_t writer;

    reset_area(0x00);
    CHECK(crux_framework_crash_begin(&writer, &memory));
    crux_framework_crash_put_dump(&writer, (const uint8_t *)"one", 3u);
    broken = true;
    crux_framework_crash_put_dump(&writer, (const uint8_t *)"two", 3u);
    broken = false;
    crux_framework_crash_put_dump(&writer, (const uint8_t *)"three", 5u);
    crux_framework_crash_end_dump(&writer);
    const crash_report_t report = read_area();

    CHECK(report.dump_valid && report.dump_stored == 3u && report.dump_full == 11u);
}

static void long_texts_are_cut(void)
{
    crash_writer_t writer;
    crash_cause_t cause = sample_cause(1u);

    reset_area(0x00);
    memset(cause.name, 'n', sizeof cause.name);
    memset(cause.image, 'i', sizeof cause.image);
    CHECK(crux_framework_crash_begin(&writer, &memory));
    crux_framework_crash_put_cause(&writer, &cause);
    const crash_report_t report = read_area();

    CHECK(report.cause_valid);
    CHECK(strlen(report.cause.name) == CRASH_NAME_SIZE - 1u);
    CHECK(strlen(report.cause.image) == CRASH_IMAGE_SIZE - 1u);
}

static void small_area_and_failing_writes(void)
{
    const crash_memory_t small = {CRASH_AREA_MIN - 1u, memory_read, memory_write};
    crash_writer_t writer;
    const crash_cause_t cause = sample_cause(1u);
    const crash_status_t status = sample_status(1u);
    crash_report_t report;

    reset_area(0x00);
    CHECK(!crux_framework_crash_begin(&writer, &small));
    crux_framework_crash_put_cause(&writer, &cause);
    crux_framework_crash_put_dump(&writer, (const uint8_t *)"ZE", 2u);
    crux_framework_crash_end_dump(&writer);
    crux_framework_crash_put_status(&writer, &status);
    CHECK(written == 0u);
    crux_framework_crash_read(&small, &report);
    CHECK(!report.cause_valid && !report.dump_valid && !report.status_valid);

    broken = true;
    CHECK(!crux_framework_crash_begin(&writer, &memory));
    CHECK(!crux_framework_crash_erase(&memory));
}

static void erase_leaves_no_byte(void)
{
    reset_area(0x00);
    write_record((sample_t){1u, ROOM});
    CHECK(crux_framework_crash_erase(&memory));
    for (size_t index = 0; index < AREA; index++) {
        if (area[index] != 0u) {
            CHECK(!"a byte is left");
            break;
        }
    }
    CHECK(!read_area().cause_valid);
}

static void lines_for_the_log(void)
{
    char text[256];
    crash_report_t report;

    memset(&report, 0, sizeof report);
    report.cause = sample_cause(1u);
    report.cause.registers[CRASH_REG_R0] = 0x5ec5e700u;
    report.cause.registers[CRASH_REG_PC] = 0x60012344u;
    report.cause.registers[CRASH_REG_LR] = 0x60012301u;
    report.cause.registers[CRASH_REG_XPSR] = 0x61000003u;
    report.status = sample_status(0u);
    report.dump_stored = 100u;
    report.dump_full = 100u;
    for (unsigned line = 0; line <= CRASH_LINES; line++) {
        CHECK(!crux_framework_crash_line(&report, line, text, sizeof text));
    }

    report.cause_valid = true;
    report.status_valid = true;
    report.dump_valid = true;
    CHECK(crux_framework_crash_line(&report, 0u, text, sizeof text));
    CHECK(strcmp(text, "last crash reason=26 thread=worker-1 pc=0x60012344 lr=0x60012301 "
                       "exception=3 uptime_ms=123457") == 0);
    CHECK(crux_framework_crash_line(&report, 1u, text, sizeof text));
    CHECK(strcmp(text, "last crash cfsr=0x00008200 hfsr=0x40000000 mmfar=0xe000ed34 "
                       "bfar=0xdead0000") == 0);
    CHECK(crux_framework_crash_line(&report, 2u, text, sizeof text));
    CHECK(strcmp(text, "last crash image=commit-1-config") == 0);
    CHECK(crux_framework_crash_line(&report, 3u, text, sizeof text));
    CHECK(strcmp(text, "last crash dump=100 bytes in RAM") == 0);
    CHECK(!crux_framework_crash_line(&report, 4u, text, sizeof text));

    report.dump_full = 140u;
    CHECK(crux_framework_crash_line(&report, 3u, text, sizeof text));
    CHECK(strcmp(text, "last crash dump=100 bytes in RAM, cut from 140") == 0);

    /* The rest belongs to the cause: without it nobody can say which fault it was. */
    report.cause_valid = false;
    CHECK(!crux_framework_crash_line(&report, 1u, text, sizeof text));
    CHECK(!crux_framework_crash_line(&report, 3u, text, sizeof text));

    report.cause_valid = true;
    report.cause.registers_valid = false;
    report.cause.name[0] = '\0';
    CHECK(crux_framework_crash_line(&report, 0u, text, sizeof text));
    CHECK(strcmp(text, "last crash reason=26 thread=unknown registers=none uptime_ms=123457") == 0);

    /* The name comes from memory that can be damaged, and a log line takes no control byte. */
    (void)snprintf(report.cause.name, sizeof report.cause.name, "a\nb\x80\x1b c");
    CHECK(crux_framework_crash_line(&report, 0u, text, sizeof text));
    CHECK(strncmp(text, "last crash reason=26 thread=a?b??_c ", 36u) == 0);

    memset(text, 'x', sizeof text);
    CHECK(crux_framework_crash_line(&report, 0u, text, 10u));
    CHECK(strcmp(text, "last cras") == 0);
}

/* The count of the starts that began to store the record in a file. It is written while the record
 * stands, and a new record keeps it: a crash while storing writes one. */
static void attempts_outlive_a_new_record(void)
{
    crash_report_t report;

    memset(area, 0xa5, sizeof area);
    CHECK(crux_framework_crash_attempts(&memory) == 0u);
    memset(area, 0, sizeof area);
    CHECK(crux_framework_crash_attempts(&memory) == 0u);

    write_record((sample_t){1u, 100u});
    CHECK(crux_framework_crash_set_attempts(&memory, 1u));
    CHECK(crux_framework_crash_attempts(&memory) == 1u);
    crux_framework_crash_read(&memory, &report);
    CHECK(report.cause_valid && report.status_valid && report.dump_valid);

    write_record((sample_t){2u, 100u});
    CHECK(crux_framework_crash_attempts(&memory) == 1u);
    CHECK(crux_framework_crash_set_attempts(&memory, 2u));
    CHECK(crux_framework_crash_attempts(&memory) == 2u);
    CHECK(crux_framework_crash_set_attempts(&memory, 0u));
    CHECK(crux_framework_crash_attempts(&memory) == 0u);

    /* A damaged count is no count. */
    CHECK(crux_framework_crash_set_attempts(&memory, 1u));
    for (size_t index = 0; index < 4u; index++) {
        area[CRASH_ATTEMPTS_AT + index] ^= 0x10u;
        CHECK(crux_framework_crash_attempts(&memory) == 0u);
        area[CRASH_ATTEMPTS_AT + index] ^= 0x10u;
    }

    /* The caller must not start what it cannot count. */
    broken = true;
    CHECK(!crux_framework_crash_set_attempts(&memory, 2u));
    broken = false;
    left = 0u;
    CHECK(!crux_framework_crash_set_attempts(&memory, 2u));
    left = NO_LIMIT;
}

static void dropped_dump_leaves_the_cause(void)
{
    crash_report_t report;

    write_record((sample_t){1u, 300u});
    CHECK(crux_framework_crash_drop_dump(&memory));
    crux_framework_crash_read(&memory, &report);
    CHECK(report.cause_valid && report.status_valid && !report.dump_valid);
    for (size_t at = CRASH_DUMP_AT; at < AREA; at++) {
        CHECK(area[at] == 0u);
    }

    /* A reset in between leaves no dump that reads. */
    for (size_t limit = 1u; limit < 400u; limit += 7u) {
        write_record((sample_t){1u, 300u});
        left = limit;
        (void)crux_framework_crash_drop_dump(&memory);
        left = NO_LIMIT;
        crux_framework_crash_read(&memory, &report);
        CHECK(report.cause_valid && !report.dump_valid);
    }
    write_record((sample_t){1u, 300u});
    broken = true;
    CHECK(!crux_framework_crash_drop_dump(&memory));
    broken = false;
}

/* The text that stands beside the record in a file. */
static void text_for_the_file(void)
{
    crash_report_t report;
    crash_text_t text;
    char wanted[CRASH_TEXT_SIZE];

    write_record((sample_t){1u, 100u});
    crux_framework_crash_read(&memory, &report);
    report.cause.registers[CRASH_REG_PC] = 0x60012344u;
    report.cause.registers[CRASH_REG_LR] = 0x60012301u;
    report.cause.registers[CRASH_REG_XPSR] = 0x01000003u;
    crux_framework_crash_text(&report, &text);
    (void)snprintf(wanted, sizeof wanted,
                   "crux crash record 1\nreason=26 pc=0x60012344 lr=0x60012301\n"
                   "image=commit-1-config\n"
                   "sequence=8 uptime_ms=123457 dump=100 full=100 crc32=0x%08lx\n"
                   "thread=worker-1 exception=3\n"
                   "cfsr=0x00008201 hfsr=0x40000000 mmfar=0xe000ed34 bfar=0xdead0001\nend\n",
                   (unsigned long)report.dump_checksum);
    CHECK(strcmp(text.text, wanted) == 0);
    CHECK(text.length == strlen(wanted));
    CHECK(strncmp(&text.text[text.place], "sequence=", 9u) == 0);
    CHECK(strncmp(&text.text[text.crash], "thread=", 7u) == 0);

    /* Without an address the thread tells one place from another. */
    report.cause.registers[CRASH_REG_PC] = 0u;
    report.status_valid = false;
    report.dump_valid = false;
    crux_framework_crash_text(&report, &text);
    CHECK(strcmp(text.text, "crux crash record 1\nreason=26 pc=none lr=0x60012301 thread=worker-1\n"
                            "image=commit-1-config\nsequence=8 uptime_ms=123457 dump=none\n"
                            "thread=worker-1 exception=3\nend\n") == 0);
    report.cause.registers_valid = false;
    crux_framework_crash_text(&report, &text);
    CHECK(strcmp(text.text, "crux crash record 1\nreason=26 pc=none thread=worker-1\n"
                            "image=commit-1-config\nsequence=8 uptime_ms=123457 dump=none\n"
                            "thread=worker-1 registers=none\nend\n") == 0);

    /* A name with a line end makes no line of its own. */
    (void)snprintf(report.cause.name, sizeof report.cause.name, "a\nend\n");
    crux_framework_crash_text(&report, &text);
    CHECK(strstr(text.text, "thread=a?end? registers=none\nend\n") != NULL);

    /* The longest one fits. */
    memset(&report, 0xff, sizeof report);
    report.cause_valid = report.status_valid = report.dump_valid = true;
    report.cause.registers_valid = true;
    memset(report.cause.name, 'n', sizeof report.cause.name - 1u);
    report.cause.name[sizeof report.cause.name - 1u] = '\0';
    memset(report.cause.image, 'i', sizeof report.cause.image - 1u);
    report.cause.image[sizeof report.cause.image - 1u] = '\0';
    crux_framework_crash_text(&report, &text);
    CHECK(strcmp(&text.text[text.length - 5u], "\nend\n") == 0);
}

/* No general register may reach the text: it can hold a secret. */
static void text_holds_no_general_register(void)
{
    static const unsigned shown[] = {CRASH_REG_PC, CRASH_REG_LR, CRASH_REG_XPSR};
    crash_report_t report;
    crash_text_t text;

    write_record((sample_t){1u, 100u});
    crux_framework_crash_read(&memory, &report);
    crux_framework_crash_text(&report, &text);
    for (unsigned index = 0; index < CRASH_REG_COUNT; index++) {
        char value[16];

        if (index == shown[0] || index == shown[1] || index == shown[2]) {
            continue;
        }
        (void)snprintf(value, sizeof value, "%08lx", (unsigned long)report.cause.registers[index]);
        CHECK(strstr(text.text, value) == NULL);
    }
}

int main(void)
{
    whole_record_reads_back();
    layout_is_fixed();
    random_or_blank_area_has_nothing();
    reset_at_every_byte();
    damaged_byte_invalidates_its_part();
    dump_that_does_not_fit_is_cut();
    unfinished_dump_does_not_read();
    no_gap_after_a_failed_write();
    long_texts_are_cut();
    small_area_and_failing_writes();
    erase_leaves_no_byte();
    lines_for_the_log();
    attempts_outlive_a_new_record();
    dropped_dump_leaves_the_cause();
    text_for_the_file();
    text_holds_no_general_register();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
