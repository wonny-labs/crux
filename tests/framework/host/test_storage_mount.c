/* SPDX-License-Identifier: Apache-2.0 */

/* The mount of the framework's volume (framework/compose/storage_mount.c) against a fake file
 * system. CMakeLists.txt builds one program per image: "keep" has
 * CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP, "format" is an image without it, and "format_fatfs" the same
 * with a FAT volume, and "format_reliance_edge" with a Reliance Edge volume, whose device is the
 * name of a disk and which takes no configuration. "keep_littlefs_disk" and "format_littlefs_disk"
 * have LittleFS on a whole disk, which the format has to name as a disk. The question of every case
 * is whether a volume that does not mount is formatted. What a real file system does with the calls
 * is for the native_sim scenario tests/framework/persistent_volume. */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "storage_port.h"

#include <crux/file_zephyr.h>
#include <zephyr/fs/fs.h>

static int failures;
static int checks;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

static int file_system_data;
static int device;
struct fs_mount_t stand_in_entry_crux_framework_storage = {
    .type = 7,
    .mnt_point = "/VOL:",
    .fs_data = &file_system_data,
    .storage_dev = &device,
#ifdef STAND_IN_LITTLEFS_DISK
    .flags = FS_MOUNT_FLAG_USE_DISK_ACCESS | 1,
#endif
};

/* What the volume answers to a mount until it is formatted, and what was called. */
static int mount_result;
static int mkfs_result;
static int mounts;
static int formats;
static uintptr_t formatted_device;
static char made[64];

int fs_mount(struct fs_mount_t *mount)
{
    CHECK(mount == &stand_in_entry_crux_framework_storage);
    mounts++;
    return mount_result;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): Zephyr fixes this signature.
int fs_mkfs(int type, uintptr_t device, void *config, int flags)
{
    CHECK(type == 7);
#ifdef STAND_IN_LITTLEFS_DISK
    /* Without the flag Zephyr takes the name of the disk for the number of a flash area. */
    CHECK(flags == FS_MOUNT_FLAG_USE_DISK_ACCESS);
#else
    CHECK(flags == 0);
#endif
#if defined(STAND_IN_FATFS) || defined(STAND_IN_RELIANCE_EDGE)
    CHECK(config == NULL);
#else
    CHECK(config == &file_system_data);
#endif
    formats++;
    formatted_device = device;
    if (mkfs_result == 0) {
        mount_result = 0;
    }
    return mkfs_result;
}

int fs_mkdir(const char *path)
{
    (void)snprintf(made, sizeof made, "%s", path);
    return 0;
}

crux_file_result_t crux_file_zephyr_bind(const char *root)
{
    (void)root;
    return CRUX_FILE_OK;
}

/* A new run in which the first mount answers with this result. */
static void first_mount_answers(int result)
{
    mount_result = result;
    mkfs_result = 0;
    mounts = 0;
    formats = 0;
    made[0] = '\0';
}

static storage_port_status_t keep_with(int result)
{
    first_mount_answers(result);
    return crux_framework_storage_port_mount(STORAGE_PORT_KEEP_VOLUME);
}

static storage_port_status_t format_with(int result)
{
    first_mount_answers(result);
    return crux_framework_storage_port_mount(STORAGE_PORT_FORMAT_ON_FAILED_MOUNT);
}

static void a_volume_that_mounts_is_left_as_it_is(void)
{
    CHECK(keep_with(0) == STORAGE_PORT_OK);
    CHECK(format_with(0) == STORAGE_PORT_OK);
    CHECK(mounts == 1 && formats == 0 && made[0] == '\0');
}

static void a_mounted_volume_is_never_formatted(void)
{
    CHECK(format_with(-EBUSY) == STORAGE_PORT_ERR_ALREADY_MOUNTED);
    CHECK(formats == 0);
}

static void the_keep_policy_formats_nothing(void)
{
    static const int errors[] = {-EIO, -EINVAL, -ENODEV, -ENOTSUP, -EROFS};

    for (size_t i = 0; i < sizeof errors / sizeof errors[0]; i++) {
        CHECK(keep_with(errors[i]) == STORAGE_PORT_ERR_MOUNT);
        CHECK(mounts == 1 && formats == 0 && made[0] == '\0');
    }
}

/* The error tells a volume that could not be read from one that is not there. */
static void a_failed_mount_keeps_its_error(void)
{
    CHECK(keep_with(-EIO) == STORAGE_PORT_ERR_MOUNT);
    CHECK(crux_framework_storage_port_last_error() == -EIO);
    CHECK(keep_with(-EFAULT) == STORAGE_PORT_ERR_MOUNT);
    CHECK(crux_framework_storage_port_last_error() == -EFAULT);
    CHECK(keep_with(0) == STORAGE_PORT_OK);
    CHECK(crux_framework_storage_port_last_error() == 0);
}

#ifdef CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP
/* Also when a caller asks for the format: the image has no call that could do it. */
static void an_image_that_keeps_the_volume_refuses_the_format_policy(void)
{
    CHECK(format_with(-EIO) == STORAGE_PORT_ERR_FORMAT);
    CHECK(mounts == 1 && formats == 0 && made[0] == '\0');
}
#else
/* A format leaves an empty volume: each directory comes with its own binding, and none of them is
 * "files". */
static void the_format_policy_formats_a_volume_that_does_not_mount(void)
{
    CHECK(format_with(-EIO) == STORAGE_PORT_OK);
    CHECK(mounts == 2 && formats == 1);
    CHECK(made[0] == '\0');
#ifdef STAND_IN_FATFS
    CHECK(formatted_device == (uintptr_t)(stand_in_entry_crux_framework_storage.mnt_point + 1));
#else
    CHECK(formatted_device == (uintptr_t)&device);
#endif
}
#endif

/* What the Access start does with a volume that does not mount. */
static void the_policy_of_the_image_follows_its_option(void)
{
    first_mount_answers(-EIO);
    const storage_port_status_t mounted =
        crux_framework_storage_port_mount(STORAGE_PORT_IMAGE_POLICY);

#ifdef CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP
    CHECK(mounted == STORAGE_PORT_ERR_MOUNT && formats == 0);
#else
    CHECK(mounted == STORAGE_PORT_OK && formats == 1);
#endif
}

int main(void)
{
    a_volume_that_mounts_is_left_as_it_is();
    a_mounted_volume_is_never_formatted();
    the_keep_policy_formats_nothing();
    the_policy_of_the_image_follows_its_option();
    a_failed_mount_keeps_its_error();
#ifdef CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP
    an_image_that_keeps_the_volume_refuses_the_format_policy();
#else
    the_format_policy_formats_a_volume_that_does_not_mount();
#endif
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
