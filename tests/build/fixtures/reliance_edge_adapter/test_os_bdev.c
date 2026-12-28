/* SPDX-License-Identifier: Apache-2.0 */
/* The block device service of the Reliance Edge adapter (zephyr/fs/reliance_edge/os_bdev.c) over a
 * disk in memory. The file system sees the volume as a whole device from sector 0. The test asks
 * where each request lands on the disk, and that none can leave the volume. The build gives the
 * volume as CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET and _SECTOR_COUNT. */
#include "fs_reliance_edge_priv.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <redfs.h>
#include <redvolume.h>
#include <zephyr/device.h>
#include <zephyr/storage/disk_access.h>

#define FIRST ((uint32_t)CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET)
#define FIXED ((uint32_t)CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT)
#define DISK_SECTORS 8192u
#define SECTORS (FIXED != 0u ? FIXED : DISK_SECTORS - FIRST)

/* The volume of an image with the option is on another disk than the flash device's "MMC". */
#if defined(CONFIG_CRUX_FS_RELIANCE_EDGE_OTHER_DISK)
#define DISK "SD"
#else
#define DISK "MMC"
#endif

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

struct device stand_in_flash_disk = {.ready = true};

/* The volume table of the configuration folder. */
VOLCONF_CONST VOLCONF gaRedVolConf[1];

/* The disk, and the last transfer that reached it. */
static uint32_t disk_sectors;
static uint32_t disk_sector_size;
static int disk_result;
static int ioctl_result;
static unsigned int ioctls;
static unsigned int transfers;
static uint32_t last_start;
static uint32_t last_count;
static const char *last_disk;

int disk_access_read(const char *disk, uint8_t *data, uint32_t start, uint32_t count)
{
    (void)data;
    transfers++;
    last_disk = disk;
    last_start = start;
    last_count = count;
    return disk_result;
}

int disk_access_write(const char *disk, const uint8_t *data, uint32_t start, uint32_t count)
{
    (void)data;
    return disk_access_read(disk, NULL, start, count);
}

int disk_access_ioctl(const char *disk, uint8_t command, void *buffer)
{
    ioctls++;
    last_disk = disk;
    if (command == DISK_IOCTL_GET_SECTOR_SIZE) {
        *(uint32_t *)buffer = disk_sector_size;
    } else if (command == DISK_IOCTL_GET_SECTOR_COUNT) {
        *(uint32_t *)buffer = disk_sectors;
    }
    return ioctl_result;
}

static uint8_t data[512];

/* A read and a write of the same sectors of the volume. They must give the same result. */
static REDSTATUS transfer(uint64_t start, uint32_t count)
{
    const unsigned int before = transfers;
    const REDSTATUS read = RedOsBDevRead(0u, start, count, data);
    const unsigned int after_read = transfers;
    const uint32_t read_start = last_start;
    const REDSTATUS write = RedOsBDevWrite(0u, start, count, data);

    CHECK(read == write);
    CHECK(transfers - after_read == after_read - before);
    CHECK(last_start == read_start);
    return read;
}

static void refused(uint64_t start, uint32_t count)
{
    const unsigned int before = transfers;

    CHECK(transfer(start, count) == -RED_EINVAL);
    CHECK(transfers == before);
}

/* A new mount of the disk with this geometry. */
static REDSTATUS open_disk(uint32_t sectors, uint32_t sector_size)
{
    disk_sectors = sectors;
    disk_sector_size = sector_size;
    CHECK(crux_red_bdev_select(DISK) == 0);
    return RedOsBDevOpen(0u, BDEV_O_RDWR);
}

static void the_volume_is_a_device_of_its_own(void)
{
    BDEVINFO info = {0};

    CHECK(open_disk(DISK_SECTORS, 512u) == 0);
    CHECK(RedOsBDevGetGeometry(0u, &info) == 0);
    CHECK(info.ulSectorSize == 512u && info.ullSectorCount == SECTORS);

    CHECK(transfer(0u, 8u) == 0);
    CHECK(last_start == FIRST && last_count == 8u && strcmp(last_disk, DISK) == 0);
    CHECK(transfer(SECTORS - 8u, 8u) == 0);
    CHECK(last_start == FIRST + SECTORS - 8u);
    CHECK(transfer(0u, SECTORS) == 0);
    CHECK(last_start == FIRST && last_count == SECTORS);
    CHECK(RedOsBDevFlush(0u) == 0);
}

static void a_request_outside_the_volume_never_reaches_the_disk(void)
{
    CHECK(open_disk(DISK_SECTORS, 512u) == 0);
    refused(SECTORS, 1u);
    refused(SECTORS - 1u, 2u);
    refused(0u, SECTORS + 1u);
    refused(1u, UINT32_MAX);
    refused(UINT32_MAX, 1u);
    refused((uint64_t)UINT32_MAX + 1u, 1u);
    /* A configuration that adds the offset itself, below the volume by a wrapped sum. */
    refused(UINT64_MAX, 1u);
    refused(UINT64_MAX - FIRST, 1u);
}

static void nothing_is_reached_while_the_volume_is_not_open(void)
{
    CHECK(open_disk(DISK_SECTORS, 512u) == 0);
    CHECK(RedOsBDevClose(0u) == 0);
    refused(0u, 1u);
    CHECK(open_disk(DISK_SECTORS, 512u) == 0);
    CHECK(crux_red_bdev_select(DISK) == 0);
    refused(0u, 1u);
    CHECK(RedOsBDevOpen(1u, BDEV_O_RDWR) == -RED_EINVAL);
}

/* The build cannot know the size of the disk, so the open compares the range with it. */
static void a_volume_that_does_not_fit_the_disk_is_refused(void)
{
    BDEVINFO info;

    if (FIXED != 0u) {
        CHECK(open_disk(FIRST + FIXED, 512u) == 0);
        CHECK(open_disk(FIRST + FIXED - 1u, 512u) == -RED_EINVAL);
        CHECK(RedOsBDevGetGeometry(0u, &info) == -RED_EINVAL);
        refused(0u, 1u);
        /* The range counts sectors of 512 bytes. */
        CHECK(open_disk(DISK_SECTORS, 4096u) == -RED_EINVAL);
        refused(0u, 1u);
    } else {
        CHECK(open_disk(FIRST + 1u, 512u) == 0);
        CHECK(open_disk(FIRST, 512u) == -RED_EINVAL);
        CHECK(open_disk(0u, 512u) == -RED_EINVAL);
        CHECK(open_disk(DISK_SECTORS, 4096u) == 0);
    }
}

static void a_disk_error_is_an_error(void)
{
    ioctl_result = -EIO;
    CHECK(open_disk(DISK_SECTORS, 512u) == -RED_EIO);
    refused(0u, 1u);
    ioctl_result = 0;
    CHECK(open_disk(DISK_SECTORS, 512u) == 0);
    ioctl_result = 1;
    CHECK(RedOsBDevFlush(0u) == -RED_EIO);
    ioctl_result = 0;
    disk_result = -EIO;
    CHECK(transfer(0u, 1u) == -RED_EIO);
    disk_result = 1;
    CHECK(transfer(0u, 1u) == -RED_EIO);
    disk_result = 0;
}

/* Which disks a mount and a format may name. */
static void only_the_disk_of_the_volume_is_accepted(void)
{
#if defined(STAND_IN_ENTRY)
    CHECK(crux_red_bdev_select("SD") == -EINVAL);
    CHECK(RedOsBDevOpen(0u, BDEV_O_RDWR) == -RED_EINVAL);
    CHECK(crux_red_bdev_select("MMC") == 0);
    /* The flash disk refused the layout or the disk at start. */
    stand_in_flash_disk.ready = false;
    CHECK(crux_red_bdev_select("MMC") == -ENODEV);
    CHECK(RedOsBDevOpen(0u, BDEV_O_RDWR) == -RED_EINVAL);
    stand_in_flash_disk.ready = true;
#elif defined(CONFIG_CRUX_FS_RELIANCE_EDGE_OTHER_DISK)
    CHECK(crux_red_bdev_select("MMC") == -EINVAL);
    CHECK(RedOsBDevOpen(0u, BDEV_O_RDWR) == -RED_EINVAL);
    CHECK(crux_red_bdev_select("SD") == 0);
    CHECK(RedOsBDevOpen(0u, BDEV_O_RDWR) == 0);
#else
    CHECK(crux_red_bdev_select("SD") == 0);
    CHECK(crux_red_bdev_select("MMC") == 0);
#endif
}

/* A replaced configuration folder can still give the place of the volume in the volume table. With
 * an entry the adapter adds the start of the partition, so a second offset would move the volume
 * inside the partition: refused before the disk is asked. A volume without an entry may use it. */
static void a_second_offset_is_refused_with_an_entry(void)
{
    const unsigned int before = ioctls;

    gaRedVolConf[0].ullSectorOffset = 1u;
#if defined(STAND_IN_ENTRY)
    CHECK(crux_red_bdev_select(DISK) == -EINVAL);
    CHECK(RedOsBDevOpen(0u, BDEV_O_RDWR) == -RED_EINVAL);
    CHECK(ioctls == before);
    refused(0u, 1u);
#else
    CHECK(crux_red_bdev_select(DISK) == 0);
    CHECK(ioctls == before);
#endif
    gaRedVolConf[0].ullSectorOffset = 0u;
    CHECK(crux_red_bdev_select(DISK) == 0);
}

int main(void)
{
    the_volume_is_a_device_of_its_own();
    a_request_outside_the_volume_never_reaches_the_disk();
    nothing_is_reached_while_the_volume_is_not_open();
    a_volume_that_does_not_fit_the_disk_is_refused();
    a_disk_error_is_an_error();
    disk_sectors = DISK_SECTORS;
    disk_sector_size = 512u;
    only_the_disk_of_the_volume_is_accepted();
    a_second_offset_is_refused_with_an_entry();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
