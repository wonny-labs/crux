/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name: one crux,fstab,littlefs-disk entry on the disk
 * "SD". */
#ifndef STAND_IN_DEVICETREE_H
#define STAND_IN_DEVICETREE_H

#define DT_COMPAT_GET_ANY_STATUS_OKAY(compatible) entry
#define DT_PHANDLE(node, property) disk
#define DT_PROP(node, property) STAND_IN_##property
#define STAND_IN_disk_name "SD"

#endif
