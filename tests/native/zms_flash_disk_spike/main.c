/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Spike only, not a Crux test: Zephyr ZMS over the flash-disk driver (512-byte write block) on the
 * eMMC model. It was written on a machine without a Zephyr toolchain and has not been built or run.
 * Run it in the Dev Container with:
 *   west build -p -b native_sim tests/native/zms_flash_disk_spike && ./build/zephyr/zephyr.exe
 * It prints the disk writes and flushes per store and the test thread's peak stack use. Nothing
 * here is evidence about an eMMC device.
 */
#include "emmc_sim.h"

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/kvss/zms.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>

#define PART zms_record_partition
#define RECORD_ID 1u  /* 20 bytes: stored outside the entry, data block then entry */
#define COUNTER_ID 2u /* 4 bytes: stored inside the entry, one block */
#define STORES 200u   /* enough to turn every sector many times */

static struct zms_fs fs;

static int mount(void)
{
    struct flash_pages_info info;

    memset(&fs, 0, sizeof(fs));
    fs.flash_device = PARTITION_DEVICE(PART);
    fs.offset = PARTITION_OFFSET(PART);
    if (flash_get_page_info_by_offs(fs.flash_device, fs.offset, &info) != 0) {
        return -EIO;
    }
    fs.sector_size = (uint32_t)info.size;
    fs.sector_count = (uint32_t)(PARTITION_SIZE(PART) / info.size);
    return zms_mount(&fs);
}

static void *setup(void)
{
    zassert_true(device_is_ready(PARTITION_DEVICE(PART)));
    return NULL;
}

ZTEST(zms_spike, test_mount_over_512_byte_write_block)
{
    zassert_ok(mount());
    zassert_equal(fs.ate_size, 512u, "an entry takes one write block");
    zassert_equal(fs.sector_size, 4096u);
    zassert_equal(fs.sector_count, 4u);
    TC_PRINT("free space %d bytes, active sector free %d bytes\n", (int)zms_calc_free_space(&fs),
             (int)zms_active_sector_free_space(&fs));
}

ZTEST(zms_spike, test_record_and_counter_survive_gc_and_remount)
{
    uint8_t record[20];
    uint8_t back[20];
    uint32_t counter = 0;
    uint32_t got = 0;
    struct emmc_sim_stats before;
    struct emmc_sim_stats after;

    zassert_ok(mount());
    zassert_ok(zms_clear(&fs));
    zassert_ok(mount());

    for (uint32_t i = 1; i <= STORES; i++) {
        memset(record, (int)(i & 0xffu), sizeof(record));
        emmc_sim_reset_stats();
        emmc_sim_get_stats(&before);
        zassert_equal(zms_write(&fs, RECORD_ID, record, sizeof(record)), sizeof(record));
        emmc_sim_get_stats(&after);
        if (i <= 8u) {
            TC_PRINT("record store %u: %u writes, %u flushes\n", i, after.writes - before.writes,
                     after.flush_commands - before.flush_commands);
        }
        counter = i;
        zassert_equal(zms_write(&fs, COUNTER_ID, &counter, sizeof(counter)), sizeof(counter));
        zassert_equal(zms_read(&fs, RECORD_ID, back, sizeof(back)), sizeof(back));
        zassert_mem_equal(back, record, sizeof(record));
    }

    zassert_ok(mount(), "remount, as after a reset");
    zassert_equal(zms_read(&fs, RECORD_ID, back, sizeof(back)), sizeof(back));
    zassert_mem_equal(back, record, sizeof(record));
    zassert_equal(zms_read(&fs, COUNTER_ID, &got, sizeof(got)), sizeof(got));
    zassert_equal(got, STORES);
    uint32_t cycles = 0;
    zassert_ok(zms_get_num_cycles(&fs, &cycles));
    TC_PRINT("sector cycles after %u record and %u counter stores: %u\n", STORES, STORES, cycles);
}

/* The test thread's peak stack, which includes ZMS's buffers of CONFIG_ZMS_CUSTOM_BLOCK_SIZE. */
static void report_stack(void *fixture)
{
    size_t unused = 0;

    ARG_UNUSED(fixture);
    if (k_thread_stack_space_get(k_current_get(), &unused) == 0) {
        TC_PRINT("test thread stack: %u of %u bytes used\n",
                 (unsigned int)(CONFIG_ZTEST_STACK_SIZE - unused),
                 (unsigned int)CONFIG_ZTEST_STACK_SIZE);
    }
}

ZTEST_SUITE(zms_spike, NULL, setup, NULL, report_stack, NULL);
