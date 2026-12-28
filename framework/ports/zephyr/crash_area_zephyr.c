/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The adapter zone of the crash record's memory (framework/src/crash_port.h): the retained memory
 * that the devicetree node label crux_framework_crash names. The core dump backend
 * (crash_zephyr.c) writes it in a fault, and the next start reads, stores and erases it. It is
 * apart from the backend, so that a native_sim image, which has no core dump, can run the store.
 *
 * Status: run in host tests and on native_sim, where a test driver stands for the RAM; never run on
 * a Cortex-M, emulated or real. That a reset of a board keeps this memory has not been shown.
 */

#include "../../src/crash_port.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/retained_mem.h>
#include <zephyr/kernel.h>

#define CRASH_NODE DT_NODELABEL(crux_framework_crash)

BUILD_ASSERT(DT_REG_SIZE(DT_PARENT(CRASH_NODE)) >= CRASH_AREA_MIN,
             "the memory of crux_framework_crash is too small");

static const struct device *const area = DEVICE_DT_GET(CRASH_NODE);

static bool area_read(size_t offset, uint8_t *bytes, size_t size)
{
    return device_is_ready(area) && retained_mem_read(area, (off_t)offset, bytes, size) == 0;
}

static bool area_write(size_t offset, const uint8_t *bytes, size_t size)
{
    return device_is_ready(area) && retained_mem_write(area, (off_t)offset, bytes, size) == 0;
}

static const crash_memory_t memory = {DT_REG_SIZE(DT_PARENT(CRASH_NODE)), area_read, area_write};

const crash_memory_t *crux_framework_crash_port_memory(void)
{
    return &memory;
}

void crux_framework_crash_port_read(crash_report_t *report)
{
    crux_framework_crash_read(&memory, report);
}

bool crux_framework_crash_port_erase(void)
{
    return crux_framework_crash_erase(&memory);
}
