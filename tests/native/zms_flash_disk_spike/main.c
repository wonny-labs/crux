/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Spike only, not a Crux test: Zephyr ZMS over the flash-disk driver (512-byte write block) on the
 * eMMC model. scripts/test-emmc-flash-disk.sh builds it for native_sim/native/64 and runs it:
 * it prints the disk writes and flushes per store and the test thread's peak stack use.
 *
 * The zms_replay suite skips itself unless --zms-replay is given. run_zms_replay.py gives it with
 * -test=zms_replay::*, so that the spike suite does not run:
 *   --zms-replay=record  erase the partition, mount, then store the record and the counter in turn
 *                        REPLAY_STORES times, with trace mark 2i-1 after record store i and mark 2i
 *                        after counter store i (use with --emmc-image and --emmc-trace)
 *   --zms-replay=check   mount the medium given with --emmc-image and print what ZMS reads
 *   --zms-flash=noerase  mount ZMS on a forwarding device that reports no explicit erase, so that
 *                        ZMS uses its cycle counter instead of erasing; the data still goes
 *                        through the flash-disk driver (the default mounts on the driver itself)
 * Nothing here is evidence about an eMMC device.
 */
#include "emmc_sim.h"

#include <cmdline.h>
#include <posix_native_task.h>

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/kvss/zms.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/ztest.h>

#define PART zms_record_partition
#define RECORD_ID 1u  /* 20 bytes: stored outside the entry, data block then entry */
#define COUNTER_ID 2u /* 4 bytes: stored inside the entry, one block */
#define STORES 200u   /* enough to turn every sector many times */

/* The replay workload. Both values carry their own CRC-32 and are longer than 8 bytes, so ZMS
 * stores them outside the entry. run_zms_replay.py decodes the same layouts. */
#define REPLAY_STORES 12u /* turns the four sectors several times */
#define REPLAY_RECORD_SIZE 20u
#define REPLAY_COUNTER_SIZE 12u

static struct zms_fs fs;
static const char *replay_mode;
static const char *replay_flash;

static void add_options(void)
{
    static struct args_struct_t options[] = {
        {.option = "zms-replay",
         .name = "mode",
         .type = 's',
         .dest = (void *)&replay_mode,
         .descript = "record: the power-cut replay workload; check: mount and print the values"},
        {.option = "zms-flash",
         .name = "variant",
         .type = 's',
         .dest = (void *)&replay_flash,
         .descript = "noerase: mount on the device that reports no explicit erase"},
        ARG_TABLE_ENDMARKER,
    };

    native_add_command_line_opts(options);
}
NATIVE_TASK(add_options, PRE_BOOT_1, 10);

/*
 * Spike only: a flash device that forwards every call to the flash-disk driver but reports no
 * explicit erase, as drivers for RRAM and MRAM do. ZMS then writes an empty entry with a new cycle
 * count instead of erasing a sector, and treats an invalid entry, not only 0xFF, as free.
 */
#define BACKEND PARTITION_DEVICE(PART)

static const struct flash_parameters noerase_parameters = {
    .write_block_size = DT_PROP(DT_NODELABEL(mmcflash), write_block_size),
    .caps = {.no_explicit_erase = true},
    .erase_value = 0xff,
};

static int noerase_read(const struct device *dev, off_t offset, void *data, size_t len)
{
    ARG_UNUSED(dev);
    return flash_read(BACKEND, offset, data, len);
}

static int noerase_write(const struct device *dev, off_t offset, const void *data, size_t len)
{
    ARG_UNUSED(dev);
    return flash_write(BACKEND, offset, data, len);
}

static int noerase_erase(const struct device *dev, off_t offset, size_t size)
{
    ARG_UNUSED(dev);
    return flash_erase(BACKEND, offset, size);
}

static const struct flash_parameters *noerase_get_parameters(const struct device *dev)
{
    ARG_UNUSED(dev);
    return &noerase_parameters;
}

static int noerase_get_size(const struct device *dev, uint64_t *size)
{
    ARG_UNUSED(dev);
    return flash_get_size(BACKEND, size);
}

static void noerase_page_layout(const struct device *dev, const struct flash_pages_layout **layout,
                                size_t *layout_size)
{
    ARG_UNUSED(dev);
    ((const struct flash_driver_api *)BACKEND->api)->page_layout(BACKEND, layout, layout_size);
}

static DEVICE_API(flash, noerase_api) = {
    .read = noerase_read,
    .write = noerase_write,
    .erase = noerase_erase,
    .get_parameters = noerase_get_parameters,
    .get_size = noerase_get_size,
    .page_layout = noerase_page_layout,
};

DEVICE_DEFINE(zms_noerase, "zms_noerase", NULL, NULL, NULL, NULL, POST_KERNEL,
              CONFIG_APPLICATION_INIT_PRIORITY, &noerase_api);

static int mount(void)
{
    struct flash_pages_info info;
    bool noerase = replay_flash != NULL && strcmp(replay_flash, "noerase") == 0;

    memset(&fs, 0, sizeof(fs));
    fs.flash_device = noerase ? DEVICE_GET(zms_noerase) : PARTITION_DEVICE(PART);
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
        zassert_equal(zms_write(&fs, RECORD_ID, record, sizeof(record)), (ssize_t)sizeof(record));
        emmc_sim_get_stats(&after);
        if (i <= 8u) {
            TC_PRINT("record store %u: %u writes, %u flushes\n", i, after.writes - before.writes,
                     after.flush_commands - before.flush_commands);
        }
        counter = i;
        zassert_equal(zms_write(&fs, COUNTER_ID, &counter, sizeof(counter)),
                      (ssize_t)sizeof(counter));
        zassert_equal(zms_read(&fs, RECORD_ID, back, sizeof(back)), (ssize_t)sizeof(back));
        zassert_mem_equal(back, record, sizeof(record));
    }

    zassert_ok(mount(), "remount, as after a reset");
    zassert_equal(zms_read(&fs, RECORD_ID, back, sizeof(back)), (ssize_t)sizeof(back));
    zassert_mem_equal(back, record, sizeof(record));
    zassert_equal(zms_read(&fs, COUNTER_ID, &got, sizeof(got)), (ssize_t)sizeof(got));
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

/* Sequence, 12 fill bytes, CRC-32 of the first 16 bytes. */
static void encode_record(uint32_t seq, uint8_t out[REPLAY_RECORD_SIZE])
{
    sys_put_le32(seq, out);
    memset(&out[4], (int)(seq & 0xffu), 12);
    sys_put_le32(crc32_ieee(out, 16), &out[16]);
}

/* Value, its inverse, CRC-32 of the first 8 bytes. */
static void encode_counter(uint32_t value, uint8_t out[REPLAY_COUNTER_SIZE])
{
    sys_put_le32(value, out);
    sys_put_le32(~value, &out[4]);
    sys_put_le32(crc32_ieee(out, 8), &out[8]);
}

static void replay_record(void)
{
    uint8_t record[REPLAY_RECORD_SIZE];
    uint8_t counter[REPLAY_COUNTER_SIZE];

    zassert_ok(flash_erase(PARTITION_DEVICE(PART), PARTITION_OFFSET(PART), PARTITION_SIZE(PART)));
    zassert_ok(mount());
    for (uint32_t i = 1; i <= REPLAY_STORES; i++) {
        encode_record(i, record);
        zassert_equal(zms_write(&fs, RECORD_ID, record, sizeof(record)), (ssize_t)sizeof(record));
        emmc_sim_trace_mark(2u * i - 1u);
        encode_counter(i, counter);
        zassert_equal(zms_write(&fs, COUNTER_ID, counter, sizeof(counter)),
                      (ssize_t)sizeof(counter));
        emmc_sim_trace_mark(2u * i);
    }
    printk("ZMS_REPLAY recorded stores=%u\n", REPLAY_STORES);
}

static void to_hex(char *out, const uint8_t *data, ssize_t length)
{
    out[0] = '\0';
    for (ssize_t i = 0; i < length; i++) {
        (void)snprintf(&out[2 * i], 3, "%02x", data[i]);
    }
}

/* One line, so that run_zms_replay.py finds it among the log output. */
static void replay_check(void)
{
    uint8_t record[REPLAY_RECORD_SIZE] = {0};
    uint8_t counter[REPLAY_COUNTER_SIZE] = {0};
    char record_hex[2 * REPLAY_RECORD_SIZE + 1] = "";
    char counter_hex[2 * REPLAY_COUNTER_SIZE + 1] = "";
    ssize_t record_rc = 0;
    ssize_t counter_rc = 0;
    int rc = mount();

    if (rc == 0) {
        record_rc = zms_read(&fs, RECORD_ID, record, sizeof(record));
        counter_rc = zms_read(&fs, COUNTER_ID, counter, sizeof(counter));
        to_hex(record_hex, record, record_rc);
        to_hex(counter_hex, counter, counter_rc);
    }
    printk("ZMS_REPLAY check mount=%d record=%d:%s counter=%d:%s\n", rc, (int)record_rc, record_hex,
           (int)counter_rc, counter_hex);
}

ZTEST(zms_replay, test_replay)
{
    if (replay_flash != NULL && strcmp(replay_flash, "noerase") != 0) {
        ztest_test_fail();
    } else if (replay_mode == NULL) {
        ztest_test_skip();
    } else if (strcmp(replay_mode, "record") == 0) {
        replay_record();
    } else if (strcmp(replay_mode, "check") == 0) {
        replay_check();
    } else {
        ztest_test_fail();
    }
}

ZTEST_SUITE(zms_replay, NULL, setup, NULL, NULL, NULL);
