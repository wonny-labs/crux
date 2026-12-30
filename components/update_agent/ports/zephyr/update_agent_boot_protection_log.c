/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The report of boot partitions without write protection in an image without the security events:
 * one error line in the Zephyr log. An image with them (CONFIG_CRUX_SECURITY_EVENT) builds
 * src/update_agent_boot_protection_event.c instead.
 */
#include "update_agent_port.h"

#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(crux_update_agent_boot, LOG_LEVEL_ERR);

void crux_update_port_boot_protection_missing(bool readable)
{
    if (readable) {
        LOG_ERR("boot partitions not protected against writes");
    } else {
        LOG_ERR("write protection of the boot partitions cannot be read");
    }
}
