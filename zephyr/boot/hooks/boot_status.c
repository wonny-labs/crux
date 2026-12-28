/* SPDX-License-Identifier: Apache-2.0 */
/*
 * What Crux does when MCUboot reports a new status (CONFIG_MCUBOOT_ACTION_HOOKS). MCUboot has one
 * such function for an image, so an image with this file cannot have its own.
 */
#include "flash_disk_recovery.h"

#include <bootutil/mcuboot_status.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>

#define ALLOW_ERASE(node_id) crux_flash_disk_allow_erase(DEVICE_DT_GET(node_id));

void mcuboot_status_change(mcuboot_status_type_t status)
{
    /* MCUboot reports this status in boot_serial_enter() only, which never returns: a session ends
     * in a restart, and no image starts after it. At every other status erase stays refused. */
    if (status == MCUBOOT_STATUS_SERIAL_DFU_ENTERED) {
        DT_FOREACH_STATUS_OKAY(crux_flash_disk, ALLOW_ERASE)
    }
}
