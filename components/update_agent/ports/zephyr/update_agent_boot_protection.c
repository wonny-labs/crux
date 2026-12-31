/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The boot protection read over the crux,flash-disk device of the image slots, whose driver reads
 * the state of the eMMC once at init (CONFIG_CRUX_FLASH_DISK_BOOT_PROTECTION). This sends no
 * command.
 */
#include "flash_disk_boot_protection.h"
#include "update_agent_port.h"

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/toolchain.h>

#define SLOT_DEVICE DT_MTD_FROM_PARTITION(DT_NODELABEL(slot0_partition))

BUILD_ASSERT(DT_NODE_HAS_COMPAT(SLOT_DEVICE, crux_flash_disk),
             "CONFIG_CRUX_UPDATE_AGENT_BOOT_PROTECTION needs slot0_partition on a crux,flash-disk "
             "device");

crux_update_port_boot_protection_t crux_update_port_boot_protection_read(void)
{
    switch (crux_flash_disk_boot_protection(DEVICE_DT_GET(SLOT_DEVICE))) {
    case CRUX_FLASH_DISK_BOOT_PROTECTION_ON:
        return CRUX_UPDATE_PORT_BOOT_PROTECTION_ON;
    case CRUX_FLASH_DISK_BOOT_PROTECTION_OFF:
        return CRUX_UPDATE_PORT_BOOT_PROTECTION_OFF;
    default:
        return CRUX_UPDATE_PORT_BOOT_PROTECTION_UNREADABLE;
    }
}
