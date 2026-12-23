/* SPDX-License-Identifier: Apache-2.0 */
/*
 * A product's key source, compiled with nothing but crux::update_agent_key_port. It is an object of
 * its own that no image links, so its two definitions do not meet those of src/main.c. The target
 * must give the key port and neither the agent's own interface nor its private headers.
 */
#include <crux/update_agent_key_port.h>

#if __has_include(<crux/update_agent.h>)
#error "crux/update_agent.h is reachable"
#endif
#if __has_include(<update_agent_zephyr.h>)
#error "update_agent_zephyr.h is reachable"
#endif
#if __has_include(<update_agent_port.h>)
#error "update_agent_port.h is reachable"
#endif

static const uint8_t active[CRUX_UPDATE_ZEPHYR_PUBLIC_KEY_SIZE] = {0x04};

bool crux_update_zephyr_public_key(const uint8_t **key, size_t *length)
{
    *key = active;
    *length = sizeof(active);
    return true;
}

bool crux_update_zephyr_standby_public_key(const uint8_t **key, size_t *length)
{
    (void)key;
    (void)length;
    return false;
}
