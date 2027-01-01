/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for the host tests of the storage step only: the
 * entry crux_framework_storage on volume_partition, whose file system and property the test's build
 * gives, and with STAND_IN_SECOND_ON a second LittleFS entry on the partition that it names. */
#ifndef STAND_IN_DEVICETREE_H
#define STAND_IN_DEVICETREE_H

#define DT_NODELABEL(label) label
#define DT_NODE_HAS_COMPAT(node, compatible) STAND_IN_IS_##compatible
#define DT_PROP(node, property) STAND_IN_##property
#define DT_NODE_PATH(node) STAND_IN_PATH(node)
#define STAND_IN_PATH(node) "/fstab/" #node
#define DT_PHANDLE(node, property) STAND_IN_PHANDLE(node)
#define STAND_IN_PHANDLE(node) STAND_IN_PARTITION_OF_##node
#define DT_SAME_NODE(a, b) STAND_IN_SAME(a, b)
#define STAND_IN_SAME(a, b) (STAND_IN_ID_##a == STAND_IN_ID_##b)

#define STAND_IN_ID_crux_framework_storage 1
#define STAND_IN_ID_second_entry 2
#define STAND_IN_ID_volume_partition 3
#define STAND_IN_ID_other_partition 4
#define STAND_IN_PARTITION_OF_crux_framework_storage volume_partition
#ifdef STAND_IN_SECOND_ON
#define STAND_IN_PARTITION_OF_second_entry STAND_IN_SECOND_ON
#define DT_FOREACH_STATUS_OKAY(compatible, call) call(crux_framework_storage) call(second_entry)
#else
#define DT_FOREACH_STATUS_OKAY(compatible, call) call(crux_framework_storage)
#endif

#ifdef STAND_IN_LITTLEFS_DISK
#define STAND_IN_IS_crux_fstab_littlefs_disk 1
#else
#define STAND_IN_IS_crux_fstab_littlefs_disk 0
#endif
#if defined(STAND_IN_FATFS) || defined(STAND_IN_LITTLEFS_DISK)
#define STAND_IN_IS_zephyr_fstab_littlefs 0
#define STAND_IN_IS_crux_fstab_reliance_edge 0
#elif defined(STAND_IN_RELIANCE_EDGE)
#define STAND_IN_IS_zephyr_fstab_littlefs 0
#define STAND_IN_IS_crux_fstab_reliance_edge 1
#else
#define STAND_IN_IS_zephyr_fstab_littlefs 1
#define STAND_IN_IS_crux_fstab_reliance_edge 0
#endif
#ifndef STAND_IN_no_format
#define STAND_IN_no_format 1
#endif
#ifndef STAND_IN_automount
#define STAND_IN_automount 0
#endif

#endif
