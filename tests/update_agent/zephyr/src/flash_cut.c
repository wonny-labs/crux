/*
 * A power cut on the flash simulator. The simulator's write and erase callbacks count every byte
 * write and every erase unit. While a cut is armed, the operations up to the limit land and every
 * later one leaves the medium as it was, as if power had failed: the call still returns success,
 * because after a real cut nothing runs to see a failure, and the test ends the boot right after.
 * A byte is the unit of a cut, so a write of several bytes can be cut in the middle (a torn write).
 */
#include "suite.h"

#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/flash/flash_simulator.h>

static const struct device *const flash = DEVICE_DT_GET(DT_CHOSEN(zephyr_flash_controller));
static uint8_t *memory;
static size_t memory_size;
static const struct flash_simulator_params *params;
static uint32_t count;
static uint32_t limit;
static bool armed;
static bool fired;

static bool lands(void)
{
    count++;
    if (armed && count > limit) {
        fired = true;
        return false;
    }
    return true;
}

static int write_byte(const struct device *dev, off_t offset, uint8_t data)
{
    (void)dev;
    if (offset < 0 || (size_t)offset >= memory_size) {
        return -EINVAL;
    }
    return lands() ? data : memory[offset];
}

static int erase_unit(const struct device *dev, off_t unit_offset)
{
    (void)dev;
    if (unit_offset < 0 || (size_t)unit_offset + params->erase_unit > memory_size) {
        return -EINVAL;
    }
    if (lands()) {
        memset(&memory[unit_offset], params->erase_value, params->erase_unit);
    }
    return 0;
}

static const struct flash_simulator_cb callbacks = {
    .write_byte = write_byte,
    .erase_unit = erase_unit,
};

void flash_cut_init(void)
{
    memory = flash_simulator_get_memory(flash, &memory_size);
    params = flash_simulator_get_params(flash);
    flash_simulator_set_callbacks(flash, &callbacks);
    flash_cut_disarm();
}

void flash_cut_arm(uint32_t operations)
{
    count = 0;
    limit = operations;
    fired = false;
    armed = true;
}

void flash_cut_disarm(void)
{
    armed = false;
    count = 0;
}

uint32_t flash_cut_operations(void)
{
    return count;
}

bool flash_cut_fired(void)
{
    return fired;
}
