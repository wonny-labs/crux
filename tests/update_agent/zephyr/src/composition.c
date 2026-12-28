/* SPDX-License-Identifier: Apache-2.0 */
/*
 * What the test composition supplies: the bootloader's boot data (no bootloader runs on native_sim,
 * so CONFIG_CRUX_IMAGE_STATE_BLINFO is off) and the active and standby public keys. It counts the
 * agent's progress through the registration that a product uses. A test sets what the standby key
 * function returns (composition_set_standby()) and which slot holds a release after the change of
 * the signing key (composition_set_key_change()).
 */
#include "image_state_port.h"
#include "suite.h"

#include <crux/service_priority_zephyr.h>
#include <crux/update_agent_key_port.h>
#include <zephyr/ztest.h>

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

static void count_progress(crux_service_thread_t thread, void *context)
{
    (void)context;
    if (thread == CRUX_SERVICE_THREAD_UPDATE) {
        progress_calls++;
    }
}

void composition_init(void)
{
    zassert_equal(crux_service_progress_register(count_progress, NULL), CRUX_OK,
                  "the progress function was not registered");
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

static bool key_change_present;
static crux_image_slot_t key_change_slot;

void composition_set_key_change(bool present, crux_image_slot_t slot)
{
    key_change_present = present;
    key_change_slot = slot;
}

/* Whether the running image is a release after the change of the signing key. */
static bool key_changed(void)
{
    return key_change_present && shared.running_slot_present &&
           shared.running_slot == key_change_slot;
}

bool crux_update_zephyr_public_key(const uint8_t **key, size_t *length)
{
    if (key_changed()) {
        image_standby_public_key(key, length);
        return *key != NULL;
    }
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
    if (standby_mode == COMPOSITION_STANDBY_ABSENT || key_changed()) {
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
