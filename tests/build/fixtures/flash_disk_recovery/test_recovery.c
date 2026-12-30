/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The erase switch of the flash-disk driver, with the driver and MCUboot's status hook as they are.
 * One run of the program is one start of the bootloader. The argument names the case.
 */
#include "stand_in.h"

#include <bootutil/mcuboot_status.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY)
#include "flash_disk_recovery.h"
#endif

#define SECTOR 512U
#define PAGE 4096U
#define DISK_SIZE (4U * PAGE)
#define CONTENT 0x5A

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #condition);                                 \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static uint8_t media[2][DISK_SIZE];
static unsigned int writes;

static uint8_t *medium(const char *disk)
{
    return media[strcmp(disk, "MMC") == 0 ? 0 : 1];
}

int disk_access_init(const char *disk)
{
    (void)disk;
    return 0;
}

int disk_access_read(const char *disk, uint8_t *data, uint32_t sector, uint32_t count)
{
    memcpy(data, medium(disk) + sector * SECTOR, count * SECTOR);
    return 0;
}

int disk_access_write(const char *disk, const uint8_t *data, uint32_t sector, uint32_t count)
{
    writes++;
    memcpy(medium(disk) + sector * SECTOR, data, count * SECTOR);
    return 0;
}

int disk_access_ioctl(const char *disk, uint8_t command, void *value)
{
    (void)disk;
    if (command == DISK_IOCTL_GET_SECTOR_COUNT) {
        *(uint32_t *)value = DISK_SIZE / SECTOR;
    } else if (command == DISK_IOCTL_GET_SECTOR_SIZE) {
        *(uint32_t *)value = SECTOR;
    }
    return 0;
}

static int erase(const struct device *dev, off_t offset, size_t size)
{
    return ((const struct flash_driver_api *)dev->api)->erase(dev, offset, size);
}

static void check_refused(const struct device *dev)
{
    unsigned int before = writes;

    CHECK(erase(dev, 0, PAGE) == -ENOTSUP);
    CHECK(erase(dev, 0, DISK_SIZE) == -ENOTSUP);
    CHECK(writes == before);
}

#if defined(CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY)
static bool holds(int disk, size_t offset, size_t size, uint8_t value)
{
    for (size_t i = offset; i < offset + size; i++) {
        if (media[disk][i] != value) {
            return false;
        }
    }
    return true;
}

static void check_erases_one_page(const struct device *dev, int disk)
{
    unsigned int before = writes;

    /* The checks of the range still apply. */
    CHECK(erase(dev, SECTOR, PAGE) == -EINVAL);
    CHECK(erase(dev, 0, SECTOR) == -EINVAL);
    CHECK(erase(dev, DISK_SIZE, PAGE) == -EINVAL);
    CHECK(writes == before);
    CHECK(holds(disk, 0, DISK_SIZE, CONTENT));

    CHECK(erase(dev, PAGE, PAGE) == 0);
    CHECK(holds(disk, 0, PAGE, CONTENT));
    CHECK(holds(disk, PAGE, PAGE, 0xFF));
    CHECK(holds(disk, 2U * PAGE, 2U * PAGE, CONTENT));
}
#endif

int main(int argc, char **argv)
{
    const struct device *first = &stand_in_flash_disk_0;
    const struct device *second = &stand_in_flash_disk_1;
    const char *name = argc == 2 ? argv[1] : "";

    memset(media, CONTENT, sizeof(media));
    CHECK(first->init(first) == 0 && second->init(second) == 0);
    check_refused(first);
    check_refused(second);

#if defined(CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY)
    if (strcmp(name, "one device") == 0) {
        crux_flash_disk_allow_erase(first);
        check_erases_one_page(first, 0);
        check_refused(second);
        return 0;
    }
    if (strcmp(name, "statuses") == 0) {
        /* One status more than MCUboot has, for a status that a later version adds. */
        for (int status = 0; status <= MCUBOOT_STATUS_SERIAL_DFU_ENTERED + 1; status++) {
            if (status != MCUBOOT_STATUS_SERIAL_DFU_ENTERED) {
                mcuboot_status_change((mcuboot_status_type_t)status);
                check_refused(first);
                check_refused(second);
            }
        }
        CHECK(holds(0, 0, DISK_SIZE, CONTENT) && holds(1, 0, DISK_SIZE, CONTENT));
        mcuboot_status_change(MCUBOOT_STATUS_SERIAL_DFU_ENTERED);
        check_erases_one_page(first, 0);
        check_erases_one_page(second, 1);
        return 0;
    }
#endif
    CHECK(strcmp(name, "refused") == 0);
    return 0;
}
