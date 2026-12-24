/* SPDX-License-Identifier: Apache-2.0 */

/* The retained port over Zephyr's retention calls (framework/ports/zephyr/retained_zephyr.c): the
 * fatal error handler can run before the retention device is ready, and then no retention call may
 * reach it. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/retention/retention.h>

#include "retained_port.h"

#define SIZE 40u

static int failures;
static int checks;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

struct device stand_in_region;
static uint8_t area[SIZE];
static ssize_t area_size = (ssize_t)SIZE;
static int valid = 1;
static int calls_before_ready;

static void called(const struct device *dev)
{
    if (!dev->ready) {
        calls_before_ready++;
    }
}

bool device_is_ready(const struct device *dev)
{
    return dev->ready;
}

ssize_t retention_size(const struct device *dev)
{
    called(dev);
    return area_size;
}

int retention_is_valid(const struct device *dev)
{
    called(dev);
    return valid;
}

int retention_read(const struct device *dev, off_t offset, uint8_t *buffer, size_t size)
{
    called(dev);
    memcpy(buffer, &area[offset], size);
    return 0;
}

int retention_write(const struct device *dev, off_t offset, const uint8_t *buffer, size_t size)
{
    called(dev);
    memcpy(&area[offset], buffer, size);
    return 0;
}

unsigned int irq_lock(void)
{
    return 0u;
}

void irq_unlock(unsigned int key)
{
    (void)key;
}

int main(void)
{
    uint8_t out[SIZE] = {1u, 2u, 3u};
    uint8_t in[SIZE] = {0u};

    CHECK(!crux_framework_retained_port_present());
    CHECK(!crux_framework_retained_port_read(in, sizeof in));
    CHECK(!crux_framework_retained_port_write(out, sizeof out));
    CHECK(calls_before_ready == 0);

    stand_in_region.ready = true;
    CHECK(crux_framework_retained_port_present());
    CHECK(crux_framework_retained_port_write(out, sizeof out));
    CHECK(crux_framework_retained_port_read(in, sizeof in));
    CHECK(memcmp(in, out, sizeof in) == 0);

    /* Zephyr returns 0 for a wrong prefix or checksum and a negative error for a failed read. */
    valid = 0;
    CHECK(!crux_framework_retained_port_read(in, sizeof in));
    valid = -5;
    CHECK(!crux_framework_retained_port_read(in, sizeof in));
    valid = 1;
    area_size = (ssize_t)SIZE - 1;
    CHECK(!crux_framework_retained_port_read(in, sizeof in));
    CHECK(!crux_framework_retained_port_write(out, sizeof out));
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
