/* SPDX-License-Identifier: Apache-2.0 */

/* The log files of the framework on the persistent volume, in an image that turns them on by the
 * defaults alone. CMakeLists.txt builds one image per case, because the start runs once per
 * program.
 *
 *   VOLUME_LOG_POWER_CUT  a power cut at each write and flush command of a series of log writes
 *                         that ends one file and removes the oldest
 *   VOLUME_LOG_SMALL      a volume that is too small for the limits of everything on it
 *   VOLUME_LOG_BLANK      a volume that does not mount
 *
 * The replay works as in test_volume_power_cut.c: every pass starts from the same bytes on the
 * medium, and from the cut on no command runs. After each cut the volume mounts, every line that a
 * sync acknowledged is in the files, the files keep their total limit, and writing goes on. The
 * lines hold times, so two passes can differ by a command. The replay therefore ends with the first
 * pass that does not reach its cut.
 *
 * What this scenario cannot show: a cut inside a command, what a real eMMC does, or timing. */

#include "volume_disk.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/app.h>
#include <crux/file.h>
#include <crux/log_file.h>
#include <crux/logging.h>
#include <emmc_sim.h>
#include <zephyr/ztest.h>

/* The File root of the log files, as framework/src/storage_port.h numbers it. */
#define LOGS_ROOT 5

ZTEST_SUITE(persistent_volume, NULL, NULL, NULL, NULL, NULL);

#ifdef VOLUME_LOG_POWER_CUT

/* Private to Crux File: counts the bytes of a root again, as the binding of a restart does. */
#include "file_port.h"

#define FILE_BYTES CONFIG_CRUX_LOG_FILE_FILE_BYTES
#define FILES CONFIG_CRUX_LOG_FILE_FILES
#define SYNCS 8u
#define LINES_PER_SYNC 7u
#define LINES (SYNCS * LINES_PER_SYNC)
#define SYNC_MS 20000u
/* Fewer cuts than this would mean that the replay missed the change of files. */
#define CUTS_MIN 20u
#define CUTS_MAX 2000u

static char content[FILE_BYTES + 1];
static bool seen[LINES];

static void mount_again(void)
{
    zassert_ok(fs_mount(volume()));
    zassert_equal(crux_file_limit_root(LOGS_ROOT, (uint64_t)FILES * FILE_BYTES, FILE_BYTES),
                  CRUX_FILE_OK);
}

static void log_line(unsigned int pass, unsigned int line)
{
    char text[CRUX_LOG_TEXT_MAX];

    (void)snprintf(text, sizeof text, "pass %04u line %02u of a log that a power cut interrupts",
                   pass, line);
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "cut", text), CRUX_OK);
}

/* Log the lines of a pass and sync after each few. Returns how many lines are acknowledged. */
static unsigned int log_and_sync(unsigned int pass)
{
    for (unsigned int line = 0u; line < LINES; line++) {
        log_line(pass, line);
        if ((line + 1u) % LINES_PER_SYNC == 0u && crux_log_file_sync(SYNC_MS) != CRUX_OK) {
            return line + 1u - LINES_PER_SYNC;
        }
    }
    return LINES;
}

/* Note the complete lines of this pass in one file. */
static void look_for_lines(const char *name, uint64_t size, unsigned int pass)
{
    crux_file_t *file = NULL;
    size_t got = 0u;
    char wanted[16];

    zassert_true(size <= FILE_BYTES, "%s has %u bytes", name, (unsigned int)size);
    zassert_equal(crux_file_open_at(LOGS_ROOT, name, CRUX_FILE_READ, &file), CRUX_FILE_OK);

    const crux_file_result_t read = crux_file_read(file, content, FILE_BYTES, &got);

    zassert_true(read == CRUX_FILE_OK || read == CRUX_FILE_PARTIAL, "%s: %d", name, (int)read);
    zassert_equal(crux_file_close(&file), CRUX_FILE_OK);
    zassert_equal(got, size, "%s", name);
    content[got] = '\0';

    (void)snprintf(wanted, sizeof wanted, "pass %04u line ", pass);
    for (const char *at = strstr(content, wanted); at != NULL; at = strstr(at + 1, wanted)) {
        const char *const digits = at + strlen(wanted);
        const unsigned int line =
            (unsigned int)(digits[0] - '0') * 10u + (unsigned int)(digits[1] - '0');

        if (strstr(digits, " interrupts\n") != NULL && line < LINES) {
            seen[line] = true;
        }
    }
}

/* The files keep their number and size, and hold the first lines of the pass. */
static void check_files(unsigned int pass, unsigned int lines)
{
    crux_file_dir_t *dir = NULL;
    char names[FILES][64];
    uint64_t sizes[FILES];
    unsigned int count = 0u;
    bool end = false;

    memset(seen, 0, sizeof seen);
    zassert_equal(crux_file_dir_open(LOGS_ROOT, &dir), CRUX_FILE_OK);
    while (!end) {
        char name[64];
        crux_file_info_t info = {0};

        zassert_equal(crux_file_dir_read(dir, name, sizeof name, &info, &end), CRUX_FILE_OK);
        if (!end) {
            zassert_true(count < FILES, "more than %u files after cut %u", (unsigned int)FILES,
                         pass);
            memcpy(names[count], name, sizeof name);
            sizes[count] = info.size;
            count++;
        }
    }
    zassert_equal(crux_file_dir_close(&dir), CRUX_FILE_OK);
    for (unsigned int index = 0u; index < count; index++) {
        look_for_lines(names[index], sizes[index], pass);
    }
    for (unsigned int line = 0u; line < lines; line++) {
        zassert_true(seen[line], "cut %u lost line %u of %u that were acknowledged", pass, line,
                     lines);
    }
}

/* One pass on the saved volume, with the power cut at its nth write or flush command. Returns
 * whether the pass reached the cut. */
static bool cut_at(uint32_t nth, uint32_t outside)
{
    zassert_ok(fs_unmount(volume()));
    disk_restore_volume();
    mount_again();
    zassert_equal(crux_log_file_start(LOGS_ROOT, "replay"), CRUX_OK);
    emmc_sim_cut_power_at(nth);

    const unsigned int acknowledged = log_and_sync(nth);

    zassert_equal(crux_log_file_stop(), CRUX_OK);

    const bool reached = emmc_sim_power_is_off();

    zassert_true(reached || acknowledged == LINES, "a pass without a cut lost a line");
    zassert_ok(fs_unmount(volume()));
    emmc_sim_power_on();
    mount_again();
    check_files(nth, acknowledged);
    zassert_equal(disk_digest_outside_volume(), outside, "cut %u wrote outside the volume",
                  (unsigned int)nth);

    zassert_equal(crux_log_file_start(LOGS_ROOT, "after the cut"), CRUX_OK);
    log_line(0u, 0u);
    zassert_equal(crux_log_file_sync(SYNC_MS), CRUX_OK, "no line is written after cut %u",
                  (unsigned int)nth);
    zassert_equal(crux_log_file_stop(), CRUX_OK);
    check_files(nth, 0u);
    return reached;
}

ZTEST(persistent_volume, test_a_cut_loses_no_line_that_a_sync_acknowledged)
{
    uint32_t nth = 1u;

    disk_fill_outside_volume();
    volume_format();

    const uint32_t outside = disk_digest_outside_volume();

    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    zassert_not_null(strstr(volume_log(), "file log on level=info"), "%s", volume_log());

    /* Fill the files, so that every pass removes the oldest one. */
    for (unsigned int pass = 9000u; pass < 9000u + FILES; pass++) {
        zassert_equal(log_and_sync(pass), LINES);
    }
    zassert_equal(crux_log_file_stop(), CRUX_OK);
    zassert_ok(fs_unmount(volume()));
    disk_save_volume();
    zassert_ok(fs_mount(volume()));

    while (cut_at(nth, outside)) {
        nth++;
        zassert_true(nth < CUTS_MAX, "the replay does not end");
    }
    TC_PRINT("%u cuts\n", (unsigned int)(nth - 1u));
    zassert_true(nth > CUTS_MIN, "only %u cuts", (unsigned int)(nth - 1u));
}

#else

/* The file log does not run, and the console output does. */
static void check_off(const char *reason)
{
    crux_log_file_status_t status;

    zassert_not_null(strstr(volume_log(), reason), "%s", volume_log());
    zassert_equal(crux_log_file_get_status(&status), CRUX_OK);
    zassert_equal(status.state, CRUX_LOG_FILE_OFF);
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "after", "still on the console"), CRUX_OK);
    zassert_not_null(strstr(volume_log(), "still on the console"), "%s", volume_log());
}

#ifdef VOLUME_LOG_SMALL
ZTEST(persistent_volume, test_a_volume_that_is_too_small_gets_no_log_file)
{
    crux_file_dir_t *dir = NULL;
    crux_file_info_t info;
    char name[64];
    bool end = false;

    volume_format();
    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    zassert_not_null(strstr(volume_log(), "phase storage access ok"), "%s", volume_log());
    check_off("file log off: volume too small");
    zassert_equal(crux_file_dir_open(LOGS_ROOT, &dir), CRUX_FILE_OK);
    zassert_equal(crux_file_dir_read(dir, name, sizeof name, &info, &end), CRUX_FILE_OK);
    zassert_true(end, "%s", name);
    zassert_equal(crux_file_dir_close(&dir), CRUX_FILE_OK);
}
#else
ZTEST(persistent_volume, test_a_volume_that_does_not_mount_stays_as_it_is)
{
    const uint32_t inside = disk_digest_volume();

    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    zassert_not_null(strstr(volume_log(), "not formatted: restart first"), "%s", volume_log());
    check_off("file log off: storage not available");
    zassert_equal(disk_digest_volume(), inside);
}
#endif

#endif
