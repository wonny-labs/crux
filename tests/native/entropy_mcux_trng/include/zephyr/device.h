/* SPDX-License-Identifier: Apache-2.0 */
/* Host stand-in for the parts of <zephyr/device.h> that the TRNG driver uses. */
#pragma once

#include <stddef.h>

struct device {
    const void *config;
    const void *api;
};

#define DT_INST_REG_ADDR(inst) 0x400CC000UL

#define DEVICE_API(_class, _name) const struct _class##_driver_api _name

/* The device and its init function are exported to the model, not placed in a section. */
#define DEVICE_DT_INST_DEFINE(inst, init_fn, pm, data, config_ptr, level, prio, api_ptr)           \
    const struct device model_trng_device = {.config = (config_ptr), .api = (api_ptr)};            \
    int (*const model_trng_init)(const struct device *) = (init_fn)
