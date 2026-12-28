/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for MCUboot's header of this name, for tests without MCUboot in the workspace: the
 * same statuses with the same values. tests/build/test_flash_disk_recovery.py compares the two when
 * the workspace has MCUboot. */
#ifndef STAND_IN_MCUBOOT_STATUS_H
#define STAND_IN_MCUBOOT_STATUS_H

typedef enum {
    MCUBOOT_STATUS_STARTUP = 0,
    MCUBOOT_STATUS_UPGRADING,
    MCUBOOT_STATUS_BOOTABLE_IMAGE_FOUND,
    MCUBOOT_STATUS_NO_BOOTABLE_IMAGE_FOUND,
    MCUBOOT_STATUS_BOOT_FAILED,
    MCUBOOT_STATUS_USB_DFU_WAITING,
    MCUBOOT_STATUS_USB_DFU_ENTERED,
    MCUBOOT_STATUS_USB_DFU_TIMED_OUT,
    MCUBOOT_STATUS_SERIAL_DFU_ENTERED,
} mcuboot_status_type_t;

void mcuboot_status_change(mcuboot_status_type_t status);

#endif
