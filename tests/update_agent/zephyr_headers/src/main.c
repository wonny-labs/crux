/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Build only: a composition of the update agent with the boot data read through blinfo_lookup().
 * It supplies the three inputs of update_agent_zephyr.h and the corrupt-store report, and starts
 * the agent. It never runs. It is also the build of an image for the field: the security counter
 * check on, the service functions off.
 */
#include "update_agent_port.h"
#include "update_agent_zephyr.h"

#include <crux/update_agent.h>

/* Kconfig drops a symbol with an unmet dependency and only warns. */
#if !defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER) || defined(CONFIG_CRUX_UPDATE_AGENT_SERVICE)
#error "this build needs the security counter check on and the service option off"
#endif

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

void crux_update_port_counter_corrupt(bool recovered, uint32_t value)
{
    (void)recovered;
    (void)value;
}

int main(void)
{
    static const crux_update_config_t config = {0x200u, 0x80000000u};
    return crux_update_start(&config) == CRUX_UPDATE_OK ? 0 : 1;
}
