/* SPDX-License-Identifier: Apache-2.0 */
#ifndef VOLUME_DISK_H
#define VOLUME_DISK_H

/*
 * What the cases of the persistent volume scenario share: the volume object that the framework
 * mounts, the eMMC below it, byte for byte, and the framework's log.
 */

#include <stdint.h>

#include <zephyr/fs/fs.h>

/* The File root of the file area, as framework/src/storage_port.h numbers it. */
#define AREA_ROOT 4

/* The volume object that Zephyr declares for the fstab entry. The framework mounts the same one. */
struct fs_mount_t *volume(void);

/* Make an empty file system on the volume's partition, as the preparation of a device does. */
void volume_format(void);

/* Write a pattern to every page of the eMMC outside the volume, so that any later write shows. */
void disk_fill_outside_volume(void);

/* Digests of what would survive a power cut: every byte outside the volume, and the volume's. */
uint32_t disk_digest_outside_volume(void);
uint32_t disk_digest_volume(void);

/* Keep a copy of the volume's bytes, and put it back. The volume is not mounted during either. */
void disk_save_volume(void);
void disk_restore_volume(void);

/* Everything that Crux Logging has written so far. */
const char *volume_log(void);

#endif
