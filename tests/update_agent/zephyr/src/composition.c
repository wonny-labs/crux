/* SPDX-License-Identifier: Apache-2.0 */
/*
 * What the test composition supplies: the bootloader's boot data (no bootloader runs on native_sim,
 * so CONFIG_CRUX_IMAGE_STATE_BLINFO is off), the active and standby public keys and the progress
 * hook. A test sets what the standby key hook returns (composition_set_standby()).
 */
#include "image_state_port.h"
#include "suite.h"
#include "update_agent_port.h"
#include "update_agent_zephyr.h"

static crux_image_port_shared_data_t shared;
static size_t progress_calls;

void composition_set_running_slot(bool present, crux_image_slot_t slot)
{
    shared = (crux_image_port_shared_data_t){0};
    shared.running_slot_present = present;
    shared.running_slot = slot;
    shared.mode = CRUX_IMAGE_PORT_MODE_RAM_LOAD;
    shared.bootloader_version_present = true;
    shared.bootloader_version = (crux_image_version_t){2, 4, 0, 0};
}

size_t composition_progress_calls(void)
{
    return progress_calls;
}

bool crux_image_port_shared_data_get(crux_image_port_shared_data_t *out)
{
    *out = shared;
    return true;
}

bool crux_update_zephyr_public_key(const uint8_t **key, size_t *length)
{
    image_public_key(key, length);
    return *key != NULL;
}

static composition_standby_t standby_mode;

void composition_set_standby(composition_standby_t mode)
{
    standby_mode = mode;
}

bool crux_update_zephyr_standby_public_key(const uint8_t **key, size_t *length)
{
    /* 0x04, then X = 0 and Y = 0: the point (0, 0) is not on P-256, whose b is not zero. */
    static const uint8_t not_a_point[65] = {0x04};
    if (standby_mode == COMPOSITION_STANDBY_ABSENT) {
        return false;
    }
    if (standby_mode == COMPOSITION_STANDBY_INVALID) {
        *key = not_a_point;
        *length = sizeof(not_a_point);
        return true;
    }
#if defined(CONFIG_UPDATE_AGENT_NATIVE_IMGTOOL_IMAGE)
    if (standby_mode == COMPOSITION_STANDBY_IMGTOOL) {
        imgtool_public_key(key, length);
        return true;
    }
#endif
    image_standby_public_key(key, length);
    if (standby_mode == COMPOSITION_STANDBY_BROKEN) {
        *length -= 1u;
    }
    return *key != NULL;
}

void crux_update_port_progress(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)phase;
    (void)done;
    (void)total;
    progress_calls++;
}
