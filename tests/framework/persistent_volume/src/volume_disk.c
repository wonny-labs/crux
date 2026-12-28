/* SPDX-License-Identifier: Apache-2.0 */

#include "volume_disk.h"

#include <stdint.h>
#include <string.h>

#include <emmc_sim.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/ztest.h>

#define STORAGE_NODE DT_NODELABEL(crux_framework_storage)
#define PARTITION DT_PHANDLE(STORAGE_NODE, partition)
#define DISK DEVICE_DT_GET(DT_NODELABEL(mmcflash))
#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))

#define SECTOR 512u
#define PAGE DT_PROP(DT_NODELABEL(mmcflash), erase_block_size)
#define DISK_SIZE (CONFIG_CRUX_EMMC_SIM_SECTORS * SECTOR)
#define VOLUME_START DT_REG_ADDR(PARTITION)
#define VOLUME_END (VOLUME_START + DT_REG_SIZE(PARTITION))

FS_FSTAB_DECLARE_ENTRY(STORAGE_NODE);

static uint8_t page[PAGE];

struct fs_mount_t *volume(void)
{
    return &FS_FSTAB_ENTRY(STORAGE_NODE);
}

void volume_format(void)
{
    zassert_ok(fs_mkfs(volume()->type, (uintptr_t)volume()->storage_dev, volume()->fs_data, 0));
}

void disk_fill_outside_volume(void)
{
    zassert_true(device_is_ready(DISK));
    for (uint32_t offset = 0; offset < DISK_SIZE; offset += PAGE) {
        if (offset >= VOLUME_START && offset < VOLUME_END) {
            continue;
        }
        memset(page, (int)((offset / PAGE + 1u) & 0xffu), sizeof page);
        zassert_ok(flash_write(DISK, (off_t)offset, page, sizeof page));
    }
}

/* FNV-1a over the persistent bytes from start to end. */
static uint32_t digest(uint32_t hash, uint32_t start, uint32_t end)
{
    for (uint32_t offset = start; offset < end; offset += PAGE) {
        zassert_ok(emmc_sim_read_persistent(offset / SECTOR, page, PAGE / SECTOR));
        for (size_t i = 0; i < sizeof page; i++) {
            hash = (hash ^ page[i]) * 16777619u;
        }
    }
    return hash;
}

uint32_t disk_digest_outside_volume(void)
{
    return digest(digest(2166136261u, 0u, VOLUME_START), VOLUME_END, DISK_SIZE);
}

uint32_t disk_digest_volume(void)
{
    return digest(2166136261u, VOLUME_START, VOLUME_END);
}

static uint8_t saved[DT_REG_SIZE(PARTITION)];

void disk_save_volume(void)
{
    zassert_ok(emmc_sim_read_persistent(VOLUME_START / SECTOR, saved, sizeof saved / SECTOR));
}

void disk_restore_volume(void)
{
    zassert_ok(emmc_sim_write_persistent(VOLUME_START / SECTOR, saved, sizeof saved / SECTOR));
}

const char *volume_log(void)
{
    static char text[16384];
    static size_t length;

    log_flush();
    length += uart_emul_get_tx_data(LOG_UART, (uint8_t *)text + length, sizeof text - 1u - length);
    text[length] = '\0';
    return text;
}
