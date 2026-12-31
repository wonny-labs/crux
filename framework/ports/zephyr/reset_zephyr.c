/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The system side of the reset record and the reset input (framework/src/reset_port.h): the flash
 * partition crux_framework_reset_record, and time.
 *
 * Copy 0 is at the start of the first erase page and copy 1 at the start of the last, so the erase
 * of one never touches the other. The rest of the partition is not used. The pages must have one
 * size, and flash_area_flatten() erases where the device needs an erase and writes the erased value
 * where it does not, as an eMMC does through the crux,flash-disk driver.
 */

#include "../../src/reset_port.h"

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>

#include "reset_layout.h"

#define COPIES 2u
/* The largest write block of a supported device: one sector of an eMMC. */
#define WRITE_BLOCK_MAX 512u

RESET_LAYOUT_CHECK()

/* One write, padded to the write block. The port has one caller at a time. */
static uint8_t block[WRITE_BLOCK_MAX] __aligned(4);

/* The page size when every page of the partition has it, else 0. */
static size_t uniform_page(const struct flash_area *area)
{
    const struct device *device = flash_area_get_device(area);
    struct flash_pages_info info;

    if (device == NULL || flash_get_page_info_by_offs(device, area->fa_off, &info) != 0 ||
        info.size == 0u || info.start_offset != area->fa_off || area->fa_size % info.size != 0u) {
        return 0u;
    }
    const size_t page = info.size;

    for (size_t offset = page; offset < area->fa_size; offset += page) {
        if (flash_get_page_info_by_offs(device, area->fa_off + (off_t)offset, &info) != 0 ||
            info.size != page) {
            return 0u;
        }
    }
    return page;
}

/* Open the partition and find a copy in it. */
static bool open_copy(unsigned copy, const struct flash_area **area, off_t *offset, size_t *page)
{
    if (copy >= COPIES ||
        flash_area_open(PARTITION_ID(crux_framework_reset_record), area) != 0) {
        return false;
    }
    *page = uniform_page(*area);
    if (*page == 0u || (*area)->fa_size < COPIES * *page) {
        flash_area_close(*area);
        return false;
    }
    *offset = copy == 0u ? 0 : (off_t)((*area)->fa_size - *page);
    return true;
}

bool crux_framework_reset_port_read(unsigned copy, uint8_t *data, size_t size)
{
    const struct flash_area *area;
    off_t offset;
    size_t page;

    if (!open_copy(copy, &area, &offset, &page)) {
        return false;
    }
    const bool read = size <= page && flash_area_read(area, offset, data, size) == 0;

    flash_area_close(area);
    return read;
}

bool crux_framework_reset_port_write(unsigned copy, const uint8_t *data, size_t size)
{
    const struct flash_area *area;
    off_t offset;
    size_t page;

    if (!open_copy(copy, &area, &offset, &page)) {
        return false;
    }
    const size_t length = ROUND_UP(size, flash_area_align(area));
    bool written = false;

    if (length <= sizeof block && length <= page) {
        memset(block, flash_area_erased_val(area), sizeof block);
        memcpy(block, data, size);
        written = flash_area_flatten(area, offset, page) == 0 &&
                  flash_area_write(area, offset, block, length) == 0;
    }
    flash_area_close(area);
    return written;
}

uint32_t crux_framework_reset_port_uptime(void)
{
    return k_uptime_get_32();
}

void crux_framework_reset_port_msleep(uint32_t ms)
{
    (void)k_msleep((int32_t)ms);
}
