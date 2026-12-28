/* SPDX-License-Identifier: Apache-2.0 */
/* The module itself. It is in the image with and without its commands. */
#include "pump.h"

#include <zephyr/sys/atomic.h>

static atomic_t speed = ATOMIC_INIT(7);

unsigned pump_speed(void)
{
    return (unsigned)atomic_get(&speed);
}

void pump_set_speed(unsigned value)
{
    atomic_set(&speed, (atomic_val_t)value);
}
