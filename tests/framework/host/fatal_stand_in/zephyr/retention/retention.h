/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for test_retained_zephyr.c only. */
#ifndef STAND_IN_RETENTION_H
#define STAND_IN_RETENTION_H

#include <stddef.h>
#include <stdint.h>

#include <sys/types.h>

#include <zephyr/device.h>

ssize_t retention_size(const struct device *dev);
int retention_is_valid(const struct device *dev);
int retention_read(const struct device *dev, off_t offset, uint8_t *buffer, size_t size);
int retention_write(const struct device *dev, off_t offset, const uint8_t *buffer, size_t size);

#endif
