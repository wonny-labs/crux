/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for test_crash_dump.c only. */
#ifndef STAND_IN_DEVICE_H
#define STAND_IN_DEVICE_H

#include <stdbool.h>

struct device {
    int unused;
};

extern const struct device stand_in_area;

#define DEVICE_DT_GET(node) (&stand_in_area)

bool device_is_ready(const struct device *dev);

#endif
