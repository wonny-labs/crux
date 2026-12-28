/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name: one device, whose state the test sets. */
#ifndef STAND_IN_DEVICE_H
#define STAND_IN_DEVICE_H

#include <stdbool.h>

struct device {
    bool ready;
};
extern struct device stand_in_flash_disk;

#define DEVICE_DT_GET(node) (&stand_in_flash_disk)

static inline bool device_is_ready(const struct device *device)
{
    return device->ready;
}

#endif
