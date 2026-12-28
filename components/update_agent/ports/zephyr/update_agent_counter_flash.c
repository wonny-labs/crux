/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The security counter store port over a Zephyr flash area: the dedicated partition
 * crux_update_counter_partition, for example in the eMMC user area through the crux,flash-disk
 * driver. The two copies, their record slots, the record format and the power-cut rules are the
 * portable store's (src/update_agent_counter_store.h); this file only maps the partition onto it.
 *
 * Geometry: the erase page from the flash page layout (CONFIG_FLASH_PAGE_LAYOUT), checked to be
 * uniform over the partition; the write block from flash_area_align(). Erasing uses
 * flash_area_flatten(), which erases where the device needs an erase and writes the erased value
 * where it does not. The store reads every record back after its write. On crux,flash-disk every
 * write and erase call is flushed before it returns (zephyr/drivers/flash/flash_disk.c). The
 * partition starts on a native unit (CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH_NATIVE_UNIT) and
 * holds at least four of them, and the store refuses an erase page that is not whole native units.
 *
 * Security limit: CRC-32 detects damage, not tampering. Without RPMB, anyone who can write the eMMC
 * user area can forge a record, erase both copies or restore an older image of the partition, and
 * so lower the floor; see docs/update-agent-contract.md.
 *
 * The partition holds nothing else. No Crux call erases or formats it: keep it out of every file
 * system, settings area and factory-reset erase of the product (docs/update-agent-contract.md).
 * Not reentrant; the update agent's lock serialises every port call.
 */
#include "update_agent_counter_store.h"
#include "update_agent_layout.h"
#include "update_agent_port.h"

#include <zephyr/drivers/flash.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/toolchain.h>

#if !PARTITION_EXISTS(crux_update_counter_partition)
#error "The counter store provider needs the partition crux_update_counter_partition"
#endif

#define NATIVE_UNIT CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH_NATIVE_UNIT

/* Each slot in native units of its own, so a torn write cannot reach a second slot or copy. The
 * runtime check adds that the erase page is a whole number of native units. */
BUILD_ASSERT(PARTITION_OFFSET(crux_update_counter_partition) % NATIVE_UNIT == 0,
             "crux_update_counter_partition must start on a native unit");
BUILD_ASSERT(PARTITION_SIZE(crux_update_counter_partition) >= 4 * NATIVE_UNIT,
             "crux_update_counter_partition needs at least four native units");

/* Refuses another partition of the same node and, with CONFIG_CRUX_UPDATE_AGENT_DISK_VOLUME_CHECK,
 * a Reliance Edge volume or LittleFS on a block device over the partition. FatFs is not checked. */
CRUX_UPDATE_LAYOUT_CHECK_PARTITION(crux_update_counter_partition)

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

/* Opens the partition and describes it; false when it cannot be opened or its pages differ. The
 * portable store refuses a geometry outside its layout. */
static bool open_medium(const struct flash_area **fa, update_counter_medium_t *medium)
{
    if (flash_area_open(PARTITION_ID(crux_update_counter_partition), fa) != 0) {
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

crux_update_port_counter_result_t crux_update_port_counter_load(uint32_t copy, uint32_t *value)
{
    const struct flash_area *fa = NULL;
    update_counter_medium_t medium;
    if (!open_medium(&fa, &medium)) {
        return CRUX_UPDATE_PORT_COUNTER_IO;
    }
    crux_update_port_counter_result_t result = update_counter_store_load(&medium, copy, value);
    flash_area_close(fa);
    return result;
}

bool crux_update_port_counter_store(uint32_t copy, uint32_t value)
{
    const struct flash_area *fa = NULL;
    update_counter_medium_t medium;
    if (!open_medium(&fa, &medium)) {
        return false;
    }
    bool ok = update_counter_store_store(&medium, copy, value);
    flash_area_close(fa);
    return ok;
}
