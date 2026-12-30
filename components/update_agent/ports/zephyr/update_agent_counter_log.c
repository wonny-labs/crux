/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The reports of a security counter store that is damaged or cannot be read, in an image without
 * the security events: one error line each in the Zephyr log. An image with them
 * (CONFIG_CRUX_SECURITY_EVENT) builds src/update_agent_security_events.c instead. With the log off,
 * a damaged store shows only in the result and the status of the update agent, and one that cannot
 * be read only in the result of a refused update: after a confirm, nothing shows it
 * (docs/update-agent-contract.md).
 */
#include "update_agent_port.h"

#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(crux_update_agent, LOG_LEVEL_ERR);

void crux_update_port_counter_corrupt(bool recovered, uint32_t value)
{
    (void)value;
    if (recovered) {
        LOG_ERR("security counter store damaged: the running image's counter is used");
    } else {
        LOG_ERR("security counter store damaged: update refused");
    }
}

void crux_update_port_counter_unreadable(void)
{
    LOG_ERR("security counter store cannot be read: its minimum is unknown");
}
