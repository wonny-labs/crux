/* SPDX-License-Identifier: Apache-2.0 */

/* The product's part of the update commands: the public keys, through the key port. In place of a
 * bootloader it also supplies the boot data, which the bootloader model of the test sets. The
 * images and their public keys are made while the scenario builds (CMakeLists.txt). */

#include "product.h"

#include "image_state_port.h"
#include "suite.h"

#include <crux/update_agent_key_port.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static const uint8_t running_image[] = {
#include "running/image.inc"
};
static const uint8_t update_image[] = {
#include "update/image.inc"
};
static const uint8_t next_image[] = {
#include "next/image.inc"
};
static const uint8_t foreign_image[] = {
#include "foreign/image.inc"
};
static const uint8_t public_key[] = {
#include "update/public_key.inc"
};
static const uint8_t standby_public_key[] = {
#include "next/public_key.inc"
};
_Static_assert(sizeof public_key == CRUX_UPDATE_ZEPHYR_PUBLIC_KEY_SIZE &&
                   sizeof standby_public_key == CRUX_UPDATE_ZEPHYR_PUBLIC_KEY_SIZE,
               "uncompressed points");

product_image_t product_running_image(void)
{
    return (product_image_t){running_image, sizeof running_image};
}

product_image_t product_update_image(void)
{
    return (product_image_t){update_image, sizeof update_image};
}

product_image_t product_next_image(void)
{
    return (product_image_t){next_image, sizeof next_image};
}

product_image_t product_foreign_image(void)
{
    return (product_image_t){foreign_image, sizeof foreign_image};
}

bool crux_update_zephyr_public_key(const uint8_t **key, size_t *length)
{
    *key = public_key;
    *length = sizeof public_key;
    return true;
}

bool crux_update_zephyr_standby_public_key(const uint8_t **key, size_t *length)
{
    *key = standby_public_key;
    *length = sizeof standby_public_key;
    return true;
}

static crux_image_port_shared_data_t shared;

/* The bootloader model (model.c) reports the slot that it selected. */
void composition_set_running_slot(bool present, crux_image_slot_t slot)
{
    shared = (crux_image_port_shared_data_t){0};
    shared.running_slot_present = present;
    shared.running_slot = slot;
    shared.mode = CRUX_IMAGE_PORT_MODE_RAM_LOAD;
    shared.bootloader_version_present = true;
    shared.bootloader_version = (crux_image_version_t){2, 4, 0, 0};
}

bool crux_image_port_shared_data_get(crux_image_port_shared_data_t *out)
{
    *out = shared;
    return true;
}
