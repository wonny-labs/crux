/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Build-time check of the partition crux_framework_reset_record: no other partition on the same
 * device may cover it, also not the partition of the volume, which can be in another partition
 * table. A volume over a disk of the crux,flash-disk driver is refused by the build of that driver.
 *
 * Include after <zephyr/toolchain.h> and, for the devicetree form, <zephyr/devicetree.h> and
 * <zephyr/storage/flash_map.h>. The range check needs neither, so a host test compiles it alone
 * (tests/framework/tooling/test_framework_reset_input.py).
 */
#ifndef RESET_LAYOUT_H
#define RESET_LAYOUT_H

#include <stdint.h>

#define RESET_LAYOUT_CHECK_OTHER(same, start, size, other_start, other_size)                       \
    BUILD_ASSERT((same) != 0 ||                                                                    \
                     (uint64_t)(other_start) + (uint64_t)(other_size) <= (uint64_t)(start) ||      \
                     (uint64_t)(start) + (uint64_t)(size) <= (uint64_t)(other_start),              \
                 "crux_framework_reset_record overlaps another partition");

#define RESET_LAYOUT_RECORD DT_NODELABEL(crux_framework_reset_record)
#define RESET_LAYOUT_VOLUME DT_NODELABEL(crux_framework_storage)

#define RESET_LAYOUT_OTHER(other)                                                                  \
    RESET_LAYOUT_CHECK_OTHER(DT_SAME_NODE(other, RESET_LAYOUT_RECORD),                             \
                             PARTITION_NODE_OFFSET(RESET_LAYOUT_RECORD),                           \
                             PARTITION_NODE_SIZE(RESET_LAYOUT_RECORD),                             \
                             PARTITION_NODE_OFFSET(other), PARTITION_NODE_SIZE(other))

#define RESET_LAYOUT_SIBLING(other)                                                                \
    COND_CODE_1(DT_NODE_HAS_PROP(other, reg), (RESET_LAYOUT_OTHER(other)), ())

/* The partition of the volume when it is on the same flash device. */
#define RESET_LAYOUT_VOLUME_ON_DEVICE(volume)                                                      \
    BUILD_ASSERT(!DT_SAME_NODE(volume, RESET_LAYOUT_RECORD),                                       \
                 "crux_framework_storage is on the partition crux_framework_reset_record");        \
    COND_CODE_1(DT_SAME_NODE(PARTITION_NODE_MTD(volume), PARTITION_NODE_MTD(RESET_LAYOUT_RECORD)), \
                (RESET_LAYOUT_OTHER(volume)), ())

#define RESET_LAYOUT_CHECK()                                                                       \
    DT_FOREACH_CHILD_STATUS_OKAY(DT_PARENT(RESET_LAYOUT_RECORD), RESET_LAYOUT_SIBLING)             \
    COND_CODE_1(DT_NODE_HAS_PROP(RESET_LAYOUT_VOLUME, partition),                                  \
                (RESET_LAYOUT_VOLUME_ON_DEVICE(DT_PHANDLE(RESET_LAYOUT_VOLUME, partition))), ())

#endif
