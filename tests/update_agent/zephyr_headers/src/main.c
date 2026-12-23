/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Build only: an image without the update commands whose own code calls the update agent, with the
 * boot data read through blinfo_lookup(). It supplies the two public keys and nothing else, with
 * public headers only: a port that Crux did not supply would fail the link. It never runs. It is
 * also the build of an image for the field: the security counter check on, the service functions
 * off.
 */
#include <crux/update_agent.h>
#include <crux/update_agent_key_port.h>

/* Kconfig drops a symbol with an unmet dependency and only warns. */
#if !defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER) || defined(CONFIG_CRUX_UPDATE_AGENT_SERVICE)
#error "this build needs the security counter check on and the service option off"
#endif
#if !defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER_REPORT)
#error "this build needs Crux's own report of a damaged counter store"
#endif
#if defined(CONFIG_CRUX_THREAD) || defined(CONFIG_CRUX_SECURITY_EVENT)
#error "this build needs Crux Thread and the security events off"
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

int main(void)
{
    static const crux_update_config_t config = {0x200u, 0x80000000u};
    static const uint8_t image[1];
    crux_update_memory_source_t memory;
    crux_update_source_t source = crux_update_source_memory(&memory, image, sizeof(image));

    if (crux_update_start(&config) != CRUX_UPDATE_OK ||
        crux_update_begin(&source) != CRUX_UPDATE_OK) {
        return 1;
    }
    return crux_update_confirm() == CRUX_UPDATE_OK ? 0 : 1;
}
