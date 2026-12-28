/* SPDX-License-Identifier: Apache-2.0 */
/* Host stand-in for <zephyr/pm/device.h>: the action type, and the action function exported to the
 * model. */
#pragma once

#include <stddef.h>

struct device;

enum pm_device_action {
    PM_DEVICE_ACTION_SUSPEND,
    PM_DEVICE_ACTION_RESUME,
    PM_DEVICE_ACTION_TURN_OFF,
    PM_DEVICE_ACTION_TURN_ON,
};

#define PM_DEVICE_DT_INST_DEFINE(inst, action_fn)                                                  \
    int (*const model_trng_pm_action)(const struct device *, enum pm_device_action) = (action_fn)

#define PM_DEVICE_DT_INST_GET(inst) NULL
