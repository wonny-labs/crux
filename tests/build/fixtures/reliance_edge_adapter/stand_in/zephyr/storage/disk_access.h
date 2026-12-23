/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name: what the block device service calls. */
#ifndef STAND_IN_DISK_ACCESS_H
#define STAND_IN_DISK_ACCESS_H

#include <stdint.h>

#define DISK_IOCTL_GET_SECTOR_COUNT 1
#define DISK_IOCTL_GET_SECTOR_SIZE 2
#define DISK_IOCTL_CTRL_SYNC 5

int disk_access_read(const char *disk, uint8_t *data, uint32_t start, uint32_t count);
int disk_access_write(const char *disk, const uint8_t *data, uint32_t start, uint32_t count);
int disk_access_ioctl(const char *disk, uint8_t command, void *buffer);

#endif
