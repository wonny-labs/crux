/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for the host test of the storage step only: the
 * one node crux_framework_storage, whose file system and property the test's build gives. */
#ifndef STAND_IN_DEVICETREE_H
#define STAND_IN_DEVICETREE_H

#define DT_NODELABEL(label) label
#define DT_NODE_HAS_COMPAT(node, compatible) STAND_IN_IS_##compatible
#define DT_PROP(node, property) STAND_IN_##property

#ifdef STAND_IN_FATFS
#define STAND_IN_IS_zephyr_fstab_littlefs 0
#else
#define STAND_IN_IS_zephyr_fstab_littlefs 1
#endif
#ifndef STAND_IN_no_format
#define STAND_IN_no_format 1
#endif

#endif
