/* SPDX-License-Identifier: Apache-2.0 */

/* A power cut at every write and at every cache flush of an upload and of a removal, on the volume
 * that the framework mounted and through Crux File, as the file area uses it. After each cut the
 * volume mounts again without a format (the devicetree entry has no-format), a file from before is
 * intact, an acknowledged call took effect, an interrupted upload is absent, empty or complete, and
 * no byte outside the volume's partition has changed.
 *
 * A cut is modelled in one process: from the chosen command on every command of its kind fails,
 * then the model drops what its cache holds, and the volume is mounted again.
 *
 * What this scenario cannot show: a page that a cut leaves damaged (the model writes a command
 * whole or not at all), what a real eMMC does, anything on a board, or timing. */

#include "volume_disk.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <crux/app.h>
#include <crux/file.h>
#include <emmc_sim.h>
#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>

#define BEFORE "before.bin"
#define UPLOAD "update.bin"
#define UPLOAD_SIZE (3u * 4096u + 100u)
/* More commands than the longer of the two calls needs. */
#define CUTS_MAX 400u

static uint8_t image[UPLOAD_SIZE];
static uint8_t found[UPLOAD_SIZE + 1u];
static uint32_t outside;

static const enum emmc_sim_op cut_ops[] = {EMMC_SIM_OP_WRITE, EMMC_SIM_OP_FLUSH};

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

/* Cut the power at the nth command of a kind during a call, and mount again. True when the call was
 * acknowledged. */
static bool cut(bool (*call)(void), enum emmc_sim_op op, uint32_t nth)
{
    emmc_sim_fail(op, nth, UINT32_MAX);

    const bool acknowledged = call();

    emmc_sim_power_cut();
    zassert_ok(fs_unmount(volume()));
    zassert_ok(fs_mount(volume()), "the volume does not mount after cut %u", (unsigned int)nth);
    zassert_equal(size_of(BEFORE), (int)sizeof image, "the file from before the cut is damaged");
    zassert_equal(disk_digest_outside_volume(), outside, "cut %u wrote outside the volume",
                  (unsigned int)nth);
    return acknowledged;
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
    for (size_t i = 0; i < ARRAY_SIZE(cut_ops); i++) {
        uint32_t cuts = 0u;
        bool acknowledged = false;

        while (!acknowledged) {
            zassert_true(cuts < CUTS_MAX, "the upload never succeeded");
            cuts++;
            acknowledged = cut(upload, cut_ops[i], cuts);

            const int size = size_of(UPLOAD);

            zassert_true(size == (int)sizeof image || (!acknowledged && size <= 0),
                         "cut %u left %d bytes, acknowledged %d", (unsigned int)cuts, size,
                         (int)acknowledged);
            if (size >= 0) {
                zassert_true(removal());
            }
        }
        /* The last pass had no fault; the others were cut. */
        zassert_true(cuts > 4u, "only %u passes: the fault did not reach the upload",
                     (unsigned int)cuts);
    }
}

ZTEST(persistent_volume, test_03_a_cut_removal_leaves_the_whole_file_or_none)
{
    for (size_t i = 0; i < ARRAY_SIZE(cut_ops); i++) {
        uint32_t cuts = 0u;
        bool acknowledged = false;

        while (!acknowledged) {
            zassert_true(cuts < CUTS_MAX, "the removal never succeeded");
            zassert_true(put(UPLOAD));
            cuts++;
            acknowledged = cut(removal, cut_ops[i], cuts);

            const int size = size_of(UPLOAD);

            zassert_true(size == -1 || (!acknowledged && size == (int)sizeof image),
                         "cut %u left %d bytes, acknowledged %d", (unsigned int)cuts, size,
                         (int)acknowledged);
        }
        zassert_true(cuts > 1u, "the fault did not reach the removal");
    }
}
