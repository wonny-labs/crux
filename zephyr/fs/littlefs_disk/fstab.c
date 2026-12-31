/* SPDX-License-Identifier: Apache-2.0 */
/*
 * A LittleFS volume that is a whole disk, in the devicetree. The enabled crux,fstab,littlefs-disk
 * entry gets its mount object here, under the name that Zephyr's FS_FSTAB_ENTRY() gives it, so a
 * composition mounts it as it mounts an entry of Zephyr's own file systems. Zephyr's LittleFS entry
 * takes a flash partition only. volume_check.cmake has checked the entry before.
 */
#include <zephyr/devicetree.h>
#include <zephyr/fs/fs.h>
#include <zephyr/fs/littlefs.h>

#define ENTRY DT_COMPAT_GET_ANY_STATUS_OKAY(crux_fstab_littlefs_disk)

FS_LITTLEFS_DECLARE_DEFAULT_CONFIG(volume);

/* No-format always: Zephyr's mount otherwise formats a disk that it cannot read. */
struct fs_mount_t FS_FSTAB_ENTRY(ENTRY) = {
    .type = FS_LITTLEFS,
    .mnt_point = FSTAB_ENTRY_DT_MOUNT_POINT(ENTRY),
    .fs_data = &volume,
    .storage_dev = (void *)DT_PROP(DT_PHANDLE(ENTRY, disk), disk_name),
    .flags = FSTAB_ENTRY_DT_MOUNT_FLAGS(ENTRY) | FS_MOUNT_FLAG_USE_DISK_ACCESS |
             FS_MOUNT_FLAG_NO_FORMAT,
};
