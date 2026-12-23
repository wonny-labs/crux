/* SPDX-License-Identifier: Apache-2.0 */

/* The start of the framework on a volume that does not mount. CMakeLists.txt builds one image per
 * case, because the start runs once per program. tests/native/framework_reliance_volume builds the
 * same cases on Reliance Edge.
 *
 *   VOLUME_BLANK       the partition was never prepared
 *   VOLUME_DAMAGED     the first two blocks of a file system with a file are damaged, and with them
 *                      what a mount needs first
 *   VOLUME_UNREADABLE  a good file system with a file, while every read of the eMMC fails
 *   VOLUME_PREPARE     a blank partition, in an image without CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP
 *
 * An image that keeps the volume writes nothing to the eMMC in the first three cases, and goes on
 * without Access. The image of the last case makes the file system, inside the partition only.
 *
 * What this scenario cannot show: how a real eMMC fails, anything on a board, or timing. */

#include "volume_disk.h"

#include <stdint.h>
#include <string.h>

#include <crux/app.h>
#include <crux/file.h>
#include <emmc_sim.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/ztest.h>

ZTEST_SUITE(persistent_volume, NULL, NULL, NULL, NULL, NULL);

#ifdef VOLUME_PREPARE

ZTEST(persistent_volume, test_an_image_that_may_format_prepares_the_volume_only)
{
    crux_file_t *file = NULL;

    disk_fill_outside_volume();

    const uint32_t outside = disk_digest_outside_volume();

    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    zassert_not_null(strstr(volume_log(), "phase storage access ok"), "%s", volume_log());
    zassert_equal(crux_file_open_at(AREA_ROOT, "probe", CRUX_FILE_CREATE_REPLACE, &file),
                  CRUX_FILE_OK);
    zassert_equal(crux_file_close(&file), CRUX_FILE_OK);
    zassert_equal(disk_digest_outside_volume(), outside, "the format left the partition");

    /* This mount never formats (no-format in the LittleFS entry; Reliance Edge has no such mount),
     * so it succeeds only on a file system that is there. */
    zassert_ok(fs_unmount(volume()));
    zassert_ok(fs_mount(volume()));
}

#else

#ifndef VOLUME_UNREADABLE
#if DT_NODE_HAS_COMPAT(DT_NODELABEL(crux_framework_storage), crux_fstab_reliance_edge)
/* Reliance Edge has one error for a medium that it cannot read and for one that holds no volume. */
#define NOT_A_FILE_SYSTEM "not mounted (error -5)"
#else
/* Zephyr returns -EFAULT for LFS_ERR_CORRUPT. */
#define NOT_A_FILE_SYSTEM "not mounted (error -14)"
#endif
#endif

#ifndef VOLUME_BLANK
#define DATA_FILE DT_PROP(DT_NODELABEL(crux_framework_storage), mount_point) "/data"

/* A file system with one file. */
static void make_volume_with_a_file(void)
{
    struct fs_file_t file;

    volume_format();
    zassert_ok(fs_mount(volume()));
    fs_file_t_init(&file);
    zassert_ok(fs_open(&file, DATA_FILE, FS_O_CREATE | FS_O_WRITE));
    zassert_equal(fs_write(&file, "worth keeping", 13), 13);
    zassert_ok(fs_close(&file));
    zassert_ok(fs_unmount(volume()));
}
#endif

#ifdef VOLUME_DAMAGED
#define PAGE DT_PROP(DT_NODELABEL(mmcflash), erase_block_size)

/* Overwrite the first two blocks. With LittleFS they hold both copies of the superblock, and with
 * Reliance Edge the block that identifies the volume. A block of either is one page. */
static void damage_the_volume(void)
{
    static uint8_t page[PAGE];

    memset(page, 0xa5, sizeof page);
    for (off_t block = 0; block < 2; block++) {
        zassert_ok(flash_write(DEVICE_DT_GET(DT_NODELABEL(mmcflash)),
                               DT_REG_ADDR(DT_NODELABEL(volume_partition)) + block * PAGE, page,
                               sizeof page));
    }
}
#endif

/* The volume that is there does not mount: the framework starts, writes nothing to the eMMC, says
 * what to do, and goes on without Access. */
static void start_without_the_volume(const char *error)
{
    struct emmc_sim_stats stats;
    crux_file_t *file = NULL;
    const uint32_t outside = disk_digest_outside_volume();
    const uint32_t inside = disk_digest_volume();

    emmc_sim_reset_stats();
    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);

    const char *log = volume_log();

    zassert_not_null(strstr(log, error), "%s", log);
    zassert_not_null(strstr(log, "not formatted: restart first"), "%s", log);
    zassert_not_null(strstr(log, "management start refused at medium"), "%s", log);
    zassert_not_null(strstr(log, "phase storage access failed"), "%s", log);
    zassert_not_null(strstr(log, "startup done"), "%s", log);
    zassert_equal(crux_file_open_at(AREA_ROOT, "probe", CRUX_FILE_CREATE_REPLACE, &file),
                  CRUX_FILE_ERR_NOT_READY);

    emmc_sim_get_stats(&stats);
    zassert_true(stats.reads > 0u, "nothing read the volume");
    zassert_equal(stats.writes, 0u, "%u writes", (unsigned int)stats.writes);
    zassert_equal(disk_digest_volume(), inside);
    zassert_equal(disk_digest_outside_volume(), outside);
}

#ifdef VOLUME_DAMAGED
ZTEST(persistent_volume, test_a_damaged_volume_is_not_written)
{
    disk_fill_outside_volume();
    make_volume_with_a_file();
    damage_the_volume();
    start_without_the_volume(NOT_A_FILE_SYSTEM);
}
#elif defined(VOLUME_UNREADABLE)
/* Preparing the device here would delete a good file, so the log puts the restart first. */
ZTEST(persistent_volume, test_a_volume_that_cannot_be_read_is_not_written_and_mounts_later)
{
    struct fs_dirent entry;

    disk_fill_outside_volume();
    make_volume_with_a_file();
    emmc_sim_fail(EMMC_SIM_OP_READ, 1u, UINT32_MAX);
    start_without_the_volume("not mounted (error -5)");

    emmc_sim_clear_faults();
    zassert_ok(fs_mount(volume()));
    zassert_ok(fs_stat(DATA_FILE, &entry));
    zassert_equal(entry.size, 13u);
}
#else
ZTEST(persistent_volume, test_a_blank_volume_is_not_written)
{
    disk_fill_outside_volume();
    start_without_the_volume(NOT_A_FILE_SYSTEM);
}
#endif

#endif
