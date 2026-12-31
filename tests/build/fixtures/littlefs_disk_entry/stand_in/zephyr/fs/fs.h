/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name: what the mount object of the entry uses. The entry
 * has the property read-only, so that the test sees that the flags of the devicetree are kept. */
#ifndef STAND_IN_FS_H
#define STAND_IN_FS_H

#include <stdint.h>

#define FS_LITTLEFS 1
#define FS_MOUNT_FLAG_NO_FORMAT 1
#define FS_MOUNT_FLAG_READ_ONLY 2
#define FS_MOUNT_FLAG_USE_DISK_ACCESS 8
#define STAND_IN_FSTAB_ENTRY(node) z_fsmp_##node
#define FS_FSTAB_ENTRY(node) STAND_IN_FSTAB_ENTRY(node)
#define FSTAB_ENTRY_DT_MOUNT_POINT(node) "/lfs"
#define FSTAB_ENTRY_DT_MOUNT_FLAGS(node) FS_MOUNT_FLAG_READ_ONLY

struct fs_mount_t {
    int type;
    const char *mnt_point;
    void *fs_data;
    void *storage_dev;
    uint8_t flags;
};

#endif
