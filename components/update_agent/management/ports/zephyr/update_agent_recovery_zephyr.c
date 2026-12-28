/* SPDX-License-Identifier: Apache-2.0 */

/* The request for serial recovery over Zephyr's retained boot mode, which MCUboot reads and clears
 * at its start (CONFIG_BOOT_SERIAL_BOOT_MODE). */
#include "update_agent_recovery.h"

#include <zephyr/retention/bootmode.h>

bool crux_update_recovery_port_request(void)
{
    return bootmode_set(BOOT_MODE_TYPE_BOOTLOADER) == 0 &&
           bootmode_check(BOOT_MODE_TYPE_BOOTLOADER) == 1;
}
