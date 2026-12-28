/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_FLASH_DISK_RECOVERY_H
#define CRUX_FLASH_DISK_RECOVERY_H

#include <zephyr/device.h>

/**
 * @brief Allow erase on a device that refuses it, until the next restart.
 *
 * Exists only with CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY. For the hook that MCUboot calls when a
 * serial recovery session starts (zephyr/boot/hooks/boot_status.c), and for nothing else: a session
 * ends in a restart, so no image starts after this call. Nothing closes the erase again. Call it
 * from the thread that uses the device.
 *
 * @param dev A crux,flash-disk device.
 */
void crux_flash_disk_allow_erase(const struct device *dev);

#endif
