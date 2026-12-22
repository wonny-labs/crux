/* SPDX-License-Identifier: Apache-2.0 */
/* Host stand-in for <zephyr/drivers/entropy.h>: the driver API structure only. */
#pragma once

#include <stdint.h>

#include <zephyr/device.h>

struct entropy_driver_api {
    int (*get_entropy)(const struct device *dev, uint8_t *buffer, uint16_t length);
};
