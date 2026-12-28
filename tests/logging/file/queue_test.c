/* SPDX-License-Identifier: Apache-2.0 */
/* The part of Logging's queue that only the file log uses: one line from each message, and records
 * with a time, a level and a source. tests/cli/console_log.c covers the console's part. */
#include "check.h"
#include "logging_console_queue.h"

#include <string.h>

static crux_log_stage_t stage;
static uint8_t storage[CRUX_LOG_QUEUE_MIN];
static crux_log_queue_t queue;
static char text[CRUX_LOG_QUEUE_ENTRY_MAX + 1u];

static bool line_is(const char *message, const char *expected)
{
    crux_log_stage_begin(&stage);
    crux_log_stage_append(&stage, message, strlen(message));
    size_t length = crux_log_stage_finish_line(&stage);
    return length == strlen(expected) && memcmp(stage.bytes, expected, length) == 0;
}

static void a_message_becomes_one_line(void)
{
    CHECK(line_is("link up", "link up"));
    CHECK(line_is("link up\n", "link up"));
    CHECK(line_is("link up\r\n\r\n", "link up"));
    CHECK(line_is("a\tb", "a b"));
    CHECK(line_is("real\nup=1 err crux.access: forged", "real up=1 err crux.access: forged"));
    CHECK(line_is("colour \x1b[31m", "colour ?[31m"));
    CHECK(line_is("", ""));
    CHECK(line_is("\r\n", ""));
}

static void a_long_message_is_cut_and_marked(void)
{
    char message[CRUX_LOG_QUEUE_ENTRY_MAX + 100u];
    memset(message, 'x', sizeof(message));
    crux_log_stage_begin(&stage);
    crux_log_stage_append(&stage, message, sizeof(message));
    size_t length = crux_log_stage_finish_line(&stage);
    CHECK(length > 500u && length <= CRUX_LOG_QUEUE_ENTRY_MAX);
    CHECK(length > 4u && memcmp(&stage.bytes[length - 4u], "x...", 4u) == 0);
    CHECK(memchr(stage.bytes, '\n', length) == NULL);
}

static bool put(uint64_t up_ms, const char *source, uint8_t level, const char *message)
{
    const crux_log_record_t record = {.up_ms = up_ms, .source = source, .level = level};
    return crux_log_queue_put_record(&queue, &record, message, strlen(message));
}

static void a_record_keeps_its_number_in_the_ring(void)
{
    const crux_log_record_t in = {.source = "net", .seq = 0xFEDCBA98u};
    crux_log_record_t out = {0};
    size_t length = 0;
    CHECK(crux_log_queue_init(&queue, storage, sizeof(storage)));
    CHECK(crux_log_queue_put_record(&queue, &in, "a", 1u));
    CHECK(crux_log_queue_get_record(&queue, &out, text, sizeof(text), &length));
    CHECK(out.seq == in.seq);
}

static bool next_is(uint64_t up_ms, const char *source, uint8_t level, const char *message)
{
    crux_log_record_t record = {0};
    size_t length = 0;
    if (!crux_log_queue_get_record(&queue, &record, text, sizeof(text), &length)) {
        return false;
    }
    return record.dropped == 0u && record.up_ms == up_ms && record.source == source &&
           record.level == level && length == strlen(message) && memcmp(text, message, length) == 0;
}

static bool next_is_dropped(uint32_t count)
{
    crux_log_record_t record = {0};
    size_t length = 1;
    return crux_log_queue_get_record(&queue, &record, text, sizeof(text), &length) &&
           record.dropped == count && length == 0u;
}

static bool is_empty(void)
{
    crux_log_record_t record;
    size_t length = 0;
    return !crux_log_queue_get_record(&queue, &record, text, sizeof(text), &length);
}

static void a_record_keeps_its_time_level_and_source(void)
{
    static const char network[] = "crux.network";
    static const char ssh[] = "crux.ssh";
    CHECK(crux_log_queue_init(&queue, storage, sizeof(storage)));
    CHECK(is_empty());
    /* More rounds than the storage holds, so that records also cross its end. */
    for (uint64_t round = 0; round < 200u; ++round) {
        CHECK(put(0x123456789AULL + round, network, 3u, "link up"));
        CHECK(put(0x123456789AULL + round, ssh, 1u, ""));
        CHECK(next_is(0x123456789AULL + round, network, 3u, "link up"));
        CHECK(next_is(0x123456789AULL + round, ssh, 1u, ""));
        CHECK(is_empty());
    }
}

static void a_drop_is_reported_where_the_gap_is(void)
{
    static const char source[] = "s";
    char longest[CRUX_LOG_QUEUE_ENTRY_MAX + 2u];
    memset(longest, 'x', sizeof(longest) - 1u);
    longest[sizeof(longest) - 1u] = '\0';
    CHECK(crux_log_queue_init(&queue, storage, sizeof(storage)));
    CHECK(!put(1u, source, 3u, longest)); /* One byte too long, so dropped. */
    longest[CRUX_LOG_QUEUE_ENTRY_MAX] = '\0';
    CHECK(next_is_dropped(1u));
    CHECK(is_empty());

    CHECK(put(1u, source, 3u, longest));
    CHECK(!put(2u, source, 3u, longest));
    CHECK(!put(3u, source, 3u, longest));
    crux_log_queue_add_dropped(&queue, 5u); /* Lost in the shared buffer. */
    CHECK(put(4u, source, 3u, "after"));
    CHECK(next_is(1u, source, 3u, longest));
    CHECK(next_is_dropped(7u));
    CHECK(next_is(4u, source, 3u, "after"));
    CHECK(is_empty());

    /* The smallest queue holds a count and a longest text. */
    crux_log_queue_add_dropped(&queue, UINT32_MAX);
    crux_log_queue_add_dropped(&queue, 2u);
    CHECK(put(5u, source, 3u, longest));
    CHECK(next_is_dropped(UINT32_MAX));
    CHECK(next_is(5u, source, 3u, longest));
}

int main(void)
{
    (void)setvbuf(stdout, NULL, _IONBF, 0);
    a_message_becomes_one_line();
    a_long_message_is_cut_and_marked();
    a_record_keeps_its_time_level_and_source();
    a_record_keeps_its_number_in_the_ring();
    a_drop_is_reported_where_the_gap_is();
    printf("log_file_queue: %u checks, %u failures\n", checks, failures);
    return failures == 0u ? 0 : 1;
}
