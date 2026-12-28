/* SPDX-License-Identifier: Apache-2.0 */
/* The shared line files over the in-memory File fake: what their parameters change. Rotation, torn
 * lines, faults and power cuts are covered through the security event store
 * (tests/security_event/store_file.c), which is built on the same source. */
#include "fake_file.h"
#include "line_files.h"

#include <stdio.h>
#include <string.h>

#define ROOT ((crux_file_root_t)1)
#define LINE_MAX_BYTES 32u

static unsigned checks, failures;

#define CHECK(expression)                                                                          \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(expression)) {                                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expression);                           \
            ++failures;                                                                            \
        }                                                                                          \
    } while (0)

static char each_text[LINE_MAX_BYTES + 1u];
static char pass_text[LINE_MAX_BYTES + 1u];
/* Three 10-byte lines, with their line feeds, fill a file of 33 bytes. */
static const crux_file_lines_config_t each_config = {
    .prefix = "each-",
    .file_bytes = 33u,
    .files = 2u,
    .text = each_text,
    .line_max = LINE_MAX_BYTES,
    .sync_each_line = true,
};
static const crux_file_lines_config_t pass_config = {
    .prefix = "pass-",
    .file_bytes = 33u,
    .files = 3u,
    .text = pass_text,
    .line_max = LINE_MAX_BYTES,
    .sync_each_line = false,
};
static crux_file_lines_t each;
static crux_file_lines_t pass;

static void start(void)
{
    (void)crux_file_lines_close(&each);
    (void)crux_file_lines_close(&pass);
    crux_file_fake_reset();
    CHECK(crux_file_fake_bind_root(ROOT, "/volume/lines") == CRUX_FILE_OK);
    CHECK(crux_file_lines_init(&each, &each_config, ROOT) == CRUX_FILE_OK);
    CHECK(crux_file_lines_init(&pass, &pass_config, ROOT) == CRUX_FILE_OK);
}

static crux_file_result_t put(crux_file_lines_t *files, const char *line)
{
    return crux_file_lines_write(files, line, strlen(line));
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the name, then what it holds. */
static bool holds(const char *name, const char *expected)
{
    char content[64] = {0};
    size_t count = 0;
    crux_file_t *file = NULL;
    if (crux_file_open_at(ROOT, name, CRUX_FILE_READ, &file) != CRUX_FILE_OK) {
        return false;
    }
    bool ok = crux_file_read(file, content, sizeof(content) - 1u, &count) == CRUX_FILE_OK;
    (void)crux_file_close(&file);
    return ok && strcmp(content, expected) == 0;
}

/* Two users in one root: each keeps its own state, prefix and number of files. */
static void two_users_never_touch_each_others_files(void)
{
    start();
    CHECK(put(&pass, "pass line1") == CRUX_FILE_OK);
    for (unsigned index = 0; index < 10u; ++index) {
        CHECK(put(&each, "each line1") == CRUX_FILE_OK);
    }
    CHECK(put(&pass, "pass line2") == CRUX_FILE_OK);
    CHECK(crux_file_lines_close(&each) == CRUX_FILE_OK);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK);
    CHECK(holds("pass-0000000001.log", "pass line1\npass line2\n"));
    CHECK(!crux_file_fake_exists(ROOT, "each-0000000002.log"));
    CHECK(holds("each-0000000003.log", "each line1\neach line1\neach line1\n"));
    CHECK(holds("each-0000000004.log", "each line1\n"));
}

static void each_line_is_synced_and_the_close_adds_none(void)
{
    start();
    CHECK(put(&each, "one") == CRUX_FILE_OK);
    CHECK(put(&each, "two") == CRUX_FILE_OK);
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_SYNC) == 2u);
    CHECK(crux_file_lines_close(&each) == CRUX_FILE_OK);
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_SYNC) == 2u);
}

static void a_pass_is_synced_once_when_it_closes(void)
{
    start();
    CHECK(put(&pass, "one") == CRUX_FILE_OK);
    CHECK(put(&pass, "two") == CRUX_FILE_OK);
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_SYNC) == 0u);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK);
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_SYNC) == 1u);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK); /* Nothing is held. */
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_SYNC) == 1u);
    CHECK(holds("pass-0000000001.log", "one\ntwo\n"));
}

/* A full file is synced before the next one starts, and a failure there is the line's failure. */
static void a_rotation_inside_a_pass_syncs_the_full_file(void)
{
    start();
    for (unsigned index = 0; index < 4u; ++index) {
        CHECK(put(&pass, "0123456789") == CRUX_FILE_OK);
    }
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_SYNC) == 1u);
    CHECK(crux_file_fake_exists(ROOT, "pass-0000000002.log"));

    start();
    for (unsigned index = 0; index < 3u; ++index) {
        CHECK(put(&pass, "0123456789") == CRUX_FILE_OK);
    }
    crux_file_fake_fail(CRUX_FILE_FAKE_SYNC, 0, CRUX_FILE_ERR_IO);
    CHECK(put(&pass, "0123456789") == CRUX_FILE_ERR_IO);
    CHECK(!crux_file_fake_exists(ROOT, "pass-0000000002.log"));
}

static void a_failed_sync_or_close_of_a_pass_is_reported(void)
{
    start();
    CHECK(put(&pass, "one") == CRUX_FILE_OK);
    crux_file_fake_fail(CRUX_FILE_FAKE_SYNC, 0, CRUX_FILE_ERR_NO_SPACE);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_ERR_NO_SPACE);
    CHECK(put(&pass, "two") == CRUX_FILE_OK);
    crux_file_fake_fail(CRUX_FILE_FAKE_CLOSE, 0, CRUX_FILE_ERR_IO);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_ERR_IO);
}

static unsigned syncs_told;

static void count_sync(void *context)
{
    CHECK(context == &pass);
    ++syncs_told;
}

/* Told after each sync that worked: at a change of the file and at the close. */
static void a_caller_can_learn_that_its_lines_are_synced(void)
{
    start();
    CHECK(pass.synced == NULL);
    pass.synced = count_sync;
    pass.context = &pass;
    syncs_told = 0;
    for (unsigned index = 0; index < 3u; ++index) {
        CHECK(put(&pass, "ten bytes.") == CRUX_FILE_OK);
    }
    CHECK(syncs_told == 0u);
    CHECK(put(&pass, "ten bytes.") == CRUX_FILE_OK); /* In a new file. */
    CHECK(syncs_told == 1u);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK && syncs_told == 2u);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK && syncs_told == 2u);
    CHECK(put(&pass, "one") == CRUX_FILE_OK);
    crux_file_fake_fail(CRUX_FILE_FAKE_SYNC, 0, CRUX_FILE_ERR_IO);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_ERR_IO && syncs_told == 2u);
}

/* Starting over gives up a held file, so it must not hide that lines may be lost. */
static void starting_over_reports_a_failed_sync_or_close(void)
{
    static const crux_file_fake_op_t operations[] = {CRUX_FILE_FAKE_SYNC, CRUX_FILE_FAKE_CLOSE};
    for (size_t index = 0; index < sizeof(operations) / sizeof(operations[0]); ++index) {
        start();
        CHECK(put(&pass, "one") == CRUX_FILE_OK);
        crux_file_fake_fail(operations[index], 0, CRUX_FILE_ERR_IO);
        CHECK(crux_file_lines_init(&pass, &pass_config, ROOT) == CRUX_FILE_ERR_IO);
        /* It started over all the same, and nothing is left to report. */
        CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK);
        CHECK(put(&pass, "two") == CRUX_FILE_OK);
        CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK);
    }
    /* Lines that were synced are kept, so there is nothing to report. */
    start();
    CHECK(put(&each, "one") == CRUX_FILE_OK);
    crux_file_fake_fail(CRUX_FILE_FAKE_CLOSE, 0, CRUX_FILE_ERR_IO);
    CHECK(crux_file_lines_init(&each, &each_config, ROOT) == CRUX_FILE_OK);
}

/* The lines before the failed one were accepted and not synced. Giving up the file syncs them. */
static void a_failed_write_keeps_the_lines_before_it(void)
{
    start();
    CHECK(put(&pass, "one") == CRUX_FILE_OK);
    CHECK(put(&pass, "two") == CRUX_FILE_OK);
    crux_file_fake_fail(CRUX_FILE_FAKE_WRITE, 0, CRUX_FILE_ERR_IO);
    CHECK(put(&pass, "three") == CRUX_FILE_ERR_IO);
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_SYNC) == 1u);
    CHECK(pass.lost == 0u);
    CHECK(holds("pass-0000000001.log", "one\ntwo\n"));
    CHECK(put(&pass, "four") == CRUX_FILE_OK);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK);
    CHECK(holds("pass-0000000001.log", "one\ntwo\nfour\n"));

    /* A write that stops half way leaves a torn line, which the next open closes. */
    start();
    CHECK(put(&pass, "one") == CRUX_FILE_OK);
    crux_file_fake_limit_write(3u);
    CHECK(put(&pass, "three") == CRUX_FILE_PARTIAL);
    crux_file_fake_limit_write(SIZE_MAX);
    CHECK(put(&pass, "four") == CRUX_FILE_OK);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK);
    CHECK(holds("pass-0000000001.log", "one\n#hr\nfour\n"));
    CHECK(pass.lost == 0u);
}

/* The user cannot see the sync inside a failed write, so the lines that it lost are counted. */
static void lines_whose_sync_failed_are_counted(void)
{
    start();
    CHECK(put(&pass, "one") == CRUX_FILE_OK);
    CHECK(put(&pass, "two") == CRUX_FILE_OK);
    crux_file_fake_fail(CRUX_FILE_FAKE_WRITE, 0, CRUX_FILE_ERR_IO);
    crux_file_fake_fail(CRUX_FILE_FAKE_SYNC, 0, CRUX_FILE_ERR_IO);
    CHECK(put(&pass, "three") == CRUX_FILE_ERR_IO);
    CHECK(pass.lost == 2u); /* "three" is not one of them: its own result said so. */
    CHECK(put(&pass, "four") == CRUX_FILE_OK);
    crux_file_fake_fail(CRUX_FILE_FAKE_CLOSE, 0, CRUX_FILE_ERR_IO);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_ERR_IO);
    CHECK(pass.lost == 3u);

    /* At a rotation. */
    start();
    CHECK(pass.lost == 0u); /* An init starts the count again. */
    for (unsigned index = 0; index < 3u; ++index) {
        CHECK(put(&pass, "0123456789") == CRUX_FILE_OK);
    }
    crux_file_fake_fail(CRUX_FILE_FAKE_SYNC, 0, CRUX_FILE_ERR_IO);
    CHECK(put(&pass, "0123456789") == CRUX_FILE_ERR_IO);
    CHECK(pass.lost == 3u);

    /* Starting over: the count is that of the files it gave up. */
    start();
    CHECK(put(&pass, "one") == CRUX_FILE_OK);
    crux_file_fake_fail(CRUX_FILE_FAKE_SYNC, 0, CRUX_FILE_ERR_IO);
    CHECK(crux_file_lines_init(&pass, &pass_config, ROOT) == CRUX_FILE_ERR_IO);
    CHECK(pass.lost == 1u);

    /* A line that was synced is never lost. */
    start();
    CHECK(put(&each, "one") == CRUX_FILE_OK);
    crux_file_fake_fail(CRUX_FILE_FAKE_WRITE, 0, CRUX_FILE_ERR_IO);
    CHECK(put(&each, "two") == CRUX_FILE_ERR_IO);
    CHECK(each.lost == 0u);
}

/* As after a power loss: what had not reached the medium is gone. */
static void power_cycle(void)
{
    (void)crux_file_lines_close(&pass);
    crux_file_fake_cut_after(0, NULL);
    crux_file_fake_power_on();
    crux_file_fake_write_through(0);
    crux_file_fake_unbind_all();
    CHECK(crux_file_fake_bind_root(ROOT, "/volume/lines") == CRUX_FILE_OK);
    (void)crux_file_lines_init(&pass, &pass_config, ROOT);
}

/* Appends the whole lines of the files, which start with 'a', in the order of the files. */
static void collect(char *lines, size_t size)
{
    char name[32];
    size_t used = 0;
    for (unsigned number = 1; number < 9u; ++number) {
        char content[64] = {0};
        size_t count = 0;
        crux_file_t *file = NULL;
        (void)snprintf(name, sizeof(name), "pass-%010u.log", number);
        if (crux_file_open_at(ROOT, name, CRUX_FILE_READ, &file) != CRUX_FILE_OK) {
            continue;
        }
        CHECK(crux_file_read(file, content, sizeof(content) - 1u, &count) == CRUX_FILE_OK);
        (void)crux_file_close(&file);
        for (char *line = content; *line != '\0';) {
            char *end = strchr(line, '\n');
            if (end == NULL) {
                break;
            }
            *end = '\0';
            if (line[0] != '#') {
                int length = snprintf(&lines[used], size - used, "%s ", line);
                used += (size_t)length;
            }
            line = end + 1;
        }
    }
}

/* A cut at every mutation of a pass that also rotates. The pass before it is kept, what is left of
 * the cut pass is its first lines, and the next pass goes on. */
static void a_cut_inside_a_pass_keeps_its_first_lines_only(void)
{
    static const char *const cut_pass[] = {"a2........", "a3........", "a4........", "a5........"};
    for (unsigned through = 0; through < 2u; ++through) {
        bool finished = false;
        unsigned cuts = 0;
        unsigned shortest = 5u;
        for (uint32_t cut = 0; !finished && cut < 200u; ++cut) {
            start();
            CHECK(put(&pass, "a1........") == CRUX_FILE_OK);
            CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK);
            crux_file_fake_write_through(through);
            crux_file_fake_cut_after(cut, NULL);
            finished = true;
            for (size_t index = 0; finished && index < 4u; ++index) {
                finished = put(&pass, cut_pass[index]) == CRUX_FILE_OK;
            }
            finished = crux_file_lines_close(&pass) == CRUX_FILE_OK && finished;
            power_cycle();
            CHECK(put(&pass, "a9........") == CRUX_FILE_OK);
            CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK);
            char lines[128] = {0};
            collect(lines, sizeof(lines));
            unsigned kept = (unsigned)(strlen(lines) / 11u) - 1u;
            char expected[128] = "a1........ ";
            size_t used = strlen(expected);
            for (unsigned index = 1; index < kept && index < 5u; ++index) {
                (void)snprintf(&expected[used], sizeof(expected) - used, "%s ",
                               cut_pass[index - 1u]);
                used = strlen(expected);
            }
            (void)snprintf(&expected[used], sizeof(expected) - used, "a9........ ");
            CHECK(strcmp(lines, expected) == 0);
            CHECK(!finished || kept == 5u);
            shortest = kept < shortest ? kept : shortest;
            ++cuts;
        }
        CHECK(finished);
        CHECK(cuts > 3u);
        CHECK(shortest == 1u);
    }
}

/* For a full volume: the oldest file goes, and never the newest. */
static void the_oldest_file_can_be_removed(void)
{
    start();
    CHECK(crux_file_lines_remove_oldest(&pass) == CRUX_FILE_ERR_NOT_FOUND);
    for (unsigned index = 0; index < 7u; ++index) {
        CHECK(put(&pass, "0123456789") == CRUX_FILE_OK);
    }
    CHECK(put(&each, "another") == CRUX_FILE_OK);
    /* A held file is in use, so it must be given up first. */
    CHECK(crux_file_lines_remove_oldest(&pass) == CRUX_FILE_ERR_INVALID_STATE);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK);
    CHECK(crux_file_lines_remove_oldest(&pass) == CRUX_FILE_OK);
    CHECK(!crux_file_fake_exists(ROOT, "pass-0000000001.log"));
    CHECK(crux_file_fake_exists(ROOT, "pass-0000000002.log"));
    CHECK(crux_file_lines_remove_oldest(&pass) == CRUX_FILE_OK);
    CHECK(!crux_file_fake_exists(ROOT, "pass-0000000002.log"));
    CHECK(crux_file_lines_remove_oldest(&pass) == CRUX_FILE_ERR_NOT_FOUND);
    CHECK(crux_file_fake_exists(ROOT, "pass-0000000003.log"));
    CHECK(crux_file_fake_exists(ROOT, "each-0000000001.log"));
    CHECK(put(&pass, "next") == CRUX_FILE_OK);
    CHECK(crux_file_lines_close(&pass) == CRUX_FILE_OK);
    CHECK(holds("pass-0000000003.log", "0123456789\nnext\n"));

    /* Across the wrap of the number, the oldest is the one before it. */
    start();
    crux_file_t *file = NULL;
    CHECK(crux_file_open_at(ROOT, "pass-4294967295.log", CRUX_FILE_CREATE_REPLACE, &file) ==
          CRUX_FILE_OK);
    CHECK(crux_file_close(&file) == CRUX_FILE_OK);
    CHECK(crux_file_open_at(ROOT, "pass-0000000000.log", CRUX_FILE_CREATE_REPLACE, &file) ==
          CRUX_FILE_OK);
    CHECK(crux_file_close(&file) == CRUX_FILE_OK);
    CHECK(crux_file_lines_remove_oldest(&pass) == CRUX_FILE_OK);
    CHECK(!crux_file_fake_exists(ROOT, "pass-4294967295.log"));
    CHECK(crux_file_fake_exists(ROOT, "pass-0000000000.log"));

    start();
    crux_file_fake_fail(CRUX_FILE_FAKE_DIR_OPEN, 0, CRUX_FILE_ERR_IO);
    CHECK(crux_file_lines_remove_oldest(&pass) == CRUX_FILE_ERR_IO);
}

static void a_line_it_cannot_frame_is_refused(void)
{
    char line[LINE_MAX_BYTES + 1u];
    memset(line, 'x', sizeof(line));
    start();
    CHECK(crux_file_lines_write(&each, line, 0u) == CRUX_FILE_ERR_INVALID_ARGUMENT);
    CHECK(crux_file_lines_write(&each, line, sizeof(line)) == CRUX_FILE_ERR_INVALID_ARGUMENT);
    CHECK(crux_file_lines_write(&each, "a\nb", 3u) == CRUX_FILE_ERR_INVALID_ARGUMENT);
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_OPEN) == 0u);
    CHECK(crux_file_lines_write(&each, line, LINE_MAX_BYTES) == CRUX_FILE_OK);
}

int main(void)
{
    (void)setvbuf(stdout, NULL, _IONBF, 0);
    two_users_never_touch_each_others_files();
    each_line_is_synced_and_the_close_adds_none();
    a_pass_is_synced_once_when_it_closes();
    a_rotation_inside_a_pass_syncs_the_full_file();
    a_failed_sync_or_close_of_a_pass_is_reported();
    a_caller_can_learn_that_its_lines_are_synced();
    starting_over_reports_a_failed_sync_or_close();
    a_failed_write_keeps_the_lines_before_it();
    lines_whose_sync_failed_are_counted();
    a_cut_inside_a_pass_keeps_its_first_lines_only();
    the_oldest_file_can_be_removed();
    a_line_it_cannot_frame_is_refused();
    printf("file_line_files: %u checks, %u failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
