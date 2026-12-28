/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Block device service on a Zephyr disk_access disk. The composition has initialised the disk
 * before it mounts or formats, so opening the device does not initialise it again.
 *
 * The file system sees the volume as a whole device: its sector 0 is the first sector of the
 * volume, and the device ends where the volume ends. This file adds the offset and refuses a
 * transfer that leaves the volume, so no configuration of the file system can reach what lies
 * beside it, such as the image slots.
 */
#include "fs_reliance_edge_priv.h"

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/sys/util.h>

#include <redfs.h>
#include <redvolume.h>

#define CRUX_RED_FIRST_SECTOR CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET
/* 0: up to the end of the disk, which only a volume without an entry may be. */
#define CRUX_RED_SECTORS CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT
/* The unit of a fixed range. */
#define CRUX_RED_FIXED_SECTOR_SIZE 512U

/* Set while no volume is mounted, and read by the services below during file system calls. The
 * sector count is 0 while the volume is not open, which refuses every transfer. */
static const char *crux_red_disk;
static uint32_t crux_red_sectors;

/* With a crux,fstab,reliance-edge entry the volume is on the disk of the crux,flash-disk device
 * that holds its partition, and that device has to have accepted its layout at start. The volume
 * table of the file system (redconf.c) must leave the offset at 0: this file adds the start of the
 * partition, and a second offset would move the volume inside the partition. */
static int crux_red_disk_check(const char *disk_name)
{
#if DT_HAS_COMPAT_STATUS_OKAY(crux_fstab_reliance_edge)
#define CRUX_RED_FLASH_DISK                                                                        \
    DT_GPARENT(DT_PHANDLE(DT_COMPAT_GET_ANY_STATUS_OKAY(crux_fstab_reliance_edge), partition))
    BUILD_ASSERT(CRUX_RED_SECTORS != 0, "the partition of the Reliance Edge volume is empty");
    if (strcmp(disk_name, DT_PROP(CRUX_RED_FLASH_DISK, disk_name)) != 0) {
        return -EINVAL;
    }
    if (gaRedVolConf[0].ullSectorOffset != 0U) {
        return -EINVAL;
    }
    if (!device_is_ready(DEVICE_DT_GET(CRUX_RED_FLASH_DISK))) {
        return -ENODEV;
    }
#elif defined(CONFIG_CRUX_FS_RELIANCE_EDGE_OTHER_DISK)
/* The image states that its volume is on another disk than the image slots. */
#define CRUX_RED_REFUSE_DISK_OF(node)                                                              \
    if (strcmp(disk_name, DT_PROP(node, disk_name)) == 0) {                                        \
        return -EINVAL;                                                                            \
    }
    DT_FOREACH_STATUS_OKAY(crux_flash_disk, CRUX_RED_REFUSE_DISK_OF)
#else
    ARG_UNUSED(disk_name);
#endif
    return 0;
}

int crux_red_bdev_select(const char *disk_name)
{
    int rc = crux_red_disk_check(disk_name);

    crux_red_sectors = 0U;
    crux_red_disk = (rc == 0) ? disk_name : NULL;
    return rc;
}

/* The volume as a device, from the disk as it is now: a range that does not fit the disk is
 * refused. */
static REDSTATUS crux_red_volume(uint8_t bVolNum, uint32_t *sector_size, uint32_t *sectors)
{
    uint32_t disk_sectors = 0;

    if (bVolNum != 0U || crux_red_disk == NULL) {
        return -RED_EINVAL;
    }
    if (disk_access_ioctl(crux_red_disk, DISK_IOCTL_GET_SECTOR_SIZE, sector_size) != 0 ||
        disk_access_ioctl(crux_red_disk, DISK_IOCTL_GET_SECTOR_COUNT, &disk_sectors) != 0) {
        return -RED_EIO;
    }
    if (disk_sectors <= CRUX_RED_FIRST_SECTOR) {
        return -RED_EINVAL;
    }
    *sectors = disk_sectors - CRUX_RED_FIRST_SECTOR;
#if CRUX_RED_SECTORS != 0
    if (*sector_size != CRUX_RED_FIXED_SECTOR_SIZE || *sectors < CRUX_RED_SECTORS) {
        return -RED_EINVAL;
    }
    *sectors = CRUX_RED_SECTORS;
#endif
    return 0;
}

/* The volume ends on the disk, whose sectors disk_access counts in 32 bits, so a transfer inside
 * the volume stays in 32 bits with the offset added. */
static bool crux_red_inside(uint8_t bVolNum, uint64_t ullSectorStart, uint32_t ulSectorCount)
{
    return bVolNum == 0U && ullSectorStart < crux_red_sectors &&
           ulSectorCount <= crux_red_sectors - ullSectorStart;
}

REDSTATUS RedOsBDevConfig(uint8_t bVolNum, REDBDEVCTX context)
{
    ARG_UNUSED(bVolNum);
    ARG_UNUSED(context);
    return 0;
}

REDSTATUS RedOsBDevOpen(uint8_t bVolNum, BDEVOPENMODE mode)
{
    uint32_t sector_size;
    uint32_t sectors;

    ARG_UNUSED(mode);
    crux_red_sectors = 0U;
    REDSTATUS status = crux_red_volume(bVolNum, &sector_size, &sectors);
    if (status == 0) {
        crux_red_sectors = sectors;
    }
    return status;
}

REDSTATUS RedOsBDevClose(uint8_t bVolNum)
{
    ARG_UNUSED(bVolNum);
    crux_red_sectors = 0U;
    return 0;
}

REDSTATUS RedOsBDevGetGeometry(uint8_t bVolNum, BDEVINFO *pInfo)
{
    uint32_t sector_size;
    uint32_t sectors;
    REDSTATUS status = crux_red_volume(bVolNum, &sector_size, &sectors);

    if (status == 0) {
        pInfo->ulSectorSize = sector_size;
        pInfo->ullSectorCount = sectors;
    }
    return status;
}

REDSTATUS RedOsBDevRead(uint8_t bVolNum, uint64_t ullSectorStart, uint32_t ulSectorCount,
                        void *pBuffer)
{
    if (!crux_red_inside(bVolNum, ullSectorStart, ulSectorCount)) {
        return -RED_EINVAL;
    }
    /* The SD stack can return a positive value after a failed transfer, so only 0 is success. */
    if (disk_access_read(crux_red_disk, pBuffer, CRUX_RED_FIRST_SECTOR + (uint32_t)ullSectorStart,
                         ulSectorCount) != 0) {
        return -RED_EIO;
    }
    return 0;
}

REDSTATUS RedOsBDevWrite(uint8_t bVolNum, uint64_t ullSectorStart, uint32_t ulSectorCount,
                         const void *pBuffer)
{
    if (!crux_red_inside(bVolNum, ullSectorStart, ulSectorCount)) {
        return -RED_EINVAL;
    }
    if (disk_access_write(crux_red_disk, pBuffer, CRUX_RED_FIRST_SECTOR + (uint32_t)ullSectorStart,
                          ulSectorCount) != 0) {
        return -RED_EIO;
    }
    return 0;
}

REDSTATUS RedOsBDevFlush(uint8_t bVolNum)
{
    if (bVolNum != 0U || crux_red_disk == NULL) {
        return -RED_EINVAL;
    }
    return (disk_access_ioctl(crux_red_disk, DISK_IOCTL_CTRL_SYNC, NULL) != 0) ? -RED_EIO : 0;
}
