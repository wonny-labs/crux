/* SPDX-License-Identifier: Apache-2.0 */

/* The request for serial recovery over Zephyr's retained boot mode, which MCUboot reads and clears
 * at its start (CONFIG_BOOT_SERIAL_BOOT_MODE). */
#include "update_agent_recovery.h"

#include <zephyr/devicetree.h>
#include <zephyr/retention/bootmode.h>
#include <zephyr/toolchain.h>

/* Both images need the same record. Without a prefix and a checksum, the bootloader can take a byte
 * that a power-on left in the RAM for a request. */
BUILD_ASSERT((DT_PROP_LEN_OR(DT_CHOSEN(zephyr_boot_mode), prefix, 0) > 0) &&
                 (DT_PROP_OR(DT_CHOSEN(zephyr_boot_mode), checksum, 0) > 0),
             "The chosen node zephyr,boot-mode needs a prefix and a checksum");

bool crux_update_recovery_port_request(void)
{
    return bootmode_set(BOOT_MODE_TYPE_BOOTLOADER) == 0 &&
           bootmode_check(BOOT_MODE_TYPE_BOOTLOADER) == 1;
}
