/* SPDX-License-Identifier: Apache-2.0 */
/* The largest file that an update needs, 16 MiB, on the smallest volume meant for it, 64 MiB,
 * through Crux File. The old and the new file are on the volume together, as in a replacement: the
 * new one is written under a temporary name, the old one is removed, and the new one is renamed. */
#include "fs_reliance_edge.h"

#include <crux/file.h>
#include <crux/file_zephyr.h>
#include <stdint.h>
#include <zephyr/fs/fs.h>
#include <zephyr/ztest.h>

#define FILE_SIZE (16U * 1024U * 1024U)
#define CHUNK 4096U

static uint32_t chunk[CHUNK / sizeof(uint32_t)];

static struct fs_mount_t mnt = {
    .type = CRUX_FS_RELIANCE_EDGE,
    .mnt_point = "/MMC:",
    .storage_dev = (void *)"MMC",
};

/* Every word of a file differs from the others of the file and from the same word of another. */
static uint32_t word(uint32_t seed, uint32_t index)
{
    return (index * 2654435761U) ^ (seed * 0x9e3779b9U);
}

static void write_large(const char *name, uint32_t seed)
{
    crux_file_t *file = NULL;
    size_t count = 0;

    zassert_equal(crux_file_open(name, CRUX_FILE_CREATE_REPLACE, &file), CRUX_FILE_OK);
    for (uint32_t offset = 0; offset < FILE_SIZE; offset += CHUNK) {
        for (uint32_t i = 0; i < ARRAY_SIZE(chunk); ++i) {
            chunk[i] = word(seed, offset / (uint32_t)sizeof(uint32_t) + i);
        }
        zassert_equal(crux_file_write(file, chunk, sizeof(chunk), &count), CRUX_FILE_OK, "%s at %u",
                      name, offset);
        zassert_equal(count, sizeof(chunk));
    }
    zassert_equal(crux_file_sync(file), CRUX_FILE_OK);
    zassert_equal(crux_file_close(&file), CRUX_FILE_OK);
}

static void expect_large(const char *name, uint32_t seed)
{
    crux_file_t *file = NULL;
    uint64_t size = 0;
    size_t count = 0;

    zassert_equal(crux_file_open(name, CRUX_FILE_READ, &file), CRUX_FILE_OK);
    zassert_equal(crux_file_size(file, &size), CRUX_FILE_OK);
    zassert_equal(size, FILE_SIZE);
    for (uint32_t offset = 0; offset < FILE_SIZE; offset += CHUNK) {
        zassert_equal(crux_file_read(file, chunk, sizeof(chunk), &count), CRUX_FILE_OK, "%s at %u",
                      name, offset);
        for (uint32_t i = 0; i < ARRAY_SIZE(chunk); ++i) {
            zassert_equal(chunk[i], word(seed, offset / (uint32_t)sizeof(uint32_t) + i),
                          "%s differs in the block at %u", name, offset);
        }
    }
    zassert_equal(crux_file_close(&file), CRUX_FILE_OK);
}

static void remount(void)
{
    zassert_ok(fs_unmount(&mnt));
    zassert_ok(fs_mount(&mnt));
}

ZTEST(large_file, test_a_16_mib_file_is_replaced)
{
    struct fs_statvfs before;
    struct fs_statvfs after;

    zassert_ok(fs_mkfs(CRUX_FS_RELIANCE_EDGE, (uintptr_t) "MMC", NULL, 0));
    zassert_ok(fs_mount(&mnt));
    zassert_ok(fs_mkdir("/MMC:/files"));
    zassert_equal(crux_file_zephyr_bind("/MMC:/files"), CRUX_FILE_OK);

    write_large("image.bin", 1);
    zassert_ok(fs_statvfs("/MMC:", &before));
    write_large("image.part", 2);
    remount();
    expect_large("image.bin", 1);
    expect_large("image.part", 2);

    zassert_equal(crux_file_remove("image.bin"), CRUX_FILE_OK);
    zassert_equal(crux_file_rename(0, "image.part", "image.bin"), CRUX_FILE_OK);
    remount();
    expect_large("image.bin", 2);
    /* The removed file gave its blocks back. */
    zassert_ok(fs_statvfs("/MMC:", &after));
    zassert_equal(after.f_bfree, before.f_bfree);
    zassert_ok(fs_unmount(&mnt));
}

ZTEST_SUITE(large_file, NULL, NULL, NULL, NULL, NULL);
