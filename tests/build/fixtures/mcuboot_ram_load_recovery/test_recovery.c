/* SPDX-License-Identifier: Apache-2.0 */
/*
 * MCUboot's real loader and image check, with RAM load and serial recovery together, over two slots
 * and a RAM in memory. One scenario per process, so MCUboot's static state is as after a reset.
 */
#include "bootutil/bootutil.h"
#include "bootutil/bootutil_public.h"
#include "bootutil/crypto/sha.h"
#include "bootutil/fault_injection_hardening.h"
#include "bootutil/image.h"
#include "bootutil_priv.h"
#include "flash_map_backend/flash_map_backend.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define SLOT_SIZE 0x8000u
#define SECTOR_SIZE 0x1000u
#define HEADER_SIZE 0x200u
#define PAYLOAD_SIZE 0x3000u
#define LOAD_ADDRESS 0x80000000u
#define WHOLE_IMAGE (HEADER_SIZE + PAYLOAD_SIZE)

static uint8_t slots[2][SLOT_SIZE];
static uint8_t ram[SLOT_SIZE];
static const struct flash_area areas[2] = {
    {.id = 1, .size = SLOT_SIZE, .memory = slots[0]},
    {.id = 2, .size = SLOT_SIZE, .memory = slots[1]},
};
static bool damage_the_copy;
static int failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            printf("line %d: %s\n", __LINE__, #condition);                                         \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

/* The names that MCUboot's own simulator uses for the RAM (bootutil_priv.h, __BOOTSIM__). */
struct bootsim_ram_info *bootsim_get_ram_info(void)
{
    static struct bootsim_ram_info info;

    info.start = LOAD_ADDRESS;
    info.size = sizeof(ram);
    info.base = (uintptr_t)ram - LOAD_ADDRESS;
    return &info;
}

int flash_area_open(uint8_t id, const struct flash_area **area)
{
    if ((id != 1) && (id != 2)) {
        return -1;
    }
    *area = &areas[id - 1];
    return 0;
}

void flash_area_close(const struct flash_area *area)
{
    (void)area;
}

static bool inside(const struct flash_area *area, uint32_t offset, uint32_t size)
{
    return (offset <= area->size) && (size <= area->size - offset);
}

int flash_area_read(const struct flash_area *area, uint32_t offset, void *data, uint32_t size)
{
    if (!inside(area, offset, size)) {
        return -1;
    }
    memcpy(data, area->memory + offset, size);
    if (damage_the_copy && (data == ram)) {
        ram[HEADER_SIZE + 1] ^= 1;
    }
    return 0;
}

int flash_area_write(const struct flash_area *area, uint32_t offset, const void *data,
                     uint32_t size)
{
    if (!inside(area, offset, size)) {
        return -1;
    }
    memcpy(area->memory + offset, data, size);
    return 0;
}

int flash_area_erase(const struct flash_area *area, uint32_t offset, uint32_t size)
{
    if (!inside(area, offset, size)) {
        return -1;
    }
    memset(area->memory + offset, 0xFF, size);
    return 0;
}

int flash_area_get_sector(const struct flash_area *area, uint32_t offset,
                          struct flash_sector *sector)
{
    if (offset >= area->size) {
        return -1;
    }
    sector->offset = offset / SECTOR_SIZE * SECTOR_SIZE;
    sector->size = SECTOR_SIZE;
    return 0;
}

int flash_area_get_sectors(int id, uint32_t *count, struct flash_sector *sectors)
{
    (void)id;
    for (uint32_t i = 0; i < SLOT_SIZE / SECTOR_SIZE; i++) {
        sectors[i].offset = i * SECTOR_SIZE;
        sectors[i].size = SECTOR_SIZE;
    }
    *count = SLOT_SIZE / SECTOR_SIZE;
    return 0;
}

int flash_area_id_from_multi_image_slot(int image, int slot)
{
    (void)image;
    return slot + 1;
}

int flash_area_id_from_image_slot(int slot)
{
    return slot + 1;
}

/* Writes a confirmed image with a correct SHA-256 to the first slot. */
static void write_image(uint8_t fill)
{
    struct image_header header = {
        .ih_magic = IMAGE_MAGIC,
        .ih_load_addr = LOAD_ADDRESS,
        .ih_hdr_size = HEADER_SIZE,
        .ih_img_size = PAYLOAD_SIZE,
        .ih_flags = IMAGE_F_RAM_LOAD,
        .ih_ver = {.iv_major = 1},
    };
    struct image_tlv_info info = {
        .it_magic = IMAGE_TLV_INFO_MAGIC,
        .it_tlv_tot = sizeof(info) + sizeof(struct image_tlv) + IMAGE_HASH_SIZE,
    };
    struct image_tlv entry = {.it_type = IMAGE_TLV_SHA256, .it_len = IMAGE_HASH_SIZE};
    bootutil_sha_context hash;
    uint8_t *slot = slots[0];

    memset(slot, 0xFF, SLOT_SIZE);
    memset(slot, 0, HEADER_SIZE);
    memcpy(slot, &header, sizeof(header));
    memset(slot + HEADER_SIZE, fill, PAYLOAD_SIZE);
    memcpy(slot + WHOLE_IMAGE, &info, sizeof(info));
    memcpy(slot + WHOLE_IMAGE + sizeof(info), &entry, sizeof(entry));
    bootutil_sha_init(&hash);
    bootutil_sha_update(&hash, slot, WHOLE_IMAGE);
    bootutil_sha_finish(&hash, slot + WHOLE_IMAGE + sizeof(info) + sizeof(entry));
    bootutil_sha_drop(&hash);
    CHECK(boot_set_next(&areas[0], false, true) == 0);
}

static bool starts(void)
{
    struct boot_rsp response;
    FIH_DECLARE(result, FIH_FAILURE);

    FIH_CALL(boot_go, result, &response);
    return FIH_EQ(result, FIH_SUCCESS);
}

/* The check of an image in a slot, as boot_serial.c calls it to list or to confirm an image. */
static bool recovery_accepts_the_slot(void)
{
    struct image_header header;
    uint8_t buffer[64];
    FIH_DECLARE(result, FIH_FAILURE);

    memcpy(&header, slots[0], sizeof(header));
    FIH_CALL(bootutil_img_validate, result, NULL, &header, &areas[0], buffer, sizeof(buffer), NULL,
             0, NULL);
    return FIH_EQ(result, FIH_SUCCESS);
}

static void start(void)
{
    write_image(0x11);
    CHECK(starts());
    CHECK(memcmp(ram, slots[0], WHOLE_IMAGE) == 0);
}

/* The start judges the copy that will run, not the slot. */
static void damaged_copy(void)
{
    write_image(0x11);
    damage_the_copy = true;
    CHECK(!starts());
}

/*
 * MCUboot's boot_serial_start_inactivity() and boot_serial_check_start() do not say that the image
 * is in the slot. If boot_go() did not run before such a session, the initial value decides.
 */
static void recovery_without_the_call(void)
{
    write_image(0x22);
    CHECK(recovery_accepts_the_slot());
    slots[0][HEADER_SIZE + 1] ^= 1;
    CHECK(!recovery_accepts_the_slot());
}

/* The caller of such a session has to say it. boot_go() did not run before it. */
static void recovery_first(void)
{
    boot_set_image_data_in_nvm();
    recovery_without_the_call();
}

/* A session without a limit (boot_serial_start()) calls boot_set_image_data_in_nvm(). */
static void recovery_after_a_start(void)
{
    write_image(0x11);
    CHECK(starts());
    boot_set_image_data_in_nvm();
    write_image(0x22);
    CHECK(recovery_accepts_the_slot());
    slots[0][HEADER_SIZE + 1] ^= 1;
    CHECK(!recovery_accepts_the_slot());
}

int main(int argc, char **argv)
{
    static const struct {
        const char *name;
        void (*run)(void);
    } scenarios[] = {
        {"start", start},
        {"damaged copy", damaged_copy},
        {"recovery first", recovery_first},
        {"recovery without the call", recovery_without_the_call},
        {"recovery after a start", recovery_after_a_start},
    };

    for (size_t i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
        if ((argc == 2) && (strcmp(argv[1], scenarios[i].name) == 0)) {
            scenarios[i].run();
            return (failures == 0) ? 0 : 1;
        }
    }
    printf("unknown scenario\n");
    return 2;
}
