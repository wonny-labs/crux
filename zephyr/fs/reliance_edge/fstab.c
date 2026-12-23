/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The volume in the devicetree. An enabled crux,fstab,reliance-edge entry gets its mount object
 * here, under the name that Zephyr's FS_FSTAB_ENTRY() gives it, so a composition mounts it as it
 * mounts an entry of Zephyr's own file systems. volume_entry_check.cmake has checked the entry
 * before.
 *
 * Without an entry the volume is the Kconfig sector range of a disk that is named at run time. The
 * build takes it to be the disk of a crux,flash-disk device, if the image has one, and refuses a
 * range that can cover the image slots and the other partitions of that device.
 */
#include "../../drivers/flash/flash_disk_layout.h"
#include "fs_reliance_edge.h"

#include <zephyr/devicetree.h>
#include <zephyr/fs/fs.h>
#include <zephyr/sys/util.h>

#if DT_HAS_COMPAT_STATUS_OKAY(crux_fstab_reliance_edge)

#define ENTRY DT_COMPAT_GET_ANY_STATUS_OKAY(crux_fstab_reliance_edge)
/* The partition is a child of the partitions node of the flash disk. */
#define FLASH_DISK DT_GPARENT(DT_PHANDLE(ENTRY, partition))

struct fs_mount_t FS_FSTAB_ENTRY(ENTRY) = {
    .type = CRUX_FS_RELIANCE_EDGE,
    .mnt_point = FSTAB_ENTRY_DT_MOUNT_POINT(ENTRY),
    .storage_dev = (void *)DT_PROP(FLASH_DISK, disk_name),
    .flags = FSTAB_ENTRY_DT_MOUNT_FLAGS(ENTRY) | FS_MOUNT_FLAG_USE_DISK_ACCESS,
};

#elif !defined(CONFIG_CRUX_FS_RELIANCE_EDGE_OTHER_DISK)

#if CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT == 0
#define VOLUME_APART(flash_disk)                                                                   \
    BUILD_ASSERT(0, "the Reliance Edge volume runs to the end of its disk, and the image has a "   \
                    "crux,flash-disk device: give the volume a crux,fstab,reliance-edge entry, "   \
                    "or set CONFIG_CRUX_FS_RELIANCE_EDGE_OTHER_DISK if it is on another disk");
#else
#define PARTITION_APART_FROM_VOLUME(partition)                                                     \
    FLASH_DISK_PARTITIONS_APART(0, "of the Reliance Edge volume",                                  \
                                CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET *UINT64_C(512),         \
                                CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT *UINT64_C(512),          \
                                DT_NODE_PATH(partition), DT_REG_ADDR(partition),                   \
                                DT_REG_SIZE(partition))
#define VOLUME_APART(flash_disk)                                                                   \
    COND_CODE_1(DT_NODE_EXISTS(DT_CHILD(flash_disk, partitions)),                                  \
                (DT_FOREACH_CHILD_STATUS_OKAY(DT_CHILD(flash_disk, partitions),                    \
                                              PARTITION_APART_FROM_VOLUME)),                       \
                ())
#endif
DT_FOREACH_STATUS_OKAY(crux_flash_disk, VOLUME_APART)

#endif
