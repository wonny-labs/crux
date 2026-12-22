/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Build-time layout check of the update agent's dedicated partitions, crux_update_counter_partition
 * and crux_update_record_partition. A provider that uses one runs, at file scope:
 *
 *     CRUX_UPDATE_LAYOUT_CHECK_PARTITION(crux_update_counter_partition)
 *
 * The build then fails with one error line when the partition overlaps:
 * - another partition under the same parent node (fixed-partitions, or the parent of
 *   zephyr,mapped-partition nodes), such as the partition of a LittleFS volume on a flash area.
 *   Partitions that touch, where one ends at the other's start, pass.
 * - with CONFIG_CRUX_UPDATE_AGENT_DISK_VOLUME_CHECK, on a crux,flash-disk device: the Reliance Edge
 *   volume (CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET and _SECTOR_COUNT, a count of 0 runs to the
 *   end of the disk), or LittleFS on a block device (CONFIG_FS_LITTLEFS_BLK_DEV), which uses its
 *   disk from the first sector to the last. The check takes the volume to be on the disk under
 *   that crux,flash-disk device; the Kconfig help of the option says when to turn it off.
 *
 * Partition offsets are Zephyr's flash map offsets into their flash device (PARTITION_NODE_OFFSET).
 * On crux,flash-disk that is the byte offset on the disk, with 512-byte sectors. Every range is
 * half-open and computed in 64 bits. The caller includes <zephyr/toolchain.h> (BUILD_ASSERT) and,
 * for the devicetree macro, <zephyr/storage/flash_map.h>. The range macros need neither, so the
 * host tests compile them alone (tests/build/test_update_agent_layout.py).
 */
#ifndef CRUX_UPDATE_AGENT_LAYOUT_H
#define CRUX_UPDATE_AGENT_LAYOUT_H

#include <stdint.h>

#define CRUX_UPDATE_LAYOUT_SECTOR_SIZE 512u

/* [start_a, start_a + size_a) and [start_b, start_b + size_b) share a byte. */
#define CRUX_UPDATE_LAYOUT_OVERLAP(start_a, size_a, start_b, size_b)                               \
    ((uint64_t)(start_a) < (uint64_t)(start_b) + (uint64_t)(size_b) &&                             \
     (uint64_t)(start_b) < (uint64_t)(start_a) + (uint64_t)(size_a))

#if defined(CONFIG_CRUX_UPDATE_AGENT_DISK_VOLUME_CHECK) && defined(CONFIG_CRUX_FS_RELIANCE_EDGE)
#define CRUX_UPDATE_LAYOUT_RELIANCE_START                                                          \
    ((uint64_t)CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET * CRUX_UPDATE_LAYOUT_SECTOR_SIZE)
#define CRUX_UPDATE_LAYOUT_RELIANCE_SIZE                                                           \
    (CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT == 0                                                \
         ? UINT64_MAX - CRUX_UPDATE_LAYOUT_RELIANCE_START                                          \
         : (uint64_t)CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT * CRUX_UPDATE_LAYOUT_SECTOR_SIZE)
#define CRUX_UPDATE_LAYOUT_RELIANCE_COVERS(start, size)                                            \
    CRUX_UPDATE_LAYOUT_OVERLAP(start, size, CRUX_UPDATE_LAYOUT_RELIANCE_START,                     \
                               CRUX_UPDATE_LAYOUT_RELIANCE_SIZE)
#else
#define CRUX_UPDATE_LAYOUT_RELIANCE_COVERS(start, size) 0
#endif

#if defined(CONFIG_CRUX_UPDATE_AGENT_DISK_VOLUME_CHECK) && defined(CONFIG_FS_LITTLEFS_BLK_DEV)
#define CRUX_UPDATE_LAYOUT_LITTLEFS_COVERS(start, size) ((size) != 0)
#else
#define CRUX_UPDATE_LAYOUT_LITTLEFS_COVERS(start, size) 0
#endif

/* The disk volumes of the image against a partition on a crux,flash-disk device. */
#define CRUX_UPDATE_LAYOUT_CHECK_DISK_VOLUMES(name, start, size)                                   \
    BUILD_ASSERT(!(CRUX_UPDATE_LAYOUT_RELIANCE_COVERS(start, size)),                               \
                 name " overlaps the Reliance Edge volume: set "                                   \
                      "CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET and _SECTOR_COUNT outside it");  \
    BUILD_ASSERT(!(CRUX_UPDATE_LAYOUT_LITTLEFS_COVERS(start, size)),                               \
                 name " is on a disk that LittleFS on a block device "                             \
                      "(CONFIG_FS_LITTLEFS_BLK_DEV) uses from its first sector to its last");

/* One other partition against the partition; same is 1 for the partition itself. */
#define CRUX_UPDATE_LAYOUT_CHECK_SIBLING(name, same, start, size, other_start, other_size)         \
    BUILD_ASSERT((same) || !CRUX_UPDATE_LAYOUT_OVERLAP(start, size, other_start, other_size),      \
                 name " overlaps another partition");

/* The devicetree form, with Zephyr's flash map macros: offsets within the flash device. */
#define CRUX_UPDATE_LAYOUT_SIBLING(other, label)                                                   \
    COND_CODE_1(                                                                                   \
        DT_NODE_HAS_PROP(other, reg),                                                              \
        (CRUX_UPDATE_LAYOUT_CHECK_SIBLING(                                                         \
            STRINGIFY(label), DT_SAME_NODE(other, DT_NODELABEL(label)),                            \
            PARTITION_NODE_OFFSET(DT_NODELABEL(label)), PARTITION_NODE_SIZE(DT_NODELABEL(label)),  \
            PARTITION_NODE_OFFSET(other), PARTITION_NODE_SIZE(other))),                            \
        ())

/* Every check above for the partition with this node label. */
#define CRUX_UPDATE_LAYOUT_CHECK_PARTITION(label)                                                  \
    DT_FOREACH_CHILD_STATUS_OKAY_VARGS(DT_PARENT(DT_NODELABEL(label)), CRUX_UPDATE_LAYOUT_SIBLING, \
                                       label)                                                      \
    COND_CODE_1(                                                                                   \
        DT_NODE_HAS_COMPAT(PARTITION_NODE_MTD(DT_NODELABEL(label)), crux_flash_disk),              \
        (CRUX_UPDATE_LAYOUT_CHECK_DISK_VOLUMES(#label, PARTITION_NODE_OFFSET(DT_NODELABEL(label)), \
                                               PARTITION_NODE_SIZE(DT_NODELABEL(label)))),         \
        ())

#endif /* CRUX_UPDATE_AGENT_LAYOUT_H */
