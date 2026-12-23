/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_FLASH_DISK_LAYOUT_H
#define CRUX_FLASH_DISK_LAYOUT_H

/*
 * The range check of the partitions of a crux,flash-disk device, for BUILD_ASSERT. Zephyr checks a
 * partition against the size of its flash, and not against the other partitions. Here a wrong
 * offset would let an erase of one partition destroy a slot, a record or a file system volume. The
 * check knows ranges only, not what a partition holds.
 */

#include <stdint.h>

/* Fails the build when the two ranges share a byte. Ranges that touch pass. The sums are 64 bits
 * wide, because the end of a range may be 4 GiB. checked_elsewhere is 1 for a pair that another use
 * of the macro covers, and for a partition with itself. */
#define FLASH_DISK_PARTITIONS_APART(checked_elsewhere, path_a, start_a, size_a, path_b, start_b,   \
                                    size_b)                                                        \
    BUILD_ASSERT((checked_elsewhere) || (uint64_t)(start_a) + (size_a) <= (uint64_t)(start_b) ||   \
                     (uint64_t)(start_b) + (size_b) <= (uint64_t)(start_a),                        \
                 "partitions " path_a " and " path_b " overlap");

#endif
