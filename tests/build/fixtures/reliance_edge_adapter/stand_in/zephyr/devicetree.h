/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name: a crux,flash-disk device on the disk "MMC", when
 * the test's build defines STAND_IN_FLASH_DISK, and the entry of a volume on a partition of it,
 * when the build defines STAND_IN_ENTRY. The device has two partitions: 1 MiB at 1 MiB, and 1 MiB
 * at 4 MiB. */
#ifndef STAND_IN_DEVICETREE_H
#define STAND_IN_DEVICETREE_H

#ifdef STAND_IN_ENTRY
#define STAND_IN_OKAY_crux_fstab_reliance_edge 1
#else
#define STAND_IN_OKAY_crux_fstab_reliance_edge 0
#endif
#define DT_HAS_COMPAT_STATUS_OKAY(compatible) STAND_IN_OKAY_##compatible
#define DT_COMPAT_GET_ANY_STATUS_OKAY(compatible) entry
#define DT_PHANDLE(node, property) partition
#define DT_GPARENT(node) flash_disk
#define DT_PROP(node, property) STAND_IN_##property
#define STAND_IN_disk_name "MMC"
#ifndef STAND_IN_erase_block_size
#define STAND_IN_erase_block_size 4096
#endif

#ifdef STAND_IN_FLASH_DISK
#define DT_FOREACH_STATUS_OKAY(compatible, call) call(flash_disk)
#else
#define DT_FOREACH_STATUS_OKAY(compatible, call)
#endif

#define DT_NODE_EXISTS(node) 1
#define DT_CHILD(node, child) child
#define DT_FOREACH_CHILD_STATUS_OKAY(node, call) call(slot_a) call(slot_b)
#define DT_NODE_PATH(node) "/flash/partitions/" #node
#define DT_REG_ADDR(node) STAND_IN_ADDR_##node
#define DT_REG_SIZE(node) 0x100000
#define STAND_IN_ADDR_slot_a 0x100000
#define STAND_IN_ADDR_slot_b 0x400000

#endif
