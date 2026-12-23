/* SPDX-License-Identifier: Apache-2.0 */

/* A power cut at each write and flush command of one upload and of one removal, and right after
 * each, on the volume that the framework mounted and through Crux File, as the file area uses it.
 * After each cut the volume mounts again without a format (the devicetree entry has no-format), a
 * file from before is intact, an acknowledged call took effect, an interrupted upload is absent,
 * empty or complete, an interrupted removal leaves the whole file or none, a new upload works, and
 * no byte outside the volume's partition has changed. tests/native/framework_reliance_volume runs
 * the same cases on Reliance Edge, whose mount never formats.
 *
 * Every pass starts from the same bytes on the medium, so it issues the same commands. A pass
 * without a cut counts them, and then each one is cut in a pass of its own, which checks that its
 * cut was reached. From the cut on no command of any kind runs, so what the code still does cannot
 * change the medium. Then the volume is unmounted, the power comes back without what the cache
 * held, and the volume is mounted again, all in one process.
 *
 * What this scenario cannot show: a cut inside a command, which could leave a damaged page; cached
 * data that a device wrote on its own before the cut; other start states of the volume, such as a
 * full one or one whose metadata the file system moves; what a real eMMC does, anything on a board,
 * or timing. */

#include "volume_disk.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <crux/app.h>
#include <crux/file.h>
#include <emmc_sim.h>
#include <zephyr/ztest.h>

#define BEFORE "before.bin"
#define UPLOAD "update.bin"
#define UPLOAD_SIZE (3u * 4096u + 100u)

static uint8_t image[UPLOAD_SIZE];
static uint8_t found[UPLOAD_SIZE + 1u];
static uint32_t outside;

ZTEST_SUITE(persistent_volume, NULL, NULL, NULL, NULL, NULL);

/* Write a whole file. True when every call answered success, so that the data must be there. */
static bool put(const char *name)
{
    crux_file_t *file = NULL;
    size_t written = 0u;

    if (crux_file_open_at(AREA_ROOT, name, CRUX_FILE_CREATE_REPLACE, &file) != CRUX_FILE_OK) {
        return false;
    }
    bool ok = crux_file_write(file, image, sizeof image, &written) == CRUX_FILE_OK &&
              written == sizeof image;

    ok = crux_file_sync(file) == CRUX_FILE_OK && ok;
    return crux_file_close(&file) == CRUX_FILE_OK && ok;
}

/* The size of a file whose bytes are those of the image so far, or -1 when it is absent. */
static int size_of(const char *name)
{
    crux_file_t *file = NULL;
    size_t got = 0u;
    const crux_file_result_t opened = crux_file_open_at(AREA_ROOT, name, CRUX_FILE_READ, &file);

    if (opened == CRUX_FILE_ERR_NOT_FOUND) {
        return -1;
    }
    zassert_equal(opened, CRUX_FILE_OK, "%s: %d", name, (int)opened);

    const crux_file_result_t read = crux_file_read(file, found, sizeof found, &got);

    zassert_true(read == CRUX_FILE_OK || read == CRUX_FILE_PARTIAL, "%s: %d", name, (int)read);
    zassert_equal(crux_file_close(&file), CRUX_FILE_OK);
    zassert_true(got <= sizeof image, "%s is longer than what was written", name);
    zassert_mem_equal(found, image, got, "%s has other content", name);
    return (int)got;
}

static bool upload(void)
{
    return put(UPLOAD);
}

static bool removal(void)
{
    return crux_file_remove_at(AREA_ROOT, UPLOAD) == CRUX_FILE_OK;
}

/* Make the call on the saved volume, with the power cut at its nth write or flush command, or never
 * for 0. Returns the number of these commands that the call issued. */
static uint32_t call_from_the_start(bool (*call)(void), uint32_t nth, bool *acknowledged)
{
    struct emmc_sim_stats stats;

    zassert_ok(fs_unmount(volume()));
    disk_restore_volume();
    zassert_ok(fs_mount(volume()));
    emmc_sim_reset_stats();
    if (nth != 0u) {
        emmc_sim_cut_power_at(nth);
    }
    *acknowledged = call();
    emmc_sim_get_stats(&stats);
    return stats.writes + stats.flush_commands;
}

/* The power goes off: the volume is unmounted, what the cache held is lost, and it mounts again.
 * Returns the size of the upload, or -1 when it is absent. */
static int size_after_power_on(uint32_t nth)
{
    zassert_ok(fs_unmount(volume()));
    emmc_sim_power_on();
    zassert_ok(fs_mount(volume()), "the volume does not mount after cut %u", (unsigned int)nth);
    zassert_equal(size_of(BEFORE), (int)sizeof image, "cut %u damaged the file from before",
                  (unsigned int)nth);
    zassert_equal(disk_digest_outside_volume(), outside, "cut %u wrote outside the volume",
                  (unsigned int)nth);
    return size_of(UPLOAD);
}

/* Cut the power right after the call (cut 0), then at each of its write and flush commands. The
 * call leaves the upload with the size done; a cut call leaves it with one of the sizes in left. */
static void cut_everywhere(bool (*call)(void), int done, const int left[3])
{
    bool acknowledged = false;

    zassert_ok(fs_unmount(volume()));
    disk_save_volume();
    zassert_ok(fs_mount(volume()));

    const uint32_t commands = call_from_the_start(call, 0u, &acknowledged);

    zassert_true(acknowledged, "the call fails without a cut");
    zassert_true(commands > 1u, "the call wrote nothing");
    zassert_equal(size_after_power_on(0u), done, "an acknowledged call was lost");
    for (uint32_t nth = 1u; nth <= commands; nth++) {
        (void)call_from_the_start(call, nth, &acknowledged);
        zassert_true(emmc_sim_power_is_off(), "command %u of %u was not reached", (unsigned int)nth,
                     (unsigned int)commands);
        zassert_false(acknowledged, "a call was acknowledged after cut %u", (unsigned int)nth);

        const int size = size_after_power_on(nth);

        zassert_true(size == left[0] || size == left[1] || size == left[2], "cut %u left %d bytes",
                     (unsigned int)nth, size);
        zassert_true(upload(), "the upload after cut %u failed", (unsigned int)nth);
    }
}

ZTEST(persistent_volume, test_01_the_framework_mounts_a_prepared_volume)
{
    for (size_t i = 0; i < sizeof image; i++) {
        image[i] = (uint8_t)(i * 31u + i / 251u + 1u);
    }
    disk_fill_outside_volume();
    volume_format();
    outside = disk_digest_outside_volume();

    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    zassert_not_null(strstr(volume_log(), "phase storage access ok"), "%s", volume_log());
    zassert_true(put(BEFORE));
}

ZTEST(persistent_volume, test_02_a_cut_upload_is_absent_empty_or_complete)
{
    static const int left[] = {-1, 0, (int)sizeof image};

    zassert_equal(size_of(UPLOAD), -1);
    cut_everywhere(upload, (int)sizeof image, left);
}

ZTEST(persistent_volume, test_03_a_cut_removal_leaves_the_whole_file_or_none)
{
    static const int left[] = {-1, -1, (int)sizeof image};

    zassert_true(upload());
    cut_everywhere(removal, -1, left);
}
