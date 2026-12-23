/* SPDX-License-Identifier: Apache-2.0 */
/* Where the blocks of a volume lie on the disk. The first sector of a volume was once part of the
 * file system's own volume table, and the adapter adds it now (zephyr/fs/reliance_edge/os_bdev.c).
 * A volume made before that change has to mount after it.
 *
 * This program makes a volume with files on a disk of a known pattern, and prints a digest of the
 * whole disk. testcase.yaml builds it twice: with the adapter as it is, and with the first sector
 * in the volume table, as before. scripts/test-storage-emmc.sh requires the same digest from both,
 * so the two media are the same byte for byte. The profile stores no time, so nothing else differs.
 */
#include "fs_reliance_edge.h"

#include <crux/file.h>
#include <crux/file_zephyr.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/fs/fs.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/ztest.h>

#define DISK "MMC"
#define DISK_SECTORS 8192U
#define SECTOR_BYTES 512U
/* The volume of both images: testcase.yaml and CMakeLists.txt. */
#define VOLUME_FIRST 128U
#define VOLUME_SECTORS 4096U

static uint8_t sector[SECTOR_BYTES];
static uint8_t content[3U * 4096U + 100U];

static struct fs_mount_t mnt = {
    .type = CRUX_FS_RELIANCE_EDGE,
    .mnt_point = "/MMC:",
    .storage_dev = (void *)DISK,
};

static void put(const char *name, size_t length)
{
    crux_file_t *file = NULL;
    size_t written = 0;

    zassert_equal(crux_file_open(name, CRUX_FILE_CREATE_REPLACE, &file), CRUX_FILE_OK);
    zassert_equal(crux_file_write(file, content, length, &written), CRUX_FILE_OK);
    zassert_equal(written, length);
    zassert_equal(crux_file_close(&file), CRUX_FILE_OK);
}

ZTEST(volume_layout, test_the_bytes_of_a_volume)
{
    uint64_t digest = 14695981039346656037ULL;
    uint32_t changed_first = UINT32_MAX;
    uint32_t changed_last = 0;

    memset(sector, 0xc3, sizeof(sector));
    for (uint32_t i = 0; i < DISK_SECTORS; ++i) {
        zassert_ok(disk_access_write(DISK, sector, i, 1));
    }
    for (size_t i = 0; i < sizeof(content); ++i) {
        content[i] = (uint8_t)(i * 31U + i / 251U + 1U);
    }

    zassert_ok(fs_mkfs(CRUX_FS_RELIANCE_EDGE, (uintptr_t)DISK, NULL, 0));
    zassert_ok(fs_mount(&mnt));
    zassert_ok(fs_mkdir("/MMC:/files"));
    zassert_equal(crux_file_zephyr_bind("/MMC:/files"), CRUX_FILE_OK);
    put("one", sizeof(content));
    put("two", 5);
    zassert_equal(crux_file_remove("two"), CRUX_FILE_OK);
    zassert_equal(crux_file_rename(0, "one", "three"), CRUX_FILE_OK);
    zassert_ok(fs_unmount(&mnt));

    for (uint32_t i = 0; i < DISK_SECTORS; ++i) {
        zassert_ok(disk_access_read(DISK, sector, i, 1));
        for (size_t byte = 0; byte < sizeof(sector); ++byte) {
            if (sector[byte] != 0xc3) {
                changed_first = MIN(changed_first, i);
                changed_last = i;
            }
            digest = (digest ^ sector[byte]) * 1099511628211ULL;
        }
    }
    zassert_equal(changed_first, VOLUME_FIRST, "the volume starts at %u", changed_first);
    zassert_true(changed_last < VOLUME_FIRST + VOLUME_SECTORS, "sector %u changed", changed_last);
    TC_PRINT("volume layout digest %08x%08x\n", (uint32_t)(digest >> 32), (uint32_t)digest);
}

ZTEST_SUITE(volume_layout, NULL, NULL, NULL, NULL, NULL);
