/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The slot port over Zephyr flash areas: the staging slot is the flash partition slot0_partition
 * or slot1_partition that the boot record names as inactive. Any other slot is refused, so the
 * agent cannot write the running image.
 *
 * Geometry: the erase sector from the flash page layout (CONFIG_FLASH_PAGE_LAYOUT), checked to be
 * uniform over the slot; the write block from flash_area_align(); the erased value from
 * flash_area_erased_val(). The trailer area is every sector from the one that holds the swap
 * information (boot_swap_info_off() of bootutil's public API) to the end of the slot, so an image
 * never shares a sector with the trailer. That the swap information is the lowest trailer field
 * that RAM load without encryption uses is an inference from bootutil_misc.h at MCUboot d7a6b3d9
 * (the swap size, encryption keys and swap status lie below it); it is not verified.
 * Erasing uses flash_area_flatten(), which erases where the device needs an erase and writes the
 * erased value where it does not.
 */
#include "update_agent_port.h"

#include <bootutil/bootutil_public.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/storage/flash_map.h>

#define BLANK_CHUNK 256u

static const uint8_t slot_area[CRUX_IMAGE_SLOT_COUNT] = {
    PARTITION_ID(slot0_partition),
    PARTITION_ID(slot1_partition),
};

static bool open_staging(crux_image_slot_t slot, const struct flash_area **fa)
{
    crux_image_boot_record_t record;
    if (slot >= CRUX_IMAGE_SLOT_COUNT || crux_image_boot_record_get(&record) != CRUX_IMAGE_OK ||
        slot != record.inactive_slot) {
        return false;
    }
    return flash_area_open(slot_area[slot], fa) == 0;
}

/* The erase sector size when every page of the area has the same size, else 0. */
static uint32_t uniform_sector(const struct flash_area *fa)
{
    const struct device *dev = flash_area_get_device(fa);
    struct flash_pages_info info;
    if (dev == NULL || flash_get_page_info_by_offs(dev, fa->fa_off, &info) != 0 || info.size == 0 ||
        info.start_offset != fa->fa_off || fa->fa_size % info.size != 0) {
        return 0;
    }
    const uint32_t sector = (uint32_t)info.size;
    for (size_t offset = sector; offset < fa->fa_size; offset += sector) {
        if (flash_get_page_info_by_offs(dev, fa->fa_off + (off_t)offset, &info) != 0 ||
            info.size != sector) {
            return 0;
        }
    }
    return sector;
}

bool crux_update_port_slot_geometry(crux_image_slot_t slot, crux_update_port_slot_geometry_t *geo)
{
    const struct flash_area *fa = NULL;
    if (!open_staging(slot, &fa)) {
        return false;
    }
    bool ok = false;
    const uint32_t sector = uniform_sector(fa);
    const uint32_t swap_info = boot_swap_info_off(fa);
    if (sector != 0 && swap_info < fa->fa_size) {
        geo->size = (uint32_t)fa->fa_size;
        geo->sector_size = sector;
        geo->trailer_size = geo->size - swap_info / sector * sector;
        geo->write_block = flash_area_align(fa);
        geo->erased_value = flash_area_erased_val(fa);
        ok = true;
    }
    flash_area_close(fa);
    return ok;
}

bool crux_update_port_slot_erase(crux_image_slot_t slot, uint32_t sector)
{
    const struct flash_area *fa = NULL;
    if (!open_staging(slot, &fa)) {
        return false;
    }
    const uint32_t size = uniform_sector(fa);
    bool ok = size != 0 && ((uint64_t)sector + 1u) * size <= fa->fa_size &&
              flash_area_flatten(fa, (off_t)((uint64_t)sector * size), size) == 0;
    flash_area_close(fa);
    return ok;
}

bool crux_update_port_slot_sector_blank(crux_image_slot_t slot, uint32_t sector, bool *blank)
{
    const struct flash_area *fa = NULL;
    if (!open_staging(slot, &fa)) {
        return false;
    }
    const uint32_t size = uniform_sector(fa);
    const uint8_t erased = flash_area_erased_val(fa);
    bool ok = size != 0 && ((uint64_t)sector + 1u) * size <= fa->fa_size;
    *blank = true;
    uint8_t buffer[BLANK_CHUNK];
    for (uint32_t done = 0; ok && *blank && done < size; done += BLANK_CHUNK) {
        const uint32_t n = size - done < BLANK_CHUNK ? size - done : BLANK_CHUNK;
        const off_t offset = (off_t)((uint64_t)sector * size + done);
        if (flash_area_read(fa, offset, buffer, n) != 0) {
            ok = false;
            break;
        }
        for (uint32_t i = 0; i < n; i++) {
            if (buffer[i] != erased) {
                *blank = false;
                break;
            }
        }
    }
    flash_area_close(fa);
    return ok;
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in update_agent_port.h */
bool crux_update_port_slot_write(crux_image_slot_t slot, uint32_t offset, const void *data,
                                 uint32_t length)
{
    const struct flash_area *fa = NULL;
    if (!open_staging(slot, &fa)) {
        return false;
    }
    bool ok = flash_area_write(fa, (off_t)offset, data, length) == 0;
    flash_area_close(fa);
    return ok;
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in update_agent_port.h */
bool crux_update_port_slot_read(crux_image_slot_t slot, uint32_t offset, void *data,
                                uint32_t length)
{
    const struct flash_area *fa = NULL;
    if (!open_staging(slot, &fa)) {
        return false;
    }
    bool ok = flash_area_read(fa, (off_t)offset, data, length) == 0;
    flash_area_close(fa);
    return ok;
}

#if defined(CRUX_UPDATE_AGENT_COUNTER)
/*
 * The running-image read of the security counter check: read only, from the partition that the
 * boot record names as running. Nothing here writes that partition.
 */
/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in update_agent_port.h */
bool crux_update_port_running_read(uint32_t offset, void *data, uint32_t length)
{
    crux_image_boot_record_t record;
    if (crux_image_boot_record_get(&record) != CRUX_IMAGE_OK ||
        record.running_slot >= CRUX_IMAGE_SLOT_COUNT) {
        return false;
    }
    const struct flash_area *fa = NULL;
    if (flash_area_open(slot_area[record.running_slot], &fa) != 0) {
        return false;
    }
    bool ok = (uint64_t)offset + length <= fa->fa_size &&
              flash_area_read(fa, (off_t)offset, data, length) == 0;
    flash_area_close(fa);
    return ok;
}
#endif
