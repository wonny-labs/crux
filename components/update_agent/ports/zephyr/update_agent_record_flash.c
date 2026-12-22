/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The record port over record slots on a Zephyr flash area: the dedicated partition
 * crux_update_record_partition, for example in the eMMC user area through the crux,flash-disk
 * driver, whose write block of one 512-byte sector NVS refuses (NVS takes a write block of at most
 * 32 bytes). The two copies, their record slots, the record format and the power-cut rules are the
 * portable store's (src/update_agent_attempt_store.h); this file only maps the partition onto it,
 * as the counter store provider does (update_agent_counter_flash.c).
 *
 * Geometry: the erase page from the flash page layout (CONFIG_FLASH_PAGE_LAYOUT), checked to be
 * uniform over the partition; the write block from flash_area_align(). Erasing uses
 * flash_area_flatten(), which erases where the device needs an erase and writes the erased value
 * where it does not. The store reads every record back after its write. The partition starts on a
 * native unit (CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH_NATIVE_UNIT) and holds at least four of them.
 *
 * load() returns false when the partition cannot be opened, its pages differ, a slot cannot be
 * read, or no record is valid and one fails its check; the agent then starts with record_lost.
 * Not reentrant; the update agent's lock serialises every port call.
 */
#include "update_agent_attempt_store.h"
#include "update_agent_layout.h"
#include "update_agent_port.h"
#include "update_agent_zephyr.h"

#include <zephyr/drivers/flash.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/toolchain.h>

#if !PARTITION_EXISTS(crux_update_record_partition)
#error "The record provider needs the partition crux_update_record_partition"
#endif

#define NATIVE_UNIT CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH_NATIVE_UNIT

BUILD_ASSERT(PARTITION_OFFSET(crux_update_record_partition) % NATIVE_UNIT == 0,
             "crux_update_record_partition must start on a native unit");
BUILD_ASSERT(PARTITION_SIZE(crux_update_record_partition) >= 4 * NATIVE_UNIT,
             "crux_update_record_partition needs at least four native units");

/* Refuses another partition of the same node and, with CONFIG_CRUX_UPDATE_AGENT_DISK_VOLUME_CHECK,
 * a Reliance Edge volume or LittleFS on a block device over the partition. FatFs is not checked. */
CRUX_UPDATE_LAYOUT_CHECK_PARTITION(crux_update_record_partition)

void crux_update_zephyr_record_reset(void)
{
    /* Nothing is kept in RAM between calls: every call reads the partition. */
}

static bool area_read(void *context, uint32_t offset, void *data, uint32_t length)
{
    return flash_area_read(context, (off_t)offset, data, length) == 0;
}

static bool area_write(void *context, uint32_t offset, const void *data, uint32_t length)
{
    return flash_area_write(context, (off_t)offset, data, length) == 0;
}

static bool area_erase(void *context, uint32_t offset, uint32_t length)
{
    return flash_area_flatten(context, (off_t)offset, length) == 0;
}

/* The erase page size when every page of the area has the same size, else 0. */
static uint32_t uniform_page(const struct flash_area *fa)
{
    const struct device *dev = flash_area_get_device(fa);
    struct flash_pages_info info;
    if (dev == NULL || flash_get_page_info_by_offs(dev, fa->fa_off, &info) != 0 || info.size == 0 ||
        info.start_offset != fa->fa_off || fa->fa_size % info.size != 0) {
        return 0;
    }
    const uint32_t page = (uint32_t)info.size;
    for (size_t offset = page; offset < fa->fa_size; offset += page) {
        if (flash_get_page_info_by_offs(dev, fa->fa_off + (off_t)offset, &info) != 0 ||
            info.size != page) {
            return 0;
        }
    }
    return page;
}

static bool open_medium(const struct flash_area **fa, update_counter_medium_t *medium)
{
    if (flash_area_open(PARTITION_ID(crux_update_record_partition), fa) != 0) {
        return false;
    }
    const uint32_t page = uniform_page(*fa);
    const size_t size = (*fa)->fa_size;
    if (page == 0 || size != (uint32_t)size) {
        flash_area_close(*fa);
        return false;
    }
    *medium = (update_counter_medium_t){
        .context = (void *)*fa,
        .read = area_read,
        .write = area_write,
        .erase = area_erase,
        .size = (uint32_t)size,
        .page_size = page,
        .write_block = flash_area_align(*fa),
        .native_unit = NATIVE_UNIT,
    };
    return true;
}

bool crux_update_port_record_load(bool *present, crux_image_attempt_t *attempt)
{
    const struct flash_area *fa = NULL;
    update_counter_medium_t medium;
    if (!open_medium(&fa, &medium)) {
        return false;
    }
    bool ok = update_attempt_store_load(&medium, present, attempt);
    flash_area_close(fa);
    return ok;
}

bool crux_update_port_record_store(const crux_image_attempt_t *attempt)
{
    const struct flash_area *fa = NULL;
    update_counter_medium_t medium;
    if (!open_medium(&fa, &medium)) {
        return false;
    }
    bool ok = update_attempt_store_store(&medium, attempt);
    flash_area_close(fa);
    return ok;
}

bool crux_update_port_record_clear(void)
{
    const struct flash_area *fa = NULL;
    update_counter_medium_t medium;
    if (!open_medium(&fa, &medium)) {
        return false;
    }
    bool ok = update_attempt_store_clear(&medium);
    flash_area_close(fa);
    return ok;
}
