/* SPDX-License-Identifier: Apache-2.0 */
/* Test only: MCUboot's flash areas over arrays in memory (test_recovery.c). */
#pragma once

#include <stddef.h>
#include <stdint.h>

struct flash_area {
    uint8_t id;
    uint32_t size;
    uint8_t *memory;
};

struct flash_sector {
    uint32_t offset;
    uint32_t size;
};

int flash_area_open(uint8_t id, const struct flash_area **area);
void flash_area_close(const struct flash_area *area);
int flash_area_read(const struct flash_area *area, uint32_t offset, void *data, uint32_t size);
int flash_area_write(const struct flash_area *area, uint32_t offset, const void *data,
                     uint32_t size);
int flash_area_erase(const struct flash_area *area, uint32_t offset, uint32_t size);
int flash_area_get_sector(const struct flash_area *area, uint32_t offset,
                          struct flash_sector *sector);
int flash_area_get_sectors(int id, uint32_t *count, struct flash_sector *sectors);
int flash_area_id_from_multi_image_slot(int image, int slot);
int flash_area_id_from_image_slot(int slot);

static inline uint8_t flash_area_get_id(const struct flash_area *area)
{
    return area->id;
}

static inline uint8_t flash_area_get_device_id(const struct flash_area *area)
{
    (void)area;
    return 0;
}

static inline uint32_t flash_area_get_off(const struct flash_area *area)
{
    (void)area;
    return 0;
}

static inline uint32_t flash_area_get_size(const struct flash_area *area)
{
    return area->size;
}

static inline uint32_t flash_area_align(const struct flash_area *area)
{
    (void)area;
    return 8;
}

static inline uint8_t flash_area_erased_val(const struct flash_area *area)
{
    (void)area;
    return 0xFF;
}

static inline uint32_t flash_sector_get_off(const struct flash_sector *sector)
{
    return sector->offset;
}

static inline uint32_t flash_sector_get_size(const struct flash_sector *sector)
{
    return sector->size;
}
