/* SPDX-License-Identifier: Apache-2.0 */
/* The file log's portable core over the in-memory File fake, with a clock that the test sets. The
 * thread, the lock and the Zephyr backend are covered in tests/logging/zephyr/file. */
#include "check.h"
#include "fake_file.h"
#include "log_file_core.h"

#include <string.h>

#define ROOT ((crux_file_root_t)2)
#define START "boot 7, version 1.2.3, reset: power on"
#define FILE_BYTES 1024u
#define FILES 3u

static char line_text[CRUX_LOG_FILE_LINE_MAX + 1u];
static crux_file_lines_config_t config = {
    .prefix = "log-",
    .file_bytes = FILE_BYTES,
    .files = FILES,
    .text = line_text,
    .line_max = CRUX_LOG_FILE_LINE_MAX,
    .sync_each_line = false,
};
static uint8_t storage[4096];
static crux_log_file_inbox_t inbox;
static crux_log_file_core_t core;
static const char net[] = "crux.network";

static uint64_t now_ms;
static bool wall_set;
static int64_t wall_offset_ms; /* The wall time of up time 0. */
static unsigned endless;       /* Messages that arrive while a pass runs. */
static uint64_t passes[64];
static unsigned pass_count;

static uint64_t up_ms(void)
{
    return now_ms;
}

static bool wall_ms(int64_t *wall)
{
    *wall = (int64_t)((uint64_t)wall_offset_ms + now_ms); /* Any 64-bit value, without overflow. */
    return wall_set;
}

/* Sets the clock to this wall time, now. */
static void set_wall(int64_t wall)
{
    wall_set = true;
    wall_offset_ms = (int64_t)((uint64_t)wall - now_ms);
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): in the order of the line */
static bool log_at(uint64_t at_ms, crux_log_level_t level, const char *source, const char *text)
{
    now_ms = at_ms;
    const crux_log_record_t record = {.up_ms = at_ms, .source = source, .level = (uint8_t)level};
    return crux_log_file_inbox_put(&inbox, &record, text, strlen(text));
}

static bool take(crux_log_record_t *record, char *text, size_t capacity, size_t *length)
{
    bool taken = crux_log_file_inbox_take(&inbox, record, text, capacity, length);
    if (taken && endless > 0u) {
        --endless;
        (void)log_at(now_ms, CRUX_LOG_INFO, net, "more");
    }
    return taken;
}

static bool panicked;

static bool halted(void)
{
    return panicked;
}

static void begin_panic(void)
{
    panicked = true;
}

static const crux_log_file_ports_t ports = {up_ms, wall_ms, crux_realtime_to_utc,
                                            take,  halted,  NULL};

/* Does what the thread does until this time. */
static void run_until(uint64_t end_ms)
{
    for (;;) {
        uint64_t due = crux_log_file_core_due(&core, &inbox);
        if (due > end_ms || pass_count == 64u) {
            break;
        }
        now_ms = due > now_ms ? due : now_ms;
        passes[pass_count] = now_ms;
        ++pass_count;
        crux_log_file_inbox_begin(&inbox, now_ms);
        crux_log_file_core_pass(&core);
    }
    now_ms = end_ms > now_ms ? end_ms : now_ms;
}

static void boot(void)
{
    crux_log_file_core_stop(&core);
    memset(&core, 0, sizeof(core));
    CHECK(crux_log_file_inbox_init(&inbox, storage, sizeof(storage)));
    now_ms = 0;
    wall_set = false;
    wall_offset_ms = 0;
    endless = 0;
    pass_count = 0;
}

static void fresh(void)
{
    boot();
    crux_file_fake_reset();
    CHECK(crux_file_fake_bind_root(ROOT, "/volume/log") == CRUX_FILE_OK);
}

static void begin(void)
{
    crux_log_file_core_start(&core, &ports, &config, ROOT, START);
}

static char content[FILES * FILE_BYTES + 1u];

/* The files' content, one after the other, and how many there are. */
static unsigned read_files(void)
{
    unsigned count = 0;
    size_t used = 0;
    memset(content, 0, sizeof(content));
    for (unsigned number = 0; number < 100u; ++number) {
        char name[32];
        size_t length = 0;
        crux_file_t *file = NULL;
        (void)snprintf(name, sizeof(name), "log-%010u.log", number);
        if (!crux_file_fake_exists(ROOT, name)) {
            continue;
        }
        ++count;
        CHECK(crux_file_open_at(ROOT, name, CRUX_FILE_READ, &file) == CRUX_FILE_OK);
        CHECK(crux_file_read(file, &content[used], sizeof(content) - 1u - used, &length) ==
              CRUX_FILE_OK);
        used += length;
        CHECK(crux_file_close(&file) == CRUX_FILE_OK);
    }
    return count;
}

static bool content_is(const char *expected)
{
    (void)read_files();
    if (strcmp(content, expected) != 0) {
        printf("content:\n%s", content);
        return false;
    }
    return true;
}

static bool content_has(const char *part)
{
    (void)read_files();
    return strstr(content, part) != NULL;
}

static unsigned count_of(const char *part)
{
    unsigned count = 0;
    (void)read_files();
    for (const char *at = strstr(content, part); at != NULL; at = strstr(at + 1, part)) {
        ++count;
    }
    return count;
}

static void messages_from_before_the_start_are_written(void)
{
    fresh();
    CHECK(log_at(120u, CRUX_LOG_INFO, net, "link up"));
    CHECK(!log_at(130u, CRUX_LOG_DEBUG, "printk", "")); /* The thread already knows. */
    CHECK(crux_log_file_core_due(&core, &inbox) == UINT64_MAX);
    CHECK(core.state == CRUX_LOG_FILE_OFF);
    now_ms = 5000u;
    begin();
    CHECK(core.state == CRUX_LOG_FILE_WAITING);
    (void)log_at(6000u, CRUX_LOG_WARN, "crux.time", "not synchronised");
    run_until(30119u);
    CHECK(pass_count == 0u);
    run_until(30120u);
    CHECK(pass_count == 1u);
    CHECK(core.state == CRUX_LOG_FILE_RUNNING);
    CHECK(core.error == CRUX_FILE_OK);
    CHECK(core.written == 3u);
    CHECK(content_is("up=30120 inf crux_log_file: start: " START "\n"
                     "up=120 inf crux.network: link up\n"
                     "up=130 dbg printk: \n"
                     "up=6000 wrn crux.time: not synchronised\n"));
    /* One sync for the pass, and no file left open. */
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_SYNC) == 1u);
    CHECK(core.files.file == NULL);
}

static void the_start_line_needs_no_message(void)
{
    fresh();
    now_ms = 1000u;
    begin();
    run_until(600000u);
    CHECK(pass_count == 1u && passes[0] == 31000u);
    CHECK(content_is("up=31000 inf crux_log_file: start: " START "\n"));
}

static void a_start_text_cannot_make_a_line(void)
{
    fresh();
    crux_log_file_core_start(&core, &ports, &config, ROOT, "a\nup=1 err x: b\x7f");
    run_until(30000u);
    CHECK(content_is("up=30000 inf crux_log_file: start: a?up=1 err x: b?\n"));
}

static void the_wall_time_is_that_of_the_message(void)
{
    fresh();
    begin();
    (void)log_at(1000u, CRUX_LOG_INFO, net, "one");
    run_until(30000u);
    wall_set = true;
    wall_offset_ms = INT64_C(1798068000000);
    (void)log_at(81234u, CRUX_LOG_INFO, net, "two");
    run_until(120000u);
    (void)log_at(130000u, CRUX_LOG_INFO, net, "three");
    run_until(200000u);
    CHECK(content_is("up=30000 inf crux_log_file: start: " START "\n"
                     "up=1000 inf crux.network: one\n"
                     "up=111234 wall=2026-12-23T23:21:51.234Z inf crux_log_file: clock set\n"
                     "up=81234 wall=2026-12-23T23:21:21.234Z inf crux.network: two\n"
                     "up=130000 wall=2026-12-23T23:22:10.000Z inf crux.network: three\n"));

    /* A clock that was right from the start needs no line about it. */
    fresh();
    wall_set = true;
    wall_offset_ms = INT64_C(1798068000000);
    begin();
    run_until(30000u);
    CHECK(
        content_is("up=30000 wall=2026-12-23T23:20:30.000Z inf crux_log_file: start: " START "\n"));
}

/* The only line is the start line, with this field, when the clock shows this at the write. */
static bool start_line_has(int64_t wall, const char *field)
{
    char expected[160];
    fresh();
    begin();
    now_ms = 30000u;
    set_wall(wall);
    run_until(30000u);
    (void)snprintf(expected, sizeof(expected), "up=30000%s inf crux_log_file: start: " START "\n",
                   field);
    bool found = content_is(expected);
    /* A time that cannot be shown is no reason to come back. */
    return found && pass_count == 1u && crux_log_file_core_due(&core, &inbox) == UINT64_MAX;
}

static void the_wall_time_is_a_utc_date_with_milliseconds(void)
{
    static const struct {
        int64_t wall;
        const char *field;
    } cases[] = {
        /* Every field is padded. */
        {INT64_C(1767323045006), " wall=2026-01-02T03:04:05.006Z"},
        {INT64_C(1767323045060), " wall=2026-01-02T03:04:05.060Z"},
        {INT64_C(1767323045600), " wall=2026-01-02T03:04:05.600Z"},
        /* The ends of a month and of a year. */
        {INT64_C(1777593599999), " wall=2026-04-30T23:59:59.999Z"},
        {INT64_C(1777593600000), " wall=2026-05-01T00:00:00.000Z"},
        {INT64_C(1798761599999), " wall=2026-12-31T23:59:59.999Z"},
        {INT64_C(1798761600000), " wall=2027-01-01T00:00:00.000Z"},
        /* February with and without a leap day. 2000 is a leap year by the rule of 400. */
        {INT64_C(1772323199999), " wall=2026-02-28T23:59:59.999Z"},
        {INT64_C(1772323200000), " wall=2026-03-01T00:00:00.000Z"},
        {INT64_C(1835481599999), " wall=2028-02-29T23:59:59.999Z"},
        {INT64_C(1835481600000), " wall=2028-03-01T00:00:00.000Z"},
        {INT64_C(951868799999), " wall=2000-02-29T23:59:59.999Z"},
        {INT64_C(951868800000), " wall=2000-03-01T00:00:00.000Z"},
        /* The first and the last time of Crux Time. */
        {INT64_C(946684800000), " wall=2000-01-01T00:00:00.000Z"},
        {INT64_C(4102444799999), " wall=2099-12-31T23:59:59.999Z"},
    };
    for (size_t index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        CHECK(start_line_has(cases[index].wall, cases[index].field));
    }
}

static void a_wall_time_outside_the_calendar_is_left_out(void)
{
    static const int64_t walls[] = {
        INT64_C(946684799999),    /* The last millisecond of 1999. */
        INT64_C(4102444800000),   /* 2100. */
        INT64_C(253402300799999), /* The last millisecond of 9999, */
        INT64_C(253402300800000), /* and the year 10000. */
        0,
        -1,
        INT64_C(-62167219200001), /* Before the year 0. */
        INT64_MIN,
        INT64_MAX,
    };
    for (size_t index = 0; index < sizeof(walls) / sizeof(walls[0]); ++index) {
        CHECK(start_line_has(walls[index], ""));
    }

    /* A message from before the first time that can be shown, written after it. */
    fresh();
    begin();
    (void)log_at(1000u, CRUX_LOG_INFO, net, "early");
    now_ms = 30000u;
    set_wall(INT64_C(946684810500));
    run_until(30000u);
    CHECK(content_is("up=30000 wall=2000-01-01T00:00:10.500Z inf crux_log_file: start: " START "\n"
                     "up=1000 inf crux.network: early\n"));
}

static void a_pass_starts_when_it_must(void)
{
    fresh();
    begin();
    run_until(30000u);
    /* The first message wakes the thread, and the later ones do not. */
    CHECK(log_at(100000u, CRUX_LOG_INFO, net, "a"));
    CHECK(!log_at(110000u, CRUX_LOG_WARN, net, "b"));
    run_until(200000u);
    CHECK(pass_count == 2u && passes[1] == 130000u);
    /* An error does not wait. */
    CHECK(log_at(200000u, CRUX_LOG_INFO, net, "c"));
    CHECK(log_at(201000u, CRUX_LOG_ERROR, net, "d"));
    CHECK(!log_at(201000u, CRUX_LOG_ERROR, net, "e"));
    run_until(201000u);
    CHECK(pass_count == 3u && passes[2] == 201000u);
    /* But the next one waits for the gap. */
    CHECK(log_at(202000u, CRUX_LOG_ERROR, net, "f"));
    run_until(300000u);
    CHECK(pass_count == 4u && passes[3] == 211000u);
    /* A half-full queue does not wait either. */
    unsigned count = 0;
    while (inbox.queue.used < sizeof(storage) / 2u && count < 1000u) {
        CHECK(crux_log_file_core_due(&core, &inbox) > now_ms);
        (void)log_at(400000u, CRUX_LOG_INFO, net, "filling the queue");
        ++count;
    }
    run_until(400000u);
    CHECK(pass_count == 5u && passes[4] == 400000u);
    /* Dropped messages alone are news too. */
    CHECK(crux_log_file_inbox_add_dropped(&inbox, 4u, 500000u));
    run_until(600000u);
    CHECK(pass_count == 6u && passes[5] == 530000u);
    CHECK(content_has("up=530000 --- 4 log messages dropped ---\n"));
    run_until(6000000u);
    CHECK(pass_count == 6u);
}

static void a_flood_gives_one_pass_every_ten_seconds(void)
{
    fresh();
    begin();
    for (uint64_t at = 0; at < 100000u; at += 10u) {
        (void)log_at(at, CRUX_LOG_ERROR, net, "the same error again and again");
        run_until(at);
    }
    CHECK(pass_count == 10u);
    for (unsigned index = 1; index < pass_count; ++index) {
        CHECK(passes[index] - passes[index - 1u] == CRUX_LOG_FILE_GAP_MS);
    }
    CHECK(inbox.dropped > 0u);
}

static void a_pass_ends_while_messages_keep_coming(void)
{
    fresh();
    begin();
    (void)log_at(0u, CRUX_LOG_ERROR, net, "first");
    endless = 5000u;
    run_until(0u);
    CHECK(pass_count == 1u);
    CHECK(endless == 4999u);
    CHECK(count_of("more") == 0u);
    run_until(30000u);
    CHECK(count_of("more") == 1u);
}

static void a_full_queue_drops_what_is_new_and_says_so(void)
{
    fresh();
    begin();
    unsigned kept = 0;
    unsigned dropped = 0;
    for (unsigned index = 0; index < 400u; ++index) {
        uint32_t before = inbox.dropped;
        (void)log_at(10u, CRUX_LOG_INFO, net, "x");
        inbox.dropped == before ? ++kept : ++dropped;
    }
    CHECK(kept > 100u && dropped > 50u);
    CHECK(inbox.dropped == dropped);
    (void)crux_log_file_inbox_add_dropped(&inbox, 3u, 11u); /* In the shared buffer. */
    CHECK(inbox.dropped == dropped + 3u);
    config.file_bytes = 32768u;
    run_until(10u); /* Half full, so at once. */
    (void)log_at(20u, CRUX_LOG_INFO, net, "after the gap");
    run_until(40000u);
    config.file_bytes = FILE_BYTES;
    char expected[96];
    (void)snprintf(expected, sizeof(expected), "--- %u log messages dropped ---\n", dropped + 3u);
    crux_file_t *file = NULL;
    static char big[32768];
    size_t length = 0;
    CHECK(crux_file_open_at(ROOT, "log-0000000001.log", CRUX_FILE_READ, &file) == CRUX_FILE_OK);
    CHECK(crux_file_read(file, big, sizeof(big) - 1u, &length) == CRUX_FILE_OK);
    CHECK(crux_file_close(&file) == CRUX_FILE_OK);
    big[length] = '\0';
    const char *gap = strstr(big, expected);
    const char *after = strstr(big, "after the gap");
    CHECK(gap != NULL && after != NULL && gap < after);
    CHECK(core.written == kept + 1u);
}

/* The gap can be at the end of the queue, where no message follows it. The pass that empties the
 * queue reports it too, so that a sync leaves nothing untold. */
static void a_gap_at_the_end_of_the_queue_is_reported_in_the_same_pass(void)
{
    fresh();
    begin();
    (void)log_at(0u, CRUX_LOG_ERROR, net, "one");
    (void)crux_log_file_inbox_add_dropped(&inbox, 3u, 0u);
    run_until(0u);
    CHECK(content_is("up=0 inf crux_log_file: start: " START "\n"
                     "up=0 err crux.network: one\n"
                     "up=0 --- 3 log messages dropped ---\n"));
    CHECK(crux_log_file_core_due(&core, &inbox) == UINT64_MAX);
}

static unsigned changing_calls(void)
{
    return crux_file_fake_calls(CRUX_FILE_FAKE_OPEN) + crux_file_fake_calls(CRUX_FILE_FAKE_WRITE) +
           crux_file_fake_calls(CRUX_FILE_FAKE_SYNC) + crux_file_fake_calls(CRUX_FILE_FAKE_CLOSE) +
           crux_file_fake_calls(CRUX_FILE_FAKE_REMOVE);
}

/* The change to a new file syncs the old one. If that finds the volume full, its messages are lost,
 * and the pass goes on and succeeds. Who waits for the pass learns of the loss by core.lost. */
static void a_pass_that_succeeds_after_a_loss_shows_it(void)
{
    fresh();
    begin();
    for (unsigned index = 0; index < 60u; ++index) {
        (void)log_at(now_ms, CRUX_LOG_ERROR, net, "a line that fills the files");
    }
    run_until(now_ms); /* An older file, which the full volume takes. */
    CHECK(core.lost == 0u && core.state == CRUX_LOG_FILE_RUNNING);
    for (unsigned index = 0; index < 30u; ++index) {
        (void)log_at(now_ms, CRUX_LOG_ERROR, net, "a line that fills the files");
    }
    crux_file_fake_fail(CRUX_FILE_FAKE_SYNC, 0u, CRUX_FILE_ERR_NO_SPACE);
    run_until(now_ms + CRUX_LOG_FILE_GAP_MS);
    CHECK(core.state == CRUX_LOG_FILE_RUNNING);
    CHECK(core.lost > 0u);
}

/* The line that is being written is finished with all that it needs, here the rest of a rotation.
 * No other line begins, and the file is not closed. */
static void a_panic_in_a_rotation_ends_with_that_line(void)
{
    fresh();
    begin();
    for (unsigned index = 0; index < 100u; ++index) {
        (void)log_at(now_ms, CRUX_LOG_ERROR, net, "a line that fills the files");
        if (index == 60u) {
            run_until(now_ms); /* The root has its full number of files now. */
        }
    }
    unsigned removes = crux_file_fake_calls(CRUX_FILE_FAKE_REMOVE);
    unsigned written = core.written;
    crux_file_fake_on_call(CRUX_FILE_FAKE_REMOVE, 0u, begin_panic);
    run_until(now_ms + CRUX_LOG_FILE_GAP_MS);
    CHECK(panicked);
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_REMOVE) == removes + 1u);
    CHECK(core.written > written);
    CHECK(core.files.unsynced == 1u); /* The first line of the new file. */
    CHECK(core.state == CRUX_LOG_FILE_OFF);
    unsigned calls = changing_calls();
    crux_log_file_core_pass(&core);
    crux_log_file_core_stop(&core);
    CHECK(changing_calls() == calls);
    panicked = false;
    (void)crux_file_lines_close(&core.files); /* For the next test only. */
}

/* A panic while a line is written, with and without a full volume, and one between two passes. */
static void after_a_panic_no_file_call_begins(void)
{
    for (unsigned full = 0; full < 2u; ++full) {
        fresh();
        begin();
        if (full == 1u) {
            /* Older files, which a full volume would take. */
            for (unsigned index = 0; index < 40u; ++index) {
                (void)log_at(0u, CRUX_LOG_ERROR, net, "a line that fills the older files");
            }
            run_until(0u);
        }
        for (unsigned index = 0; index < 4u; ++index) {
            (void)log_at(now_ms, CRUX_LOG_ERROR, net, "text");
        }
        unsigned skip = crux_file_fake_calls(CRUX_FILE_FAKE_WRITE) + 1u;
        crux_file_fake_on_call(CRUX_FILE_FAKE_WRITE, 1u, begin_panic);
        if (full == 1u) {
            crux_file_fake_fail(CRUX_FILE_FAKE_WRITE, 1u, CRUX_FILE_ERR_NO_SPACE);
        }
        unsigned syncs = crux_file_fake_calls(CRUX_FILE_FAKE_SYNC);
        unsigned removes = crux_file_fake_calls(CRUX_FILE_FAKE_REMOVE);
        run_until(now_ms + CRUX_LOG_FILE_GAP_MS);
        CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_WRITE) == skip + 1u);
        CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_REMOVE) == removes);
        CHECK(full == 1u || crux_file_fake_calls(CRUX_FILE_FAKE_SYNC) == syncs);
        CHECK(core.state == CRUX_LOG_FILE_OFF);
        CHECK(crux_log_file_core_due(&core, &inbox) == UINT64_MAX);
        unsigned calls = changing_calls();
        crux_log_file_core_pass(&core);
        crux_log_file_core_stop(&core);
        CHECK(changing_calls() == calls);
        panicked = false;
        (void)crux_file_lines_close(&core.files); /* For the next test only. */
    }
    fresh();
    begin();
    (void)log_at(0u, CRUX_LOG_ERROR, net, "text");
    unsigned calls = changing_calls();
    panicked = true;
    run_until(0u);
    CHECK(changing_calls() == calls);
    panicked = false;
}

/* Whatever a pass does, the next one is not due at once, so that no caller can spin. */
static void a_pass_that_takes_nothing_does_not_come_back_at_once(void)
{
    fresh();
    begin();
    run_until(CRUX_LOG_FILE_DELAY_MS);
    (void)log_at(CRUX_LOG_FILE_DELAY_MS, CRUX_LOG_ERROR, net, "never taken");
    now_ms += CRUX_LOG_FILE_GAP_MS;
    CHECK(crux_log_file_core_due(&core, &inbox) <= now_ms);
    crux_log_file_core_pass(&core); /* Without inbox_begin(), so take() gives nothing. */
    CHECK(inbox.queue.used > 0u);
    CHECK(crux_log_file_core_due(&core, &inbox) == now_ms + CRUX_LOG_FILE_GAP_MS);
}

static void files_rotate_and_stay_within_their_number(void)
{
    fresh();
    begin();
    char text[32];
    for (unsigned index = 0; index < 200u; ++index) {
        (void)snprintf(text, sizeof(text), "message %u.", index);
        (void)log_at((uint64_t)index * 1000u, CRUX_LOG_INFO, net, text);
        run_until((uint64_t)index * 1000u);
    }
    run_until(300000u);
    CHECK(read_files() == FILES);
    CHECK(strlen(content) <= (size_t)FILES * FILE_BYTES);
    CHECK(core.written == 200u);
    CHECK(core.lost == 0u && inbox.dropped == 0u);
    /* The newest messages, with none missing between them. */
    unsigned found = 0;
    for (unsigned index = 200u; index > 0u; --index) {
        (void)snprintf(text, sizeof(text), "message %u.\n", index - 1u);
        if (strstr(content, text) == NULL) {
            break;
        }
        ++found;
    }
    CHECK(found > 40u);
    CHECK(count_of("message ") == found);
}

static void a_root_that_is_not_bound_yet_is_waited_for(void)
{
    boot();
    crux_file_fake_reset();
    (void)log_at(10u, CRUX_LOG_ERROR, net, "early");
    begin();
    run_until(25000u);
    CHECK(pass_count == 3u);
    CHECK(core.state == CRUX_LOG_FILE_WAITING);
    CHECK(core.error == CRUX_FILE_ERR_NOT_READY);
    CHECK(crux_file_fake_bind_root(ROOT, "/volume/log") == CRUX_FILE_OK);
    run_until(30010u);
    CHECK(core.state == CRUX_LOG_FILE_RUNNING);
    CHECK(content_is("up=10 inf crux_log_file: start: " START "\n"
                     "up=10 err crux.network: early\n"));
}

static void a_full_handle_pool_only_delays(void)
{
    crux_file_t *files[CRUX_FILE_POOL_SIZE] = {0};
    fresh();
    begin();
    for (unsigned index = 0; index < CRUX_FILE_POOL_SIZE; ++index) {
        char name[16];
        (void)snprintf(name, sizeof(name), "other-%u", index);
        CHECK(crux_file_open_at(ROOT, name, CRUX_FILE_CREATE_REPLACE, &files[index]) ==
              CRUX_FILE_OK);
    }
    (void)log_at(0u, CRUX_LOG_ERROR, net, "kept");
    run_until(15000u);
    CHECK(pass_count == 2u);
    CHECK(core.state == CRUX_LOG_FILE_WAITING);
    CHECK(core.error == CRUX_FILE_ERR_NO_RESOURCES);
    for (unsigned index = 0; index < CRUX_FILE_POOL_SIZE; ++index) {
        CHECK(crux_file_close(&files[index]) == CRUX_FILE_OK);
    }
    run_until(20000u);
    CHECK(core.state == CRUX_LOG_FILE_RUNNING);
    CHECK(core.written == 1u);
    CHECK(content_has("up=0 err crux.network: kept\n"));
}

/* The holder keeps the writer out, and the writer does not go on in another file. */
static void a_reader_that_holds_a_file_only_delays(void)
{
    fresh();
    begin();
    run_until(30000u);
    crux_file_t *reader = NULL;
    CHECK(crux_file_open_at(ROOT, "log-0000000001.log", CRUX_FILE_READ, &reader) == CRUX_FILE_OK);
    (void)log_at(50000u, CRUX_LOG_ERROR, net, "kept");
    run_until(65000u);
    CHECK(pass_count == 3u);
    CHECK(core.state == CRUX_LOG_FILE_WAITING);
    CHECK(core.error == CRUX_FILE_ERR_INVALID_STATE);
    CHECK(crux_file_close(&reader) == CRUX_FILE_OK);
    run_until(70000u);
    CHECK(core.state == CRUX_LOG_FILE_RUNNING);
    CHECK(read_files() == 1u);
    CHECK(content_has("up=50000 err crux.network: kept\n"));
}

static void a_full_volume_costs_the_oldest_files_first(void)
{
    fresh();
    begin();
    crux_file_fake_set_capacity(2000u);
    for (unsigned index = 0; index < 100u; ++index) {
        (void)log_at((uint64_t)index * 1000u, CRUX_LOG_INFO, net, "a message of some length");
        run_until((uint64_t)index * 1000u);
    }
    run_until(200000u);
    CHECK(core.state == CRUX_LOG_FILE_RUNNING);
    CHECK(!crux_file_fake_exists(ROOT, "log-0000000001.log"));
    CHECK(content_has("up=99000 inf crux.network: a message of some length\n"));

    /* Some file systems find out at the sync. The lines of the pass are lost, and the oldest file
     * goes all the same, so that the next pass has room. */
    fresh();
    begin();
    for (unsigned index = 0; index < 45u; ++index) {
        (void)log_at((uint64_t)index * 1000u, CRUX_LOG_INFO, net, "a message of some length");
        run_until((uint64_t)index * 1000u);
    }
    run_until(100000u);
    CHECK(read_files() == 3u);
    CHECK(crux_file_fake_exists(ROOT, "log-0000000001.log"));
    (void)log_at(100000u, CRUX_LOG_ERROR, net, "lost");
    crux_file_fake_fail(CRUX_FILE_FAKE_SYNC, 0u, CRUX_FILE_ERR_NO_SPACE);
    run_until(100000u);
    CHECK(core.state == CRUX_LOG_FILE_FAILED);
    CHECK(core.lost == 1u);
    CHECK(!crux_file_fake_exists(ROOT, "log-0000000001.log"));
    CHECK(crux_file_fake_exists(ROOT, "log-0000000002.log"));

    /* Someone else filled the volume, and no old file is left to remove. */
    fresh();
    begin();
    crux_file_fake_set_capacity(10u);
    (void)log_at(0u, CRUX_LOG_ERROR, net, "kept");
    run_until(130000u);
    CHECK(pass_count == 3u && passes[1] == 60000u && passes[2] == 120000u);
    CHECK(core.state == CRUX_LOG_FILE_FAILED);
    CHECK(core.error == CRUX_FILE_ERR_NO_SPACE);
    crux_file_fake_set_capacity(UINT64_MAX);
    run_until(180000u);
    CHECK(core.state == CRUX_LOG_FILE_RUNNING);
    CHECK(content_has("up=0 err crux.network: kept\n"));
}

static void a_write_error_is_tried_again_every_minute(void)
{
    fresh();
    begin();
    (void)log_at(0u, CRUX_LOG_ERROR, net, "one");
    (void)log_at(0u, CRUX_LOG_ERROR, net, "two");
    crux_file_fake_fail(CRUX_FILE_FAKE_WRITE, 1u, CRUX_FILE_ERR_IO);
    run_until(0u);
    CHECK(core.state == CRUX_LOG_FILE_FAILED);
    CHECK(core.error == CRUX_FILE_ERR_IO);
    /* An error does not hurry it. */
    (void)log_at(1000u, CRUX_LOG_ERROR, net, "three");
    run_until(59999u);
    CHECK(pass_count == 1u);
    run_until(60000u);
    CHECK(pass_count == 2u);
    CHECK(core.state == CRUX_LOG_FILE_RUNNING);
    CHECK(core.written == 3u && core.lost == 0u);
    CHECK(content_is("up=0 inf crux_log_file: start: " START "\n"
                     "up=0 err crux.network: one\n"
                     "up=0 err crux.network: two\n"
                     "up=1000 err crux.network: three\n"));
}

/* A line leaves the queue when File takes it, and the sync at the end of the pass can still lose
 * it. The next pass says how many, and writes its own lines again. */
static void lines_lost_by_a_failed_sync_are_counted(void)
{
    fresh();
    (void)crux_log_file_inbox_add_dropped(&inbox, 5u, 0u);
    begin();
    (void)log_at(0u, CRUX_LOG_ERROR, net, "one");
    (void)log_at(0u, CRUX_LOG_ERROR, net, "two");
    crux_file_fake_drop_writes(true);
    crux_file_fake_fail(CRUX_FILE_FAKE_SYNC, 0u, CRUX_FILE_ERR_IO);
    run_until(0u);
    crux_file_fake_drop_writes(false);
    CHECK(core.state == CRUX_LOG_FILE_FAILED);
    CHECK(core.lost == 2u && core.written == 0u);
    run_until(60000u);
    CHECK(core.state == CRUX_LOG_FILE_RUNNING);
    CHECK(count_of("start: " START "\n") == 1u);
    CHECK(count_of("up=60000 --- 7 log messages dropped ---\n") == 1u);
    run_until(600000u);
    CHECK(pass_count == 2u);

    /* A rotation inside the pass synced the first file, so only the second one's are lost. */
    fresh();
    begin();
    char text[201];
    memset(text, 'x', sizeof(text) - 1u);
    text[sizeof(text) - 1u] = '\0';
    for (unsigned index = 0; index < 6u; ++index) {
        (void)log_at(0u, CRUX_LOG_ERROR, net, text);
    }
    crux_file_fake_fail(CRUX_FILE_FAKE_SYNC, 1u, CRUX_FILE_ERR_IO);
    run_until(0u);
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_SYNC) == 2u);
    CHECK(core.written == 4u && core.lost == 2u);
    run_until(60000u);
    CHECK(count_of("start: ") == 1u);
    CHECK(count_of("--- 2 log messages dropped ---\n") == 1u);
}

static void a_stop_leaves_the_messages_for_the_next_start(void)
{
    fresh();
    begin();
    (void)log_at(0u, CRUX_LOG_ERROR, net, "one");
    run_until(0u);
    crux_log_file_core_stop(&core);
    CHECK(core.state == CRUX_LOG_FILE_OFF);
    (void)log_at(20000u, CRUX_LOG_ERROR, net, "two");
    run_until(90000u);
    CHECK(pass_count == 1u);
    CHECK(crux_file_remove_at(ROOT, "log-0000000001.log") == CRUX_FILE_OK);
    begin();
    run_until(90000u);
    CHECK(content_is("up=90000 inf crux_log_file: start: " START "\n"
                     "up=20000 err crux.network: two\n"));

    /* Stopped after a failure: the line that failed is not lost, and the start line is new. */
    fresh();
    begin();
    (void)log_at(0u, CRUX_LOG_ERROR, net, "one");
    crux_file_fake_fail(CRUX_FILE_FAKE_WRITE, 0u, CRUX_FILE_ERR_IO);
    run_until(0u);
    crux_log_file_core_stop(&core);
    now_ms = 1000u;
    begin();
    run_until(31000u);
    CHECK(content_is("up=30000 inf crux_log_file: start: " START "\n"
                     "up=0 err crux.network: one\n"));

    /* The same when it is a message that failed, after the first start line was written. */
    fresh();
    begin();
    run_until(30000u);
    (void)log_at(50000u, CRUX_LOG_ERROR, net, "one");
    crux_file_fake_fail(CRUX_FILE_FAKE_WRITE, 0u, CRUX_FILE_ERR_IO);
    run_until(50000u);
    CHECK(core.state == CRUX_LOG_FILE_FAILED);
    crux_log_file_core_stop(&core);
    begin();
    run_until(90000u);
    CHECK(content_is("up=30000 inf crux_log_file: start: " START "\n"
                     "up=80000 inf crux_log_file: start: " START "\n"
                     "up=50000 err crux.network: one\n"));
}

/* The change to a new file loses the start line, and the pass goes on. The start line is written
 * again, before the message that needed the new file. */
static void a_lost_start_line_comes_back_first(void)
{
    fresh();
    begin();
    for (unsigned index = 0; index < 60u; ++index) {
        (void)log_at(now_ms, CRUX_LOG_ERROR, net, "of the first start");
    }
    run_until(now_ms); /* An older file, which the full volume takes. */
    crux_log_file_core_stop(&core);
    begin();
    for (unsigned index = 0; index < 20u; ++index) {
        (void)log_at(now_ms, CRUX_LOG_ERROR, net, "of the second start");
    }
    crux_file_fake_fail(CRUX_FILE_FAKE_SYNC, 0u, CRUX_FILE_ERR_NO_SPACE);
    run_until(now_ms + CRUX_LOG_FILE_GAP_MS);
    CHECK(core.lost > 0u && core.state == CRUX_LOG_FILE_RUNNING);
    CHECK(count_of("start: ") == 2u);
    /* The fake keeps the lines that count as lost. No other message is before the second one. */
    const char *start = strstr(content, "start: ");
    start = start != NULL ? strstr(start + 1, "start: ") : NULL;
    unsigned before = 0;
    for (const char *at = strstr(content, "of the second start"); at != NULL && at < start;
         at = strstr(at + 1, "of the second start")) {
        ++before;
    }
    CHECK(before == core.lost);
}

static void a_torn_line_is_closed_at_the_next_start(void)
{
    fresh();
    crux_file_t *file = NULL;
    size_t count = 0;
    static const char torn[] = "up=1 inf crux.network: a\nup=2 inf crux.ne";
    CHECK(crux_file_open_at(ROOT, "log-0000000004.log", CRUX_FILE_CREATE_REPLACE, &file) ==
          CRUX_FILE_OK);
    CHECK(crux_file_write(file, torn, sizeof(torn) - 1u, &count) == CRUX_FILE_OK);
    CHECK(crux_file_close(&file) == CRUX_FILE_OK);
    begin();
    run_until(30000u);
    CHECK(content_is("up=1 inf crux.network: a\n#p=2 inf crux.ne\n"
                     "up=30000 inf crux_log_file: start: " START "\n"));
}

static void the_longest_line_fits(void)
{
    char source[CRUX_LOG_FILE_SOURCE_MAX + 20u];
    char text[CRUX_LOG_QUEUE_ENTRY_MAX + 1u];
    memset(source, 's', sizeof(source) - 1u);
    source[sizeof(source) - 1u] = '\0';
    memset(text, 't', sizeof(text) - 1u);
    text[sizeof(text) - 1u] = '\0';
    fresh();
    begin();
    (void)log_at(UINT64_MAX - 1u, CRUX_LOG_ERROR, source, text);
    set_wall(INT64_C(4102444799999));
    run_until(now_ms);
    CHECK(core.state == CRUX_LOG_FILE_RUNNING);
    source[CRUX_LOG_FILE_SOURCE_MAX] = '\0';
    CHECK(content_has("up=18446744073709551614 wall=2099-12-31T23:59:59.999Z err s"));
    CHECK(content_has(text));
    CHECK(content_has(source));
    CHECK(count_of("s: t") == 1u);
}

static void the_time_of_a_message_survives_the_wrap_of_its_counter(void)
{
    /* A millisecond clock, 50 days after the start: past the 32 bits. */
    uint64_t now = UINT64_C(50) * 86400000u;
    CHECK(crux_log_record_up_ms(now, (uint32_t)now, (uint32_t)(now - 25u), 1000u) == now - 25u);
    CHECK(crux_log_record_up_ms(UINT64_C(0x100000005), 5u, 0xFFFFFFFBu, 1000u) ==
          UINT64_C(0xFFFFFFFB));
    /* A cycle counter of 1 MHz, which wraps every 71 minutes. */
    CHECK(crux_log_record_up_ms(7200000u, 1000u, 1000u - 3000000u, 1000000u) == 7197000u);
    /* 32768 Hz. */
    CHECK(crux_log_record_up_ms(10000u, 40000u, 40000u - 32768u, 32768u) == 9000u);
    /* Never before the start. */
    CHECK(crux_log_record_up_ms(3u, 100u, 0u, 1000u) == 0u);
    CHECK(crux_log_record_up_ms(3u, 100u, 0u, 0u) == 3u);
}

int main(void)
{
    (void)setvbuf(stdout, NULL, _IONBF, 0);
    messages_from_before_the_start_are_written();
    the_start_line_needs_no_message();
    a_start_text_cannot_make_a_line();
    the_wall_time_is_that_of_the_message();
    the_wall_time_is_a_utc_date_with_milliseconds();
    a_wall_time_outside_the_calendar_is_left_out();
    a_pass_starts_when_it_must();
    a_flood_gives_one_pass_every_ten_seconds();
    a_pass_ends_while_messages_keep_coming();
    a_full_queue_drops_what_is_new_and_says_so();
    a_gap_at_the_end_of_the_queue_is_reported_in_the_same_pass();
    after_a_panic_no_file_call_begins();
    a_panic_in_a_rotation_ends_with_that_line();
    a_pass_that_succeeds_after_a_loss_shows_it();
    a_pass_that_takes_nothing_does_not_come_back_at_once();
    files_rotate_and_stay_within_their_number();
    a_root_that_is_not_bound_yet_is_waited_for();
    a_full_handle_pool_only_delays();
    a_reader_that_holds_a_file_only_delays();
    a_full_volume_costs_the_oldest_files_first();
    a_write_error_is_tried_again_every_minute();
    lines_lost_by_a_failed_sync_are_counted();
    a_stop_leaves_the_messages_for_the_next_start();
    a_lost_start_line_comes_back_first();
    a_torn_line_is_closed_at_the_next_start();
    the_longest_line_fits();
    the_time_of_a_message_survives_the_wrap_of_its_counter();
    printf("log_file_core: %u checks, %u failures\n", checks, failures);
    return failures == 0u ? 0 : 1;
}
