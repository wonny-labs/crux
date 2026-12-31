/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_FLASH_DISK_BOOT_PROTECTION_H
#define CRUX_FLASH_DISK_BOOT_PROTECTION_H

#include <zephyr/device.h>

/** The write protection of the two boot partitions of the eMMC, as read at init. */
enum crux_flash_disk_boot_protection {
    /** Not known: no read, a failed or implausible one, or a reserved value. The zero value. */
    CRUX_FLASH_DISK_BOOT_PROTECTION_UNREADABLE = 0,
    /** Read, and at least one boot partition is not protected. */
    CRUX_FLASH_DISK_BOOT_PROTECTION_OFF,
    /** Read, and both are protected, for good or until the eMMC's next power cycle or reset. */
    CRUX_FLASH_DISK_BOOT_PROTECTION_ON,
};

/**
 * @brief The write protection of the boot partitions, read once when the device was initialised.
 *
 * Exists only with CONFIG_CRUX_FLASH_DISK_BOOT_PROTECTION. It sends no command, so any thread may
 * call it. A change after init is not seen.
 *
 * @param dev A crux,flash-disk device.
 */
enum crux_flash_disk_boot_protection crux_flash_disk_boot_protection(const struct device *dev);

#endif
