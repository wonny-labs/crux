/* SPDX-License-Identifier: Apache-2.0 */
/* The whole path: emit, the ring, the drain, the log and the store over the in-memory File fake.
 * Build with the same CRUX_SECURITY_EVENT_STORE_FILE_BYTES and _FILES as the store. */
#include "event_test.h"
#include "fake_file.h"

#include <crux/security_event_store.h>

#include <pthread.h>
#include <time.h>

#define ROOT ((crux_file_root_t)1)
#define FILES ((uint32_t)CRUX_SECURITY_EVENT_STORE_FILES)
#define FILE_BYTES ((uint64_t)CRUX_SECURITY_EVENT_STORE_FILE_BYTES)
#define CONTENT_MAX (64u * 1024u)

static char content[CONTENT_MAX];

static void name_of(uint32_t number, char *name, size_t capacity)
{
    (void)snprintf(name, capacity, "events-%010lu.log", (unsigned long)number);
}

static bool read_number(uint32_t number)
{
    char name[64];
    crux_file_t *file = NULL;
    size_t count = 0;
    name_of(number, name, sizeof(name));
    content[0] = '\0';
    if (crux_file_open_at(ROOT, name, CRUX_FILE_READ, &file) != CRUX_FILE_OK) {
        return false;
    }
    bool ok = crux_file_read(file, content, sizeof(content) - 1u, &count) == CRUX_FILE_OK;
    content[ok ? count : 0] = '\0';
    (void)crux_file_close(&file);
    return ok;
}

static void boot_with_store(void)
{
    event_test_boot();
    crux_file_fake_reset();
    CHECK(crux_file_fake_bind_root(ROOT, "/volume/events") == CRUX_FILE_OK);
    CHECK(crux_security_event_store_attach(ROOT) == CRUX_OK);
}

/* Criterion 2: one line in the current file, and the same line in the log. */
static void an_event_reaches_the_file_and_the_log(void)
{
    boot_with_store();
    event_test_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, CRUX_SECURITY_EVENT_DENIED,
                    "operator", "config.save");
    CHECK(event_test_drain_all() == 1u);
    CHECK(event_test_line_count() == 1u);
    CHECK(read_number(1));
    char expected[CRUX_LOG_TEXT_MAX + 2];
    (void)snprintf(expected, sizeof(expected), "%s\n", event_test_last_line());
    CHECK(strcmp(content, expected) == 0);
    CHECK(strncmp(content, "evt=access.login_failed seq=1 ", 30) == 0);
    /* Each field kind is in the stored line (criterion 8 pairs this with the secret suite). */
    CHECK(strstr(content, " chan=web ") != NULL);
    CHECK(strstr(content, " src=192.0.2.7 ") != NULL);
    CHECK(strstr(content, " user=operator ") != NULL);
    CHECK(strstr(content, " subj=config.save ") != NULL);
    CHECK(strstr(content, " res=denied\n") != NULL);
    CHECK(event_test_stats().sink_errors == 0u);
}

/* The field kinds that the first case does not reach: a wall time, an IPv6 source and an event.lost
 * report. The files hold exactly the log's lines, each with a line feed. */
static void wall_time_ipv6_and_loss_lines_are_stored_as_logged(void)
{
    static const crux_security_event_t ipv6 = {
        .id = CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED,
        .result = CRUX_SECURITY_EVENT_DENIED,
        .channel = 3,
        .source_length = 8,
        .source = {0x20, 0x01, 0x0d, 0xb8, 0x00, 0x01, 0x00, 0x02},
        .user = "operator",
    };
    boot_with_store();
    event_test_wall_set(1767225600, 0, CRUX_REALTIME_SOURCE_EXTERNAL, true, true);
    crux_security_event_emit(&ipv6);
    crux_security_event_emit(NULL); /* Refused, so the drain reports a loss. */
    crux_security_event_emit(&ipv6);
    CHECK(event_test_drain_all() == 3u);
    CHECK(read_number(1));
    static char expected[CONTENT_MAX];
    expected[0] = '\0';
    for (size_t index = 0; index < event_test_line_count(); ++index) {
        (void)strncat(expected, event_test_line(index)->text,
                      sizeof(expected) - strlen(expected) - 2u);
        (void)strncat(expected, "\n", 2u);
    }
    CHECK(strcmp(content, expected) == 0);
    /* The report takes the next number when it is written, ahead of the pending records. */
    CHECK(strncmp(content, "evt=event.lost seq=3 up=1000 wall=1767225600 clock=ext count=1 ", 63) ==
          0);
    CHECK(strstr(content, "\nevt=access.login_failed seq=1 up=1000 wall=1767225600 clock=ext "
                          "chan=ssh src=2001:db8:1:2::/64 user=operator res=denied\n") != NULL);
    CHECK(event_test_stats().sink_errors == 0u);
}

static void emit_and_drain_one(void)
{
    event_test_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, CRUX_SECURITY_EVENT_DENIED,
                    "operator", NULL);
    CHECK(event_test_drain_all() == 1u);
}

/* Criterion 6: each failure leaves the emitter and the log as they were, raises sink_errors, and
 * the next line after the cause is gone is stored. */
static void a_root_that_is_not_bound_is_counted_until_it_is(void)
{
    event_test_boot();
    crux_file_fake_reset();
    CHECK(crux_security_event_store_attach(ROOT) == CRUX_OK);
    emit_and_drain_one();
    emit_and_drain_one();
    crux_security_event_stats_t stats = event_test_stats();
    CHECK(stats.emitted == 2u && stats.dropped == 0u);
    CHECK(stats.delivered == 2u);
    CHECK(stats.sink_errors == 2u);
    CHECK(event_test_line_count() == 2u);
    CHECK(crux_file_fake_bind_root(ROOT, "/volume/events") == CRUX_FILE_OK);
    emit_and_drain_one();
    CHECK(event_test_stats().sink_errors == 2u);
    CHECK(read_number(1));
    CHECK(strstr(content, " seq=3 ") != NULL);
    CHECK(strstr(content, " seq=1 ") == NULL);
}

static void a_full_volume_is_counted_until_there_is_room(void)
{
    boot_with_store();
    emit_and_drain_one();
    crux_file_fake_set_capacity(0);
    emit_and_drain_one();
    crux_security_event_stats_t stats = event_test_stats();
    CHECK(stats.sink_errors == 1u);
    CHECK(stats.delivered == 2u);
    CHECK(event_test_line_count() == 2u);
    crux_file_fake_set_capacity(UINT64_MAX);
    emit_and_drain_one();
    CHECK(event_test_stats().sink_errors == 1u);
    CHECK(read_number(1));
    CHECK(strstr(content, " seq=1 ") != NULL);
    CHECK(strstr(content, " seq=2 ") == NULL);
    CHECK(strstr(content, " seq=3 ") != NULL);
    CHECK(content[strlen(content) - 1u] == '\n');
}

static void a_file_error_is_counted_and_the_next_line_kept(void)
{
    boot_with_store();
    emit_and_drain_one();
    crux_file_fake_fail(CRUX_FILE_FAKE_WRITE, 0, CRUX_FILE_ERR_IO);
    emit_and_drain_one();
    CHECK(event_test_stats().sink_errors == 1u);
    emit_and_drain_one();
    crux_security_event_stats_t stats = event_test_stats();
    CHECK(stats.sink_errors == 1u);
    CHECK(stats.delivered == 3u);
    CHECK(read_number(1));
    CHECK(strstr(content, " seq=3 ") != NULL);
}

/* A reader that holds a store file open stops storage until it closes: File refuses a writer on a
 * name that has a live reader, and the removal of an open name. The store does not step past
 * the reader (the contract says why), so every line in that time is counted in sink_errors and still
 * reaches the log. These two cases pin that limit, which the contract states. */
static crux_file_t *hold_for_reading(uint32_t number)
{
    char name[64];
    crux_file_t *reader = NULL;
    name_of(number, name, sizeof(name));
    CHECK(crux_file_open_at(ROOT, name, CRUX_FILE_READ, &reader) == CRUX_FILE_OK);
    return reader;
}

static void a_reader_of_the_current_file_stops_storage_until_it_closes(void)
{
    boot_with_store();
    emit_and_drain_one();
    crux_file_t *reader = hold_for_reading(1);
    emit_and_drain_one();
    emit_and_drain_one();
    crux_security_event_stats_t stats = event_test_stats();
    CHECK(stats.sink_errors == 2u);
    CHECK(stats.delivered == 3u);
    CHECK(event_test_line_count() == 3u);
    CHECK(crux_file_close(&reader) == CRUX_FILE_OK);
    emit_and_drain_one();
    CHECK(event_test_stats().sink_errors == 2u);
    CHECK(read_number(1));
    CHECK(strstr(content, " seq=1 ") != NULL);
    CHECK(strstr(content, " seq=2 ") == NULL && strstr(content, " seq=3 ") == NULL);
    CHECK(strstr(content, " seq=4 ") != NULL);
    CHECK(!read_number(2));
}

static void make_file(uint32_t number, const char *text, size_t length)
{
    char name[64];
    crux_file_t *file = NULL;
    size_t count = 0;
    name_of(number, name, sizeof(name));
    CHECK(crux_file_open_at(ROOT, name, CRUX_FILE_CREATE_REPLACE, &file) == CRUX_FILE_OK);
    CHECK(crux_file_write(file, text, length, &count) == CRUX_FILE_OK && count == length);
    CHECK(crux_file_close(&file) == CRUX_FILE_OK);
}

static void a_reader_of_the_oldest_file_stops_rotation_until_it_closes(void)
{
    static const char old[] = "evt=access.login_ok seq=1 up=5 clock=none res=ok\n";
    static char full[FILE_BYTES];
    boot_with_store();
    /* Every file of the window exists, and the newest has no room for another line. */
    for (uint32_t number = 1; number < FILES; ++number) {
        make_file(number, old, strlen(old));
    }
    memset(full, '#', sizeof(full));
    full[sizeof(full) - 1u] = '\n';
    make_file(FILES, full, sizeof(full));
    crux_file_t *reader = hold_for_reading(1);
    emit_and_drain_one();
    emit_and_drain_one();
    crux_security_event_stats_t stats = event_test_stats();
    CHECK(stats.sink_errors == 2u);
    CHECK(stats.delivered == 2u);
    CHECK(event_test_line_count() == 2u);
    CHECK(!read_number(FILES + 1u));
    CHECK(crux_file_close(&reader) == CRUX_FILE_OK);
    emit_and_drain_one();
    CHECK(event_test_stats().sink_errors == 2u);
    CHECK(read_number(FILES + 1u));
    CHECK(strncmp(content, "evt=access.login_failed seq=3 ", 30) == 0);
    CHECK(!read_number(1));
}

/* Criterion 9: after the drain stops, a reader can open the file, which holds the lines. */
static void the_drain_stop_closes_the_file(void)
{
    boot_with_store();
    event_test_clock_real(true);
    CHECK(crux_security_event_start() == CRUX_OK);
    event_test_emit_change();
    event_test_emit_change();
    for (unsigned wait = 0; wait < 5000u && event_test_stats().delivered < 2u; ++wait) {
        (void)crux_thread_sleep_for(crux_duration_from_ms(1));
    }
    CHECK(crux_security_event_test_stop_drain() == CRUX_OK);
    CHECK(read_number(1));
    CHECK(strstr(content, " seq=1 ") != NULL && strstr(content, " seq=2 ") != NULL);
    CHECK(event_test_stats().sink_errors == 0u);
}

/* Criterion 7: emitters on several threads while the store rotates. Every record that the ring
 * admitted, and every loss report, is in the files once and in order. */
#define EMITTERS 6u
#define PER_EMITTER 150u

static void *emitter(void *argument)
{
    (void)argument;
    for (unsigned index = 0; index < PER_EMITTER; ++index) {
        event_test_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, CRUX_SECURITY_EVENT_DENIED,
                        "operator", "config.save");
        /* Slow enough that the ring admits most of them, so that the files rotate. */
        struct timespec pause = {0, 1000000L};
        (void)nanosleep(&pause, NULL);
    }
    return NULL;
}

static void emitters_during_rotation_lose_nothing_the_ring_took(void)
{
    boot_with_store();
    event_test_clock_real(true);
    CHECK(crux_security_event_start() == CRUX_OK);
    pthread_t threads[EMITTERS];
    for (unsigned index = 0; index < EMITTERS; ++index) {
        CHECK(pthread_create(&threads[index], NULL, emitter, NULL) == 0);
    }
    for (unsigned index = 0; index < EMITTERS; ++index) {
        CHECK(pthread_join(threads[index], NULL) == 0);
    }
    /* Until the ring is empty and no report has come for a while. */
    uint32_t last = UINT32_MAX;
    for (unsigned quiet = 0, wait = 0; quiet < 50u && wait < 20000u; ++wait) {
        uint32_t now = event_test_stats().delivered;
        quiet = now == last && crux_security_event_test_pending() == 0u ? quiet + 1u : 0u;
        last = now;
        (void)crux_thread_sleep_for(crux_duration_from_ms(1));
    }
    CHECK(crux_security_event_test_stop_drain() == CRUX_OK);
    crux_security_event_stats_t stats = event_test_stats();
    CHECK(stats.emitted + stats.dropped == EMITTERS * PER_EMITTER);
    CHECK(stats.sink_errors == 0u);
    CHECK(stats.log_errors == 0u);

    /* A report takes the next number when it is written, ahead of older pending records, so the
     * records rise among themselves and the reports among themselves. */
    uint32_t previous[2] = {0, 0};
    uint32_t lines = 0;
    uint32_t records = 0;
    uint64_t lost = 0;
    uint32_t newest = 0;
    for (uint32_t number = 1; number < 1000u; ++number) {
        if (!read_number(number)) {
            break;
        }
        newest = number;
        CHECK(strlen(content) <= FILE_BYTES);
        for (char *line = content, *end = strchr(line, '\n'); end != NULL;
             line = end + 1, end = strchr(line, '\n')) {
            *end = '\0';
            const char *sequence = strstr(line, " seq=");
            CHECK(strncmp(line, "evt=", 4) == 0 && sequence != NULL);
            uint32_t number_seen =
                sequence != NULL ? (uint32_t)strtoul(sequence + 5, NULL, 10) : 0u;
            bool report = strncmp(line, "evt=event.lost ", 15) == 0;
            CHECK(number_seen > previous[report ? 1 : 0]);
            previous[report ? 1 : 0] = number_seen;
            lines += 1u;
            if (report) {
                const char *count = strstr(line, " count=");
                CHECK(count != NULL);
                lost += count != NULL ? strtoul(count + 7, NULL, 10) : 0u;
            } else {
                records += 1u;
            }
        }
    }
    /* It rotated, and kept every file: the run fits the bound. */
    CHECK(newest > 1u && newest <= FILES);
    CHECK(records == stats.emitted);
    CHECK(lost == stats.dropped);
    CHECK(lines == stats.delivered);
    printf("emitted %u, dropped %u, files %u\n", (unsigned)stats.emitted, (unsigned)stats.dropped,
           (unsigned)newest);
}

int main(void)
{
    an_event_reaches_the_file_and_the_log();
    wall_time_ipv6_and_loss_lines_are_stored_as_logged();
    a_root_that_is_not_bound_is_counted_until_it_is();
    a_full_volume_is_counted_until_there_is_room();
    a_file_error_is_counted_and_the_next_line_kept();
    a_reader_of_the_current_file_stops_storage_until_it_closes();
    a_reader_of_the_oldest_file_stops_rotation_until_it_closes();
    the_drain_stop_closes_the_file();
    emitters_during_rotation_lose_nothing_the_ring_took();
    return event_test_finish("Security event store path");
}
