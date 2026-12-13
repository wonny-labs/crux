/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Build only: a composition of the update agent with the boot data read through blinfo_lookup().
 * It supplies the three inputs of update_agent_zephyr.h and starts the agent. It never runs.
 */
#include "update_agent_port.h"
#include "update_agent_zephyr.h"

#include <crux/update_agent.h>

bool crux_update_zephyr_public_key(const uint8_t **key, size_t *length)
{
    *key = NULL;
    *length = 0;
    return false;
}

bool crux_update_zephyr_standby_public_key(const uint8_t **key, size_t *length)
{
    *key = NULL;
    *length = 0;
    return false;
}

void crux_update_port_progress(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)phase;
    (void)done;
    (void)total;
}

int main(void)
{
    static const crux_update_config_t config = {0x200u, 0x80000000u};
    return crux_update_start(&config) == CRUX_UPDATE_OK ? 0 : 1;
}
