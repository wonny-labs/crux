/* SPDX-License-Identifier: Apache-2.0 */
/* The store alone over the in-memory File fake: the files it makes, rotation and its bounds, a torn
 * last line, a restart, a cut at each step, and each failure. The core is not linked: this file
 * stands in for crux_security_event_set_sink() and drives the sink that the store registers. Build
 * with the same CRUX_SECURITY_EVENT_STORE_FILE_BYTES and _FILES as the store. */
#include "fake_file.h"

#include <crux/security_event.h>
#include <crux/security_event_store.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef CRUX_SECURITY_EVENT_STORE_FILE_BYTES
#error "build with the store's CRUX_SECURITY_EVENT_STORE_FILE_BYTES"
#endif
#ifndef CRUX_SECURITY_EVENT_STORE_FILES
#error "build with the store's CRUX_SECURITY_EVENT_STORE_FILES"
#endif

#define FILE_BYTES ((size_t)CRUX_SECURITY_EVENT_STORE_FILE_BYTES)
#define FILES ((unsigned)CRUX_SECURITY_EVENT_STORE_FILES)
#define ROOT ((crux_file_root_t)1)
#define CONTENT_MAX (64u * 1024u)

static unsigned checks, failures;

#define CHECK(expression)                                                                          \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(expression)) {                                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expression);                           \
            ++failures;                                                                            \
        }                                                                                          \
    } while (0)

/* --- The core's side ------------------------------------------------------------------------- */

static const crux_security_event_sink_t *registered;
static unsigned registrations;
static crux_status_t set_sink_answer = CRUX_OK;

crux_status_t crux_security_event_set_sink(const crux_security_event_sink_t *sink)
{
    registrations += 1;
    if (set_sink_answer == CRUX_OK) {
        registered = sink;
    }
    return set_sink_answer;
}

static bool put(const char *line)
{
    return registered->write(registered->context, line, strlen(line));
}

static void close_sink(void)
{
    if (registered->close != NULL) {
        registered->close(registered->context);
    }
}

/* --- The medium --------------------------------------------------------------------------------
 */

static void name_of(uint32_t number, char *name, size_t capacity)
{
    (void)snprintf(name, capacity, "events-%010lu.log", (unsigned long)number);
}

/* A fresh volume with the root bound and the store attached. */
static void start(void)
{
    crux_file_fake_reset();
    CHECK(crux_file_fake_bind_root(ROOT, "/volume/events") == CRUX_FILE_OK);
    registered = NULL;
    CHECK(crux_security_event_store_attach(ROOT) == CRUX_OK);
    CHECK(registered != NULL && registered->write != NULL);
}

/* As a program that starts again finds the volume: no handle, the root bound again. */
static void restart(void)
{
    close_sink();
    crux_file_fake_unbind_all();
    CHECK(crux_file_fake_bind_root(ROOT, "/volume/events") == CRUX_FILE_OK);
    CHECK(crux_security_event_store_attach(ROOT) == CRUX_OK);
}

static void power_cycle(void)
{
    close_sink();
    crux_file_fake_cut_after(0, NULL);
    crux_file_fake_power_on();
    crux_file_fake_write_through(0);
    crux_file_fake_unbind_all();
    CHECK(crux_file_fake_bind_root(ROOT, "/volume/events") == CRUX_FILE_OK);
    CHECK(crux_security_event_store_attach(ROOT) == CRUX_OK);
}

static void make_file(uint32_t number, const char *content)
{
    char name[64];
    name_of(number, name, sizeof(name));
    crux_file_t *file = NULL;
    size_t count = 0;
    CHECK(crux_file_open_at(ROOT, name, CRUX_FILE_CREATE_REPLACE, &file) == CRUX_FILE_OK);
    if (content[0] != '\0') {
        CHECK(crux_file_write(file, content, strlen(content), &count) == CRUX_FILE_OK);
    }
    CHECK(crux_file_close(&file) == CRUX_FILE_OK);
}

/* The whole content of a file, or an empty string with false if it cannot be read. The store holds
 * its file as a writer until the drain's pass ends, which File lets no reader share, so this ends
 * the pass first, as the drain does. */
static bool read_file(const char *name, char *content, size_t capacity)
{
    crux_file_t *file = NULL;
    size_t count = 0;
    content[0] = '\0';
    if (registered != NULL) {
        close_sink();
    }
    if (crux_file_open_at(ROOT, name, CRUX_FILE_READ, &file) != CRUX_FILE_OK) {
        return false;
    }
    bool ok = crux_file_read(file, content, capacity - 1u, &count) == CRUX_FILE_OK;
    content[ok ? count : 0] = '\0';
    (void)crux_file_close(&file);
    return ok;
}

static bool read_number(uint32_t number, char *content, size_t capacity)
{
    char name[64];
    name_of(number, name, sizeof(name));
    return read_file(name, content, capacity);
}

typedef struct {
    unsigned count;
    uint64_t total;
    uint64_t largest;
    bool foreign;
} listing_t;

static listing_t list_root(void)
{
    listing_t listing = {0};
    crux_file_dir_t *dir = NULL;
    char name[64];
    crux_file_info_t info;
    bool end = false;
    CHECK(crux_file_dir_open(ROOT, &dir) == CRUX_FILE_OK);
    while (dir != NULL &&
           crux_file_dir_read(dir, name, sizeof(name), &info, &end) == CRUX_FILE_OK && !end) {
        if (strncmp(name, "events-", 7) == 0) {
            listing.count += 1;
            listing.total += info.size;
            listing.largest = info.size > listing.largest ? info.size : listing.largest;
        } else {
            listing.foreign = true;
        }
    }
    CHECK(crux_file_dir_close(&dir) == CRUX_FILE_OK);
    return listing;
}

/* Lines that a reader takes as events: those that start with evt= and end in a line feed. */
static unsigned events_in(const char *content, char lines[][CRUX_SECURITY_EVENT_LINE_MAX + 1u],
                          unsigned capacity)
{
    unsigned found = 0;
    const char *start = content;
    for (const char *end = strchr(start, '\n'); end != NULL; end = strchr(start, '\n')) {
        size_t length = (size_t)(end - start);
        if (length >= 4u && strncmp(start, "evt=", 4) == 0 && found < capacity &&
            length <= CRUX_SECURITY_EVENT_LINE_MAX) {
            memcpy(lines[found], start, length);
            lines[found][length] = '\0';
            found += 1;
        }
        start = end + 1;
    }
    return found;
}

static void line_of(unsigned sequence, char *line, size_t capacity)
{
    (void)snprintf(line, capacity,
                   "evt=access.login_failed seq=%u up=%u clock=none chan=web src=192.0.2.7 "
                   "user=operator subj=config.save res=denied",
                   sequence, sequence * 10u);
}

static char content[CONTENT_MAX];
static char events[256][CRUX_SECURITY_EVENT_LINE_MAX + 1u];

/* --- Cases -------------------------------------------------------------------------------------
 */

static void attach_registers_the_sink_and_passes_its_refusal(void)
{
    start();
    CHECK(registrations >= 1u);
    CHECK(registered->close != NULL);
    set_sink_answer = CRUX_ERR_INVALID_STATE;
    CHECK(crux_security_event_store_attach(ROOT) == CRUX_ERR_INVALID_STATE);
    set_sink_answer = CRUX_OK;
}

static void attach_makes_no_file_call(void)
{
    crux_file_fake_reset();
    unsigned before = crux_file_fake_calls(CRUX_FILE_FAKE_DIR_OPEN) +
                      crux_file_fake_calls(CRUX_FILE_FAKE_OPEN) +
                      crux_file_fake_calls(CRUX_FILE_FAKE_STAT);
    CHECK(crux_security_event_store_attach(ROOT) == CRUX_OK);
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_DIR_OPEN) +
              crux_file_fake_calls(CRUX_FILE_FAKE_OPEN) +
              crux_file_fake_calls(CRUX_FILE_FAKE_STAT) ==
          before);
}

static void the_first_line_makes_the_first_file(void)
{
    start();
    CHECK(put("evt=access.login_ok seq=1 clock=none res=ok"));
    CHECK(read_number(1, content, sizeof(content)));
    CHECK(strcmp(content, "evt=access.login_ok seq=1 clock=none res=ok\n") == 0);
    listing_t listing = list_root();
    CHECK(listing.count == 1u && !listing.foreign);
}

static void lines_append_in_order(void)
{
    start();
    CHECK(put("evt=a seq=1 res=ok"));
    CHECK(put("evt=b seq=2 res=denied"));
    CHECK(put("evt=c seq=3 res=failed"));
    CHECK(read_number(1, content, sizeof(content)));
    CHECK(strcmp(content, "evt=a seq=1 res=ok\nevt=b seq=2 res=denied\nevt=c seq=3 res=failed\n") ==
          0);
}

static void a_line_it_cannot_frame_is_refused(void)
{
    char long_line[CRUX_SECURITY_EVENT_LINE_MAX + 2u];
    memset(long_line, 'x', sizeof(long_line));
    long_line[sizeof(long_line) - 1u] = '\0';
    start();
    CHECK(!registered->write(registered->context, "evt=a", 0));
    CHECK(!put(long_line));
    CHECK(!put("evt=a seq=1\nevt=forged seq=2 res=ok"));
    CHECK(list_root().count == 0u);
    CHECK(put("evt=a seq=1 res=ok"));
}

/* A restart finds the earlier lines and appends after them (criterion 4 on the fake). */
static void a_restart_appends_after_the_earlier_lines(void)
{
    start();
    CHECK(put("evt=a seq=1 res=ok"));
    CHECK(put("evt=b seq=2 res=ok"));
    restart();
    CHECK(put("evt=c seq=1 res=ok"));
    CHECK(read_number(1, content, sizeof(content)));
    CHECK(strcmp(content, "evt=a seq=1 res=ok\nevt=b seq=2 res=ok\nevt=c seq=1 res=ok\n") == 0);
    CHECK(list_root().count == 1u);
}

/* Criterion 3: the bounds hold after every line, and the newest lines are kept. */
static void rotation_keeps_the_bounds_and_the_newest_lines(void)
{
    char line[CRUX_SECURITY_EVENT_LINE_MAX + 1u];
    const unsigned total = (unsigned)(FILES * FILE_BYTES / 60u) + 40u;
    start();
    for (unsigned sequence = 1; sequence <= total; ++sequence) {
        line_of(sequence, line, sizeof(line));
        CHECK(put(line));
        listing_t listing = list_root();
        CHECK(listing.count <= FILES);
        CHECK(listing.largest <= FILE_BYTES);
        CHECK(listing.total <= (uint64_t)FILES * FILE_BYTES);
    }
    CHECK(list_root().count == FILES);
    /* The newest file ends with the newest line, and the files hold an unbroken run up to it. */
    unsigned expected = total;
    uint32_t newest = 0;
    for (uint32_t number = 1; number < 1000u; ++number) {
        if (read_number(number, content, sizeof(content))) {
            newest = number;
        }
    }
    CHECK(newest > FILES);
    for (uint32_t number = newest; newest != 0u && number + FILES > newest && expected > 0u;
         --number) {
        CHECK(read_number(number, content, sizeof(content)));
        unsigned count = events_in(content, events, 256u);
        CHECK(count > 0u);
        for (unsigned index = count; index > 0u && expected > 0u; --index) {
            line_of(expected, line, sizeof(line));
            CHECK(strcmp(events[index - 1u], line) == 0);
            expected -= 1u;
        }
    }
    CHECK(newest > FILES && !read_number(newest - FILES, content, sizeof(content)));
}

/* Criterion 5: a partial last line is never read as an event, and the next line is whole. */
static void a_torn_last_line_is_closed_before_the_next(void)
{
    start();
    make_file(1, "evt=a seq=1 res=ok\nevt=b seq=2 up=");
    CHECK(put("evt=c seq=3 res=ok"));
    CHECK(read_number(1, content, sizeof(content)));
    CHECK(strcmp(content, "evt=a seq=1 res=ok\n#vt=b seq=2 up=\nevt=c seq=3 res=ok\n") == 0);
    unsigned count = events_in(content, events, 256u);
    CHECK(count == 2u);
    CHECK(strcmp(events[0], "evt=a seq=1 res=ok") == 0);
    CHECK(strcmp(events[1], "evt=c seq=3 res=ok") == 0);
}

static void a_file_with_no_line_feed_is_one_torn_line(void)
{
    start();
    make_file(1, "evt=x se");
    CHECK(put("evt=y seq=1 res=ok"));
    CHECK(read_number(1, content, sizeof(content)));
    CHECK(strcmp(content, "#vt=x se\nevt=y seq=1 res=ok\n") == 0);
}

static void an_empty_newest_file_is_used(void)
{
    start();
    make_file(4, "");
    CHECK(put("evt=y seq=1 res=ok"));
    CHECK(read_number(4, content, sizeof(content)));
    CHECK(strcmp(content, "evt=y seq=1 res=ok\n") == 0);
    CHECK(list_root().count == 1u);
}

/* A short write leaves a part of a line, which the next line closes. */
static void a_partial_write_is_closed_by_the_next_line(void)
{
    start();
    CHECK(put("evt=a seq=1 res=ok"));
    crux_file_fake_limit_write(5);
    CHECK(!put("evt=b seq=2 res=ok"));
    crux_file_fake_limit_write(SIZE_MAX);
    CHECK(put("evt=c seq=3 res=ok"));
    CHECK(read_number(1, content, sizeof(content)));
    CHECK(strcmp(content, "evt=a seq=1 res=ok\n#vt=b\nevt=c seq=3 res=ok\n") == 0);
}

/* Criterion 6 at the store: each failure is false, and the next line that can be kept is kept. */
static void an_unbound_root_fails_until_it_is_bound(void)
{
    crux_file_fake_reset();
    CHECK(crux_security_event_store_attach(ROOT) == CRUX_OK);
    CHECK(!put("evt=a seq=1 res=ok"));
    CHECK(!put("evt=b seq=2 res=ok"));
    CHECK(crux_file_fake_bind_root(ROOT, "/volume/events") == CRUX_FILE_OK);
    CHECK(put("evt=c seq=3 res=ok"));
    CHECK(read_number(1, content, sizeof(content)));
    CHECK(strcmp(content, "evt=c seq=3 res=ok\n") == 0);
}

static void each_file_error_fails_one_line(void)
{
    static const crux_file_fake_op_t ops[] = {
        CRUX_FILE_FAKE_DIR_OPEN, CRUX_FILE_FAKE_DIR_READ, CRUX_FILE_FAKE_OPEN,  CRUX_FILE_FAKE_READ,
        CRUX_FILE_FAKE_SEEK,     CRUX_FILE_FAKE_SIZE,     CRUX_FILE_FAKE_WRITE, CRUX_FILE_FAKE_SYNC,
    };
    for (size_t index = 0; index < sizeof(ops) / sizeof(ops[0]); ++index) {
        start();
        make_file(1, "evt=a seq=1 res=ok\nevt=b");
        crux_file_fake_fail(ops[index], 0, CRUX_FILE_ERR_IO);
        bool kept = put("evt=c seq=2 res=ok");
        CHECK(!kept || crux_file_fake_calls(ops[index]) == 0u);
        CHECK(put("evt=d seq=3 res=ok"));
        CHECK(read_number(1, content, sizeof(content)));
        unsigned count = events_in(content, events, 256u);
        CHECK(count >= 2u);
        CHECK(count > 0u && strcmp(events[count - 1u], "evt=d seq=3 res=ok") == 0);
        CHECK(content[0] != '\0' && content[strlen(content) - 1u] == '\n');
        if (failures != 0) {
            printf("  after a failure of op %u\n", (unsigned)ops[index]);
        }
    }
}

static void a_full_limited_root_fails_until_space_returns(void)
{
    char line[CRUX_SECURITY_EVENT_LINE_MAX + 1u];
    crux_file_fake_reset();
    /* Room for two whole files, so the third cannot be made. */
    CHECK(crux_file_fake_bind_root_limited(ROOT, "/volume/events", 2u * FILE_BYTES, 512u) ==
          CRUX_FILE_OK);
    CHECK(crux_security_event_store_attach(ROOT) == CRUX_OK);
    unsigned sequence = 1;
    bool kept = true;
    for (; kept && sequence < 10000u; ++sequence) {
        line_of(sequence, line, sizeof(line));
        kept = put(line);
    }
    CHECK(!kept);
    CHECK(list_root().total <= 2u * FILE_BYTES);
    line_of(sequence, line, sizeof(line));
    CHECK(!put(line));
    CHECK(crux_file_remove_at(ROOT, "events-0000000001.log") == CRUX_FILE_OK);
    line_of(sequence + 1u, line, sizeof(line));
    CHECK(put(line));
    listing_t listing = list_root();
    CHECK(listing.total <= 2u * FILE_BYTES);
    CHECK(listing.count <= FILES);
}

static void foreign_files_stay_and_stale_numbers_go(void)
{
    start();
    crux_file_fake_add_file(ROOT, "notes.txt", 10);
    crux_file_fake_add_file(ROOT, "events-x.log", 10);
    for (uint32_t number = 1; number <= FILES + 2u; ++number) {
        make_file(number, "evt=a seq=1 res=ok\n");
    }
    CHECK(put("evt=b seq=2 res=ok"));
    listing_t listing = list_root();
    CHECK(listing.count == FILES + 1u); /* events-x.log has the prefix but is not a store file. */
    CHECK(listing.foreign);
    CHECK(crux_file_fake_exists(ROOT, "notes.txt"));
    CHECK(crux_file_fake_exists(ROOT, "events-x.log"));
    CHECK(!read_number(1, content, sizeof(content)));
    CHECK(!read_number(2, content, sizeof(content)));
    CHECK(read_number(FILES + 2u, content, sizeof(content)));
    CHECK(strcmp(content, "evt=a seq=1 res=ok\nevt=b seq=2 res=ok\n") == 0);
}

/* After an image lowers the number of files, the root holds more store files than the window. No
 * line is stored while more than FILES store files are left, and the store gets there within a few
 * lines. */
static void a_lowered_file_count_is_met_before_a_line_is_kept(uint32_t stale)
{
    start();
    for (uint32_t number = 1; number <= FILES + stale; ++number) {
        make_file(number, "evt=a seq=1 res=ok\n");
    }
    bool kept = false;
    for (unsigned tries = 0; !kept && tries < 3u; ++tries) {
        kept = put("evt=b seq=2 res=ok");
        CHECK(!kept || list_root().count <= FILES);
    }
    CHECK(kept);
    CHECK(list_root().count == FILES);
    CHECK(read_number(FILES + stale, content, sizeof(content)));
    CHECK(strcmp(content, "evt=a seq=1 res=ok\nevt=b seq=2 res=ok\n") == 0);
}

/* The current file of FILE_BYTES whose last line was torn: closing that line must not take the file
 * past FILE_BYTES. */
static char full_file[FILE_BYTES + 1u];
static const char full_first[] = "evt=a seq=1 res=ok\n";

static void make_full_torn_file(void)
{
    const size_t first = sizeof(full_first) - 1u;
    memcpy(full_file, full_first, first);
    memcpy(&full_file[first], "evt=b seq=2 up=", 15u);
    memset(&full_file[first + 15u], 'f', FILE_BYTES - first - 15u);
    full_file[FILE_BYTES] = '\0';
    make_file(1, full_file);
}

static void a_torn_line_in_a_full_file_is_closed_within_the_size(void)
{
    const size_t first = sizeof(full_first) - 1u;
    start();
    make_full_torn_file();
    CHECK(put("evt=c seq=3 res=ok"));
    CHECK(list_root().largest <= FILE_BYTES);
    CHECK(read_number(1, content, sizeof(content)));
    CHECK(strlen(content) <= FILE_BYTES);
    CHECK(strncmp(content, full_first, first) == 0 && content[first] == '#');
    CHECK(strstr(content, "\nevt=b") == NULL);
    CHECK(events_in(content, events, 256u) == 1u && strcmp(events[0], "evt=a seq=1 res=ok") == 0);
    CHECK(read_number(2, content, sizeof(content)));
    CHECK(strcmp(content, "evt=c seq=3 res=ok\n") == 0);
}

static void a_cut_while_closing_a_torn_line_in_a_full_file(bool through)
{
    uint32_t walked = 0;
    for (uint32_t cut = 0; cut < 2u * CRUX_SECURITY_EVENT_LINE_MAX; ++cut) {
        start();
        make_full_torn_file();
        if (through) {
            crux_file_fake_write_through(1);
        }
        crux_file_fake_cut_after(cut, NULL);
        bool kept = put("evt=c seq=3 res=ok");
        power_cycle();
        CHECK(put("evt=d seq=4 res=ok"));
        CHECK(list_root().largest <= FILE_BYTES);
        CHECK(read_number(1, content, sizeof(content)));
        CHECK(strstr(content, "\nevt=b") == NULL);
        CHECK(events_in(content, events, 256u) == 1u);
        CHECK(read_number(2, content, sizeof(content)));
        unsigned count = events_in(content, events, 256u);
        CHECK(count >= 1u && count <= 2u);
        CHECK(count >= 1u && strcmp(events[count - 1u], "evt=d seq=4 res=ok") == 0);
        CHECK(!kept || (count == 2u && strcmp(events[0], "evt=c seq=3 res=ok") == 0));
        if (kept) {
            walked = cut;
            break;
        }
    }
    /* Mark, create and the line: at least three. */
    CHECK(walked >= 3u);
}

static void numbers_wrap_after_the_largest(void)
{
    char filler[FILE_BYTES + 1u];
    memset(filler, 'f', FILE_BYTES - 1u);
    filler[FILE_BYTES - 1u] = '\n';
    filler[FILE_BYTES] = '\0';
    start();
    make_file(UINT32_MAX - 1u, "evt=old seq=1 res=ok\n");
    make_file(UINT32_MAX, filler);
    CHECK(put("evt=new seq=2 res=ok"));
    CHECK(read_number(0, content, sizeof(content)));
    CHECK(strcmp(content, "evt=new seq=2 res=ok\n") == 0);
    restart();
    CHECK(put("evt=next seq=3 res=ok"));
    CHECK(read_number(0, content, sizeof(content)));
    CHECK(strcmp(content, "evt=new seq=2 res=ok\nevt=next seq=3 res=ok\n") == 0);
    CHECK(list_root().count <= FILES);
}

/* Criterion 9 at the store: close releases the file, so a reader can open it, and the next line
 * opens it again. */
static void close_releases_the_file(void)
{
    crux_file_t *reader = NULL;
    start();
    CHECK(put("evt=a seq=1 res=ok"));
    CHECK(crux_file_open_at(ROOT, "events-0000000001.log", CRUX_FILE_READ, &reader) ==
          CRUX_FILE_ERR_INVALID_STATE);
    close_sink();
    CHECK(crux_file_open_at(ROOT, "events-0000000001.log", CRUX_FILE_READ, &reader) ==
          CRUX_FILE_OK);
    CHECK(crux_file_close(&reader) == CRUX_FILE_OK);
    close_sink(); /* A second close has nothing to do. */
    CHECK(put("evt=b seq=2 res=ok"));
    /* The store holds it again. */
    CHECK(crux_file_open_at(ROOT, "events-0000000001.log", CRUX_FILE_READ, &reader) ==
          CRUX_FILE_ERR_INVALID_STATE);
    CHECK(read_number(1, content, sizeof(content)));
    CHECK(strcmp(content, "evt=a seq=1 res=ok\nevt=b seq=2 res=ok\n") == 0);
}

/* What a reader may find after a cut at each mutation of one line: only whole lines that were
 * written, and after power returns the next line is whole and last. */
static void a_cut_at_any_step_leaves_only_whole_lines(bool through, bool at_the_limit)
{
    char line[CRUX_SECURITY_EVENT_LINE_MAX + 1u];
    uint32_t walked = 0;
    /* With write through of one byte, each byte of the line is its own mutation. */
    for (uint32_t cut = 0; cut < 2u * CRUX_SECURITY_EVENT_LINE_MAX; ++cut) {
        start();
        unsigned written = 0;
        if (at_the_limit) {
            /* Fill every file the window holds, so that the line under test both removes the oldest
             * file and makes a new one. */
            for (bool room = true; room;) {
                line_of(written + 1u, line, sizeof(line));
                crux_file_info_t info = {0};
                char name[64];
                name_of(FILES, name, sizeof(name));
                bool last_file = crux_file_stat(ROOT, name, &info) == CRUX_FILE_OK;
                room = !last_file || info.size + strlen(line) + 1u <= FILE_BYTES;
                if (room) {
                    bool filled = put(line);
                    CHECK(filled);
                    room = filled;
                    written += 1u;
                }
            }
            close_sink();
            CHECK(list_root().count == FILES);
        } else {
            line_of(++written, line, sizeof(line));
            CHECK(put(line));
            close_sink();
        }
        if (through) {
            crux_file_fake_write_through(1);
        }
        uint32_t base = crux_file_fake_mutations();
        crux_file_fake_cut_after(cut, NULL);
        line_of(written + 1u, line, sizeof(line));
        bool kept = put(line);
        /* The fake counts only mutations that happened, so a cut inside the line leaves exactly
         * cut of them; a line with fewer mutations than the cut is kept whole. */
        uint32_t made = crux_file_fake_mutations() - base;
        CHECK(kept ? made <= cut : made == cut);
        power_cycle();
        /* What the cut left, before the store runs again. */
        CHECK(list_root().count <= FILES);
        CHECK(list_root().total <= (uint64_t)FILES * FILE_BYTES);
        line_of(written + 2u, line, sizeof(line));
        CHECK(put(line));
        close_sink();
        /* The files hold whole lines of this run, in order, with no gap but the line that the cut
         * may have lost, and the newest line is the last. */
        unsigned last = 0;
        bool lost_one = false;
        for (uint32_t number = 1; number <= FILES + 1u; ++number) {
            if (!read_number(number, content, sizeof(content))) {
                continue;
            }
            CHECK(content[0] == '\0' || content[strlen(content) - 1u] == '\n');
            unsigned count = events_in(content, events, 256u);
            for (unsigned index = 0; index < count; ++index) {
                unsigned sequence = 0;
                CHECK(sscanf(events[index], "evt=access.login_failed seq=%u", &sequence) == 1);
                line_of(sequence, line, sizeof(line));
                CHECK(strcmp(events[index], line) == 0);
                if (last != 0u && sequence == last + 2u && sequence == written + 2u) {
                    lost_one = true;
                } else {
                    CHECK(last == 0u || sequence == last + 1u);
                }
                last = sequence;
            }
        }
        CHECK(last == written + 2u);
        CHECK(list_root().count <= FILES);
        CHECK(!(kept && lost_one));
        if (kept) {
            walked = cut;
            break; /* This cut came after the last mutation of the line. */
        }
    }
    /* A rotation removes, creates and writes; a plain line at least writes. */
    CHECK(walked >= (at_the_limit ? 3u : 1u));
}

/* A cut while the store closes a torn line must never leave the torn bytes as a line that a reader
 * takes as an event. */
static void a_cut_while_closing_a_torn_line_never_makes_it_an_event(bool through)
{
    uint32_t walked = 0;
    for (uint32_t cut = 0; cut < 2u * CRUX_SECURITY_EVENT_LINE_MAX; ++cut) {
        start();
        make_file(1, "evt=a seq=1 res=ok\nevt=b seq=2 up=");
        if (through) {
            crux_file_fake_write_through(1);
        }
        crux_file_fake_cut_after(cut, NULL);
        bool kept = put("evt=c seq=3 res=ok");
        power_cycle();
        CHECK(put("evt=d seq=4 res=ok"));
        CHECK(read_number(1, content, sizeof(content)));
        unsigned count = events_in(content, events, 256u);
        CHECK(count >= 2u && count <= 3u);
        CHECK(count >= 1u && strcmp(events[0], "evt=a seq=1 res=ok") == 0);
        CHECK(count < 3u || strcmp(events[1], "evt=c seq=3 res=ok") == 0);
        CHECK(count >= 1u && strcmp(events[count - 1u], "evt=d seq=4 res=ok") == 0);
        CHECK(!kept || count == 3u);
        CHECK(strstr(content, "\nevt=b") == NULL);
        if (kept) {
            walked = cut;
            break;
        }
    }
    /* Mark, line feed and the line: at least three. */
    CHECK(walked >= 3u);
}

int main(void)
{
    /* Unbuffered, so that a run that a timeout stops still shows its failures. */
    (void)setvbuf(stdout, NULL, _IONBF, 0);
    attach_registers_the_sink_and_passes_its_refusal();
    attach_makes_no_file_call();
    the_first_line_makes_the_first_file();
    lines_append_in_order();
    a_line_it_cannot_frame_is_refused();
    a_restart_appends_after_the_earlier_lines();
    rotation_keeps_the_bounds_and_the_newest_lines();
    a_torn_last_line_is_closed_before_the_next();
    a_file_with_no_line_feed_is_one_torn_line();
    an_empty_newest_file_is_used();
    a_partial_write_is_closed_by_the_next_line();
    an_unbound_root_fails_until_it_is_bound();
    each_file_error_fails_one_line();
    a_full_limited_root_fails_until_space_returns();
    foreign_files_stay_and_stale_numbers_go();
    a_lowered_file_count_is_met_before_a_line_is_kept(20u);
    a_lowered_file_count_is_met_before_a_line_is_kept(40u);
    a_torn_line_in_a_full_file_is_closed_within_the_size();
    a_cut_while_closing_a_torn_line_in_a_full_file(false);
    a_cut_while_closing_a_torn_line_in_a_full_file(true);
    numbers_wrap_after_the_largest();
    close_releases_the_file();
    a_cut_at_any_step_leaves_only_whole_lines(false, false);
    a_cut_at_any_step_leaves_only_whole_lines(true, false);
    a_cut_at_any_step_leaves_only_whole_lines(false, true);
    a_cut_at_any_step_leaves_only_whole_lines(true, true);
    a_cut_while_closing_a_torn_line_never_makes_it_an_event(false);
    a_cut_while_closing_a_torn_line_never_makes_it_an_event(true);
    printf("security_event_store_file: %u checks, %u failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
