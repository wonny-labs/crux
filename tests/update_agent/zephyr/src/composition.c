/*
 * What the test composition supplies: the bootloader's boot data (no bootloader runs on native_sim,
 * so CONFIG_CRUX_IMAGE_STATE_BLINFO is off), the public key and the progress hook.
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

void crux_update_port_progress(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)phase;
    (void)done;
    (void)total;
    progress_calls++;
}
