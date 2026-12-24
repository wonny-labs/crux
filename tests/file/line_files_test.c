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
    starting_over_reports_a_failed_sync_or_close();
    a_line_it_cannot_frame_is_refused();
    printf("file_line_files: %u checks, %u failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
