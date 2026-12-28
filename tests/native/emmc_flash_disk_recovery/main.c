/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The flash-disk driver that refuses erase, with the exception for a serial recovery session, on
 * the eMMC simulator. The test takes the part of MCUboot: it reports the statuses, then erases and
 * writes slot 0 in the order of the first block of an upload (bs_upload() in boot_serial.c). It is
 * one case, because nothing closes the erase again before the process ends.
 */
#include "emmc_sim.h"

#include <bootutil/mcuboot_status.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>

#define DISK "MMC"
#define SECTOR 512U
#define PAGE 4096U
/* Slots 0 and 1 of the overlay, one after the other from the start of the disk. */
#define SLOT_SIZE 0x8000U

static uint8_t before_image[2U * SLOT_SIZE] __aligned(32);
static uint8_t on_medium[2U * SLOT_SIZE] __aligned(32);
static uint8_t block[SECTOR] __aligned(32);

static void read_medium(void)
{
    zassert_equal(emmc_sim_read_persistent(0, on_medium, sizeof(on_medium) / SECTOR), 0);
}

static void check_refused(const struct flash_area *slot)
{
    struct emmc_sim_stats stats;

    emmc_sim_reset_stats();
    zassert_equal(flash_area_erase(slot, 0, SLOT_SIZE), -ENOTSUP);
    zassert_equal(flash_area_erase(slot, SLOT_SIZE - PAGE, PAGE), -ENOTSUP);
    emmc_sim_get_stats(&stats);
    zassert_equal(stats.writes, 0, "no command is issued for a refused erase");
}

ZTEST(emmc_flash_disk_recovery, test_only_a_recovery_session_erases)
{
    const struct flash_area *slot;

    for (size_t i = 0; i < sizeof(before_image); i++) {
        before_image[i] = (uint8_t)(i * 7U + i / SECTOR);
    }
    zassert_equal(disk_access_write(DISK, before_image, 0, sizeof(before_image) / SECTOR), 0);
    zassert_equal(disk_access_ioctl(DISK, DISK_IOCTL_CTRL_SYNC, NULL), 0);
    zassert_equal(flash_area_open(PARTITION_ID(emmc_slot0), &slot), 0);

    /* No status, then every status but the one of a session. */
    check_refused(slot);
    for (int status = 0; status <= MCUBOOT_STATUS_SERIAL_DFU_ENTERED + 1; status++) {
        if (status != MCUBOOT_STATUS_SERIAL_DFU_ENTERED) {
            mcuboot_status_change((mcuboot_status_type_t)status);
            check_refused(slot);
        }
    }
    read_medium();
    zassert_mem_equal(on_medium, before_image, sizeof(before_image));

    /* The session: erase the page with the trailer, then the first page, then write a block. */
    mcuboot_status_change(MCUBOOT_STATUS_SERIAL_DFU_ENTERED);
    zassert_equal(flash_area_erase(slot, SLOT_SIZE - PAGE, PAGE), 0);
    zassert_equal(flash_area_erase(slot, 0, PAGE), 0);
    memset(block, 0xA5, sizeof(block));
    zassert_equal(flash_area_write(slot, 0, block, sizeof(block)), 0);

    memset(before_image, 0xFF, PAGE);
    memset(before_image, 0xA5, sizeof(block));
    memset(&before_image[SLOT_SIZE - PAGE], 0xFF, PAGE);
    read_medium();
    zassert_mem_equal(on_medium, before_image, sizeof(before_image),
                      "the two pages changed, the rest of slot 0 and all of slot 1 did not");
    zassert_equal(flash_area_erase(slot, SECTOR, PAGE), -EINVAL, "the range is still checked");
    flash_area_close(slot);
}

ZTEST_SUITE(emmc_flash_disk_recovery, NULL, NULL, NULL, NULL, NULL);
