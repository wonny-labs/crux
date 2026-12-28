/* SPDX-License-Identifier: Apache-2.0 */
/* The ring of the last lines (log_file_ring.h) over a memory that a reset can cut off at any byte.
 * Whether a board's RAM keeps its bytes over a reset is a board fact. */
#include "check.h"
#include "log_file_ring.h"

#include <stdlib.h>
#include <string.h>

#define SIZE 2048u

static uint8_t memory_bytes[SIZE];
static size_t written;           /* Bytes written since the last reset. */
static size_t cut_at = SIZE_MAX; /* The reset comes before this one. */
static bool broken;
static size_t broken_below; /* Writes that start before this byte fail. */

static bool read_memory(size_t offset, void *data, size_t length)
{
    if (broken || offset > SIZE || length > SIZE - offset) {
        CHECK(broken); /* Never outside the memory. */
        return false;
    }
    memcpy(data, &memory_bytes[offset], length);
    return true;
}

static bool write_memory(size_t offset, const void *data, size_t length)
{
    const uint8_t *bytes = data;
    if (broken || offset < broken_below || offset > SIZE || length > SIZE - offset) {
        CHECK(broken || offset < broken_below);
        return false;
    }
    for (size_t index = 0; index < length; ++index, ++written) {
        if (written < cut_at) {
            memory_bytes[offset + index] = bytes[index];
        }
    }
    return true;
}

static const crux_log_file_memory_t memory = {SIZE, read_memory, write_memory};
static crux_log_file_ring_t ring;
static crux_log_file_kept_t kept;
static uint8_t copy[SIZE];

/* A reset, and the next start. */
static bool start(void)
{
    written = 0;
    cut_at = SIZE_MAX;
    memset(copy, 0xA5, sizeof(copy));
    return crux_log_file_ring_open(&ring, &memory, copy, &kept);
}

/* A power cycle: the memory holds anything. */
static void power_cycle(void)
{
    memset(memory_bytes, 0x5C, sizeof(memory_bytes));
    CHECK(start());
}

static uint32_t put(const char *text)
{
    const crux_log_record_t record = {.up_ms = 7u, .source = "app", .level = CRUX_LOG_INFO};
    return crux_log_file_ring_put(&ring, &record, NULL, text, strlen(text));
}

static char taken[4096];

/* What is kept, as "text|text|". A reset is "<text>", missing lines are "-N". */
static const char *take_all(void)
{
    crux_log_file_kept_line_t line = {0};
    size_t used = 0;
    taken[0] = '\0';
    while (crux_log_file_kept_next(&kept, &line) && used < sizeof(taken) - 600u) {
        if (line.record.dropped > 0u) {
            used += (size_t)snprintf(&taken[used], sizeof(taken) - used, "-%u|",
                                     (unsigned)line.record.dropped);
        } else {
            used += (size_t)snprintf(&taken[used], sizeof(taken) - used,
                                     line.reset ? "<%.*s>|" : "%.*s|", (int)line.length, line.text);
        }
    }
    CHECK(!crux_log_file_kept_waits(&kept));
    return taken;
}

static bool kept_is(const char *expected)
{
    if (strcmp(take_all(), expected) != 0) {
        printf("kept: %s\n", taken);
        return false;
    }
    return true;
}

static void a_memory_without_a_ring_keeps_nothing(void)
{
    power_cycle();
    CHECK(!crux_log_file_kept_waits(&kept));
    CHECK(kept_is(""));
    memset(memory_bytes, 0, sizeof(memory_bytes));
    CHECK(start() && kept_is(""));
    memset(memory_bytes, 0xFF, sizeof(memory_bytes));
    CHECK(start() && kept_is(""));
}

static void a_reset_keeps_the_lines_and_what_the_start_said(void)
{
    power_cycle();
    crux_log_file_ring_describe(&ring, "boot 7 image abc");
    CHECK(put("one") != 0u);
    CHECK(put("") != 0u);
    CHECK(put("three") != 0u);
    CHECK(start());
    CHECK(crux_log_file_kept_waits(&kept));
    CHECK(kept_is("one||three|<boot 7 image abc>|"));
}

/* A log file refuses a line with a line end in it, so none may get into the ring. */
static void what_a_start_says_has_no_control_bytes(void)
{
    static const char said[] = "boot 7\n\x1b[2J\x7f \xc3\xa9";
    char text[sizeof(said)];

    power_cycle();
    memcpy(text, said, sizeof(said));
    crux_log_file_ring_describe(&ring, text);
    CHECK(memcmp(text, said, sizeof(said)) == 0); /* The caller's text stays. */
    (void)put("one");
    CHECK(start());
    CHECK(kept_is("one|<boot 7??[2J? \xc3\xa9>|"));
}

static void every_field_of_a_line_is_kept(void)
{
    const int64_t wall = INT64_C(1798068000123);
    char source[100];
    char text[CRUX_LOG_QUEUE_ENTRY_MAX];
    crux_log_file_kept_line_t line = {0};

    power_cycle();
    memset(source, 's', sizeof(source));
    source[99] = '\0';
    memset(text, 't', sizeof(text));
    const crux_log_record_t record = {
        .up_ms = UINT64_C(0x123456789A), .source = source, .level = CRUX_LOG_ERROR};
    uint32_t seq = crux_log_file_ring_put(&ring, &record, &wall, text, sizeof(text));
    CHECK(seq != 0u);
    CHECK(start());
    CHECK(crux_log_file_kept_next(&kept, &line));
    CHECK(line.record.seq == seq);
    CHECK(line.record.up_ms == UINT64_C(0x123456789A));
    CHECK(line.record.level == CRUX_LOG_ERROR);
    CHECK(line.wall_set && line.wall_ms == wall);
    CHECK(strlen(line.record.source) == CRUX_LOG_FILE_RING_SOURCE_MAX);
    CHECK(strncmp(line.record.source, source, CRUX_LOG_FILE_RING_SOURCE_MAX) == 0);
    CHECK(line.length == sizeof(text) && memcmp(line.text, text, sizeof(text)) == 0);

    power_cycle();
    (void)put("no clock");
    CHECK(start());
    CHECK(crux_log_file_kept_next(&kept, &line) && !line.wall_set);

    /* What no line can be. */
    CHECK(crux_log_file_ring_put(&ring, &record, NULL, text, sizeof(text) + 1u) == 0u);
    CHECK(crux_log_file_ring_put(&ring, &(crux_log_record_t){0}, NULL, "x", 1u) == 0u);
}

static void a_full_ring_loses_its_oldest_lines_and_counts_them(void)
{
    char text[64];
    unsigned number = 0;
    unsigned dropped = 0;

    power_cycle();
    for (unsigned index = 1; index <= 500u; ++index) {
        (void)snprintf(text, sizeof(text), "line %u %.*s", index, (int)(index % 40u),
                       "........................................");
        CHECK(put(text) == index);
    }
    CHECK(start());
    CHECK(sscanf(take_all(), "-%u|line %u", &dropped, &number) == 2);
    CHECK(number == dropped + 1u);
    /* About 80 bytes each: more than half of the memory holds lines. */
    CHECK(number > 470u && number < 490u);
    CHECK(strstr(taken, "|line 500 ....................|<>|") != NULL);
}

static void what_a_file_holds_is_not_kept(void)
{
    power_cycle();
    (void)put("one");
    uint32_t two = put("two");
    (void)put("three");
    crux_log_file_ring_saved(&ring, two);
    crux_log_file_ring_saved(&ring, two - 1u); /* Late, and of no effect. */
    crux_log_file_ring_saved(&ring, 0u);
    CHECK(start());
    CHECK(kept_is("three|<>|"));

    /* All of them, so there is nothing to say about the reset either. */
    power_cycle();
    crux_log_file_ring_saved(&ring, put("one"));
    CHECK(start());
    CHECK(!crux_log_file_kept_waits(&kept) && kept_is(""));
    (void)put("later");
    CHECK(start());
    CHECK(kept_is("later|<>|"));
}

static void lines_stay_until_a_file_holds_them(void)
{
    /* A device that resets again before a file is written. */
    power_cycle();
    crux_log_file_ring_describe(&ring, "boot 1");
    (void)put("a");
    CHECK(start());
    (void)put("b");
    crux_log_file_ring_describe(&ring, "boot 2");
    CHECK(start());
    (void)put("c"); /* This start ends before it says anything about itself. */
    CHECK(start());
    CHECK(kept_is("a|<boot 1>|b|<boot 2>|c|<>|"));
}

static bool memory_has(const char *text)
{
    const size_t length = strlen(text);
    for (size_t index = 0; index + length <= SIZE; ++index) {
        if (memcmp(&memory_bytes[index], text, length) == 0) {
            return true;
        }
    }
    return false;
}

static void an_erased_ring_holds_nothing_and_goes_on(void)
{
    power_cycle();
    crux_log_file_ring_describe(&ring, "boot 1 of image secret");
    uint32_t first = put("the secret");
    CHECK(crux_log_file_ring_erase(&ring));
    CHECK(!memory_has("secret"));
    CHECK(put("after") > first);
    CHECK(start());
    CHECK(kept_is("after|<>|"));

    power_cycle();
    (void)put("gone");
    CHECK(crux_log_file_ring_erase(&ring));
    CHECK(start());
    CHECK(kept_is(""));
}

static void an_erase_after_a_failure_erases_or_says_that_it_did_not(void)
{
    /* A write failed, and the memory works again. */
    power_cycle();
    (void)put("the secret");
    broken = true;
    CHECK(put("two") == 0u);
    CHECK(!crux_log_file_ring_erase(&ring));
    CHECK(!crux_log_file_ring_erase(&ring)); /* Repeated: still not erased. */
    CHECK(memory_has("secret"));
    broken = false;
    CHECK(put("three") == 0u); /* What is in the memory is not known, so nothing is kept. */
    CHECK(crux_log_file_ring_erase(&ring));
    CHECK(!memory_has("secret"));
    CHECK(crux_log_file_ring_erase(&ring));
    CHECK(put("after") != 0u);
    CHECK(start());
    CHECK(kept_is("after|<>|"));

    /* The memory was not ready at the start. */
    power_cycle();
    (void)put("the secret");
    broken = true;
    CHECK(!start());
    CHECK(!crux_log_file_ring_erase(&ring));
    broken = false;
    CHECK(memory_has("secret"));
    CHECK(crux_log_file_ring_erase(&ring));
    CHECK(!memory_has("secret"));
    CHECK(put("after") != 0u);
    CHECK(start());
    CHECK(kept_is("after|<>|"));

    /* A part of it fails: the rest goes. */
    power_cycle();
    (void)put("the secret");
    broken_below = 64u;
    CHECK(!crux_log_file_ring_erase(&ring));
    broken_below = 0u;
    CHECK(!memory_has("secret"));

    /* A ring that was never opened knows no memory. */
    memset(&ring, 0, sizeof(ring));
    CHECK(!crux_log_file_ring_erase(&ring));
}

static uint32_t crc32_of(uint32_t crc, const uint8_t *bytes, size_t length)
{
    crc = ~crc;
    for (size_t bit = 0; bit < length * 8u; ++bit) {
        crc ^= (uint32_t)((bytes[bit / 8u] >> (bit % 8u)) & 1u);
        crc = (crc & 1u) != 0u ? (crc >> 1u) ^ 0xEDB88320u : crc >> 1u;
    }
    return ~crc;
}

/* An image with other limits writes a line of this kind with this source and text. source_size is
 * what the line says about its source. The bytes are those of log_file_ring.c: the lines start at
 * 200, and a line has its checksum at 4, its kind at 13 and the length of the source at 14. */
/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): named in each row of the table */
static void put_as_another_image(uint8_t kind, size_t source_length, size_t length,
                                 uint8_t source_size)
{
    char source[65] = {0};
    char text[CRUX_LOG_QUEUE_ENTRY_MAX];
    uint8_t *const line = &memory_bytes[200];
    const size_t whole = 32u + source_length + 1u + length;

    memset(source, 's', source_length);
    memset(text, 't', sizeof(text));
    const crux_log_record_t record = {.source = source, .level = CRUX_LOG_INFO};
    CHECK(crux_log_file_ring_put(&ring, &record, NULL, text, length) != 0u);
    line[13] = kind;
    line[14] = source_size;
    line[32u + source_size] = '\0';
    const uint32_t crc = crc32_of(crc32_of(0, line, 4u), &line[8], whole - 8u);
    for (size_t index = 0; index < 4u; ++index) {
        line[4u + index] = (uint8_t)(crc >> (8u * index));
    }
}

/* The file log copies a kept line into room for the longest line that this image writes. */
static void a_line_of_another_image_that_is_too_long_is_left_out_and_counted(void)
{
    static const struct {
        size_t source_length;
        size_t length;
        uint8_t kind; /* 0: a line, 1: the end of a start. */
        uint8_t source_size;
    } rows[] = {
        {64u, 512u, 0u, 0u},  /* A text of 576 bytes. */
        {64u, 512u, 0u, 63u}, /* Of 513. */
        {0u, 100u, 0u, 65u},  /* A source of 65. */
        {0u, 129u, 1u, 0u},
    };

    for (size_t row = 0; row < sizeof(rows) / sizeof(rows[0]); ++row) {
        power_cycle();
        put_as_another_image(rows[row].kind, rows[row].source_length, rows[row].length,
                             rows[row].source_size);
        (void)put("next");
        CHECK(start());
        CHECK(kept_is("-1|next|<>|"));
    }
    /* The longest that fit. */
    power_cycle();
    put_as_another_image(0u, 64u, 512u, 64u);
    crux_log_file_kept_line_t line = {0};
    CHECK(start() && crux_log_file_kept_next(&kept, &line) && line.length == 512u);
    power_cycle();
    put_as_another_image(1u, 0u, 128u, 0u);
    CHECK(start() && crux_log_file_kept_next(&kept, &line) && line.reset && line.length == 128u);
}

static void a_damaged_line_is_left_out_and_counted(void)
{
    static const char *const results[] = {"-1|two|three|<>|", "one|-1|three|<>|", "one|two|-1|<>|"};
    static const char *const texts[] = {"one", "two", "three"};

    for (size_t which = 0; which < 3u; ++which) {
        power_cycle();
        for (size_t index = 0; index < 3u; ++index) {
            (void)put(texts[index]);
        }
        for (size_t at = 0; at + 5u <= SIZE; ++at) {
            if (memcmp(&memory_bytes[at], texts[which], strlen(texts[which])) == 0) {
                memory_bytes[at] ^= 0x01u;
            }
        }
        CHECK(start());
        CHECK(kept_is(results[which]));
    }
}

/* Every single bit of the memory, one at a time: no crash, no wrong line, and the ring works on. */
static void any_damaged_bit_is_survived(void)
{
    static const char same[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    static uint8_t before[SIZE];

    power_cycle();
    for (unsigned index = 0; index < 60u; ++index) { /* Enough to go round. */
        (void)put(same);
    }
    memcpy(before, memory_bytes, SIZE);
    for (size_t bit = 0; bit < (size_t)SIZE * 8u; ++bit) {
        crux_log_file_kept_line_t line = {0};
        memcpy(memory_bytes, before, SIZE);
        memory_bytes[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));
        CHECK(start());
        while (crux_log_file_kept_next(&kept, &line)) {
            CHECK(line.record.dropped > 0u || line.reset ||
                  (line.length == strlen(same) && memcmp(line.text, same, line.length) == 0 &&
                   strcmp(line.record.source, "app") == 0));
        }
        for (unsigned index = 0; index < 40u; ++index) {
            CHECK(put("bbbbbbbbbbbbbbbbbbbb") != 0u);
        }
        CHECK(start());
        CHECK(strstr(take_all(), "bbbbbbbbbbbbbbbbbbbb|<>|") != NULL);
    }
}

static void another_layout_is_not_read(void)
{
    power_cycle();
    (void)put("one");
    /* Both copies of the head start with the layout. */
    memory_bytes[0] ^= 0xFFu;
    memory_bytes[32] ^= 0xFFu;
    CHECK(start());
    CHECK(kept_is(""));
}

/* The reset comes at every byte of every write, also when old lines make room and when the ring
 * goes round. The line of the interrupted call is there or not; every other line that was not due
 * to go is there, unchanged. */
static void a_reset_at_any_byte_leaves_whole_lines(void)
{
    static uint8_t before[SIZE];
    char last[80];
    char text[80];

    for (unsigned lines = 0; lines < 45u; ++lines) {
        power_cycle();
        for (unsigned index = 0; index <= lines; ++index) {
            (void)snprintf(text, sizeof(text), "%03u%.*s", index, (int)(index % 50u),
                           "..................................................");
            (void)put(text);
        }
        memcpy(before, memory_bytes, SIZE);
        const crux_log_file_ring_t ring_before = ring;
        (void)snprintf(last, sizeof(last), "%03u%.*s|", lines, (int)(lines % 50u),
                       "..................................................");
        for (size_t cut = 0;; ++cut) {
            memcpy(memory_bytes, before, SIZE);
            ring = ring_before;
            written = 0;
            cut_at = cut;
            (void)put("the new line");
            const bool whole = written <= cut;
            CHECK(start());
            (void)take_all();
            CHECK(strstr(taken, last) != NULL);
            CHECK(!whole || strstr(taken, "|the new line|<>|") != NULL);
            /* Lines are missing only at the front, where the oldest went. */
            const char *missing = strrchr(taken, '-');
            CHECK(missing == NULL || missing == taken);
            if (whole) {
                break;
            }
        }
    }
}

/* The same for the calls of a start: a second reset while the next start opens the ring loses no
 * line. */
static void a_reset_during_the_start_keeps_the_lines(void)
{
    static uint8_t before[SIZE];

    power_cycle();
    crux_log_file_ring_describe(&ring, "boot 7");
    (void)put("one");
    (void)put("two");
    memcpy(before, memory_bytes, SIZE);
    for (size_t cut = 0; cut < 400u; ++cut) {
        memcpy(memory_bytes, before, SIZE);
        written = 0;
        cut_at = cut;
        CHECK(crux_log_file_ring_open(&ring, &memory, copy, &kept));
        crux_log_file_ring_describe(&ring, "boot 8");
        CHECK(start());
        CHECK(strncmp(take_all(), "one|two|<", 9u) == 0);
    }
}

static void a_memory_that_fails_keeps_nothing(void)
{
    static const crux_log_file_memory_t small = {CRUX_LOG_FILE_RING_MIN - 1u, read_memory,
                                                 write_memory};
    power_cycle();
    (void)put("one");
    broken = true;
    CHECK(!start());
    CHECK(put("two") == 0u);
    crux_log_file_ring_describe(&ring, "boot 7");
    crux_log_file_ring_saved(&ring, 1u);
    CHECK(kept_is(""));
    broken = false;
    CHECK(!crux_log_file_ring_open(&ring, &small, copy, &kept));
    CHECK(put("three") == 0u);
    CHECK(kept_is(""));
}

static void random_content_is_survived(void)
{
    srand(1);
    for (unsigned round = 0; round < 20000u; ++round) {
        for (size_t index = 0; index < SIZE; index += 1u + (size_t)(rand() % 64)) {
            memory_bytes[index] = (uint8_t)rand();
        }
        CHECK(start());
        (void)take_all();
        CHECK(put("x") != 0u);
        if (round % 3u == 0u) {
            (void)put("yyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyy");
        }
    }
}

int main(void)
{
    a_memory_without_a_ring_keeps_nothing();
    a_reset_keeps_the_lines_and_what_the_start_said();
    what_a_start_says_has_no_control_bytes();
    every_field_of_a_line_is_kept();
    a_full_ring_loses_its_oldest_lines_and_counts_them();
    what_a_file_holds_is_not_kept();
    lines_stay_until_a_file_holds_them();
    an_erased_ring_holds_nothing_and_goes_on();
    an_erase_after_a_failure_erases_or_says_that_it_did_not();
    a_line_of_another_image_that_is_too_long_is_left_out_and_counted();
    a_damaged_line_is_left_out_and_counted();
    any_damaged_bit_is_survived();
    another_layout_is_not_read();
    a_reset_at_any_byte_leaves_whole_lines();
    a_reset_during_the_start_keeps_the_lines();
    a_memory_that_fails_keeps_nothing();
    random_content_is_survived();
    printf("%u checks, %u failures\n", checks, failures);
    return failures == 0u ? 0 : 1;
}
