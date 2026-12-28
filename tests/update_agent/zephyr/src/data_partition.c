/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The product's data partition (data_partition in emmc_counter_store.overlay) on the eMMC model,
 * beside the counter store: LittleFS through its flash area, and the Settings File backend on it.
 * The settings erase is the one of a product's factory reset (docs/management-in-a-product.md):
 * the temporary file first, then the settings file.
 */
#include "suite.h"

#include <errno.h>
#include <string.h>
#include <zephyr/fs/fs.h>
#include <zephyr/fs/littlefs.h>
#include <zephyr/settings/settings.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>

#define DATA_ID PARTITION_ID(data_partition)
#define DATA_MOUNT_POINT "/data"
#define DATA_CHUNK 4096u

FS_LITTLEFS_DECLARE_DEFAULT_CONFIG(data_littlefs);

static struct fs_mount_t data_mount = {
    .type = FS_LITTLEFS,
    .mnt_point = DATA_MOUNT_POINT,
    .fs_data = &data_littlefs,
    .storage_dev = (void *)(uintptr_t)DATA_ID,
    .flags = FS_MOUNT_FLAG_NO_FORMAT,
};

static bool mounted;

int data_partition_format(void)
{
    zassert_false(mounted, "format of a mounted file system");
    return fs_mkfs(FS_LITTLEFS, (uintptr_t)DATA_ID, &data_littlefs, 0);
}

void data_partition_prepare(void)
{
    if (mounted) {
        return;
    }
    if (fs_mount(&data_mount) != 0) {
        zassert_ok(data_partition_format(), "format failed");
        zassert_ok(fs_mount(&data_mount), "mount after format failed");
    }
    mounted = true;
    /* Once per process; it creates the settings directory when it is missing. */
    zassert_ok(settings_subsys_init(), "settings init failed");
}

void data_partition_unmount(void)
{
    if (mounted) {
        zassert_ok(fs_unmount(&data_mount), "unmount failed");
        mounted = false;
    }
}

void data_partition_erase(void)
{
    zassert_false(mounted, "erase under a mounted file system");
    const struct flash_area *fa = NULL;
    zassert_ok(flash_area_open(DATA_ID, &fa), "no data partition");
    zassert_ok(flash_area_flatten(fa, 0, fa->fa_size), "data partition erase failed");
    flash_area_close(fa);
}

uint32_t data_partition_digest(void)
{
    static uint8_t chunk[DATA_CHUNK];
    const struct flash_area *fa = NULL;
    zassert_ok(flash_area_open(DATA_ID, &fa), "no data partition");
    zassert_equal(fa->fa_size % DATA_CHUNK, 0u, "partition size %zu", (size_t)fa->fa_size);
    uint32_t hash = 2166136261u;
    for (size_t offset = 0; offset < fa->fa_size; offset += DATA_CHUNK) {
        zassert_ok(flash_area_read(fa, (off_t)offset, chunk, DATA_CHUNK), "read failed");
        for (size_t i = 0; i < DATA_CHUNK; i++) {
            hash = (hash ^ chunk[i]) * 16777619u;
        }
    }
    flash_area_close(fa);
    return hash;
}

/* The directory of the settings file, which a format removes. */
static void settings_directory(void)
{
    static const char path[] = CONFIG_SETTINGS_FILE_PATH;
    char directory[sizeof(path)];
    size_t end = sizeof(path) - 1u;
    while (end > 0 && path[end] != '/') {
        end--;
    }
    memcpy(directory, path, end);
    directory[end] = '\0';
    int rc = fs_mkdir(directory);
    zassert_true(rc == 0 || rc == -EEXIST, "mkdir %s: %d", directory, rc);
}

void data_settings_save(void)
{
    zassert_true(mounted, "settings save without a file system");
    settings_directory();
    const uint32_t mode = 3u;
    zassert_ok(settings_save_one("app/mode", &mode, sizeof(mode)), "settings save failed");
    zassert_ok(settings_save_one("app/name", "unit", 4u), "settings save failed");
}

bool data_settings_present(void)
{
    struct fs_dirent entry;
    return fs_stat(CONFIG_SETTINGS_FILE_PATH, &entry) == 0;
}

static void remove_file(const char *path)
{
    int rc = fs_unlink(path);
    zassert_true(rc == 0 || rc == -ENOENT, "unlink %s: %d", path, rc);
}

void data_settings_erase(void)
{
    zassert_true(mounted, "settings erase without a file system");
    remove_file(CONFIG_SETTINGS_FILE_PATH ".cmp");
    remove_file(CONFIG_SETTINGS_FILE_PATH);
}
