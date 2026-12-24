/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for test_retained_zephyr.c only. */
#ifndef STAND_IN_DEVICE_H
#define STAND_IN_DEVICE_H

#include <stdbool.h>

struct device {
    bool ready;
};

extern struct device stand_in_region;

#define DEVICE_DT_GET(node) (&(node))

bool device_is_ready(const struct device *dev);

#endif
