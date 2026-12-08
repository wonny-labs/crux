/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The update agent's ZMS record provider through the record port (src/update_agent_port.h), on
 * the flash-disk driver over the eMMC model: a 512-byte write block and an erase that the driver
 * carries out by writing the erased value (explicit erase). The record_port suite covers the store
 * contract, sector turns and remounts, a record that does not decode, and a partition that ZMS
 * cannot mount; configuration ramlike covers a medium without explicit erase.
 *
 * The record_replay suite skips itself unless --record-replay is given. run_record_replay.py gives
 * it with -test=record_replay::*, so that the record_port suite does not run:
 *   --record-replay=record  prepare the partition (trace mark 1), then run REPLAY_OPS operations
 *                           in the order of an attempt (store, store with requested set, clear),
 *                           with trace mark op+1 after operation op (use with --emmc-image and
 *                           --emmc-trace). A store records the operation number as the build.
 *   --record-replay=check   load from the medium given with --emmc-image, then store a recovery
 *                           record and load it again after a simulated reset; print one line
 * Software evidence only: results are about the simulator, not about an eMMC device.
 */
#include "emmc_sim.h"
#include "image_state_port.h"
#include "update_agent_port.h"
#include "update_agent_record_codec.h"
#include "update_agent_zephyr.h"

#include <cmdline.h>
#include <posix_native_task.h>

#include <stdio.h>
#include <string.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kvss/zms.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>

#define RAMLIKE IS_ENABLED(CONFIG_FLASH_SIMULATOR_RAMLIKE)
#define RECORD_ID 1u /* the provider's one ZMS id (update_agent_zms.c) */
#define BLOCK 512u
#define STORES 64u
#define REPLAY_OPS 18u
#define RECOVERY_BUILD 0xABCDu

/* ---- what a composition of the agent's library supplies; the agent is never started ---- */

bool crux_image_port_shared_data_get(crux_image_port_shared_data_t *out)
{
    (void)out;
    return false;
}

bool crux_update_zephyr_public_key(const uint8_t **key, size_t *length)
{
    *key = NULL;
    *length = 0;
    return false;
}

void crux_update_port_progress(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)phase;
    (void)done;
    (void)total;
}

/* ---- helpers ---- */

static crux_image_attempt_t attempt(uint32_t build, bool requested)
{
    return (crux_image_attempt_t){1, {1, 0, 0, build}, requested};
}

static bool same(const crux_image_attempt_t *a, const crux_image_attempt_t *b)
{
    return a->slot == b->slot && a->requested == b->requested &&
           crux_image_version_compare(&a->version, &b->version) == 0 &&
           a->version.build == b->version.build;
}

/* A reset: the provider forgets its mount and sequence number, then loads. */
static bool reload(bool *present, crux_image_attempt_t *loaded)
{
    crux_update_zephyr_record_reset();
    *present = false;
    return crux_update_port_record_load(present, loaded);
}

static void expect_record(const crux_image_attempt_t *expected, const char *when)
{
    bool present = false;
    crux_image_attempt_t loaded = {0};
    zassert_true(reload(&present, &loaded), "%s: load failed", when);
    zassert_true(present, "%s: no record", when);
    zassert_true(same(&loaded, expected), "%s: build %u, expected %u", when, loaded.version.build,
                 expected->version.build);
}

static void expect_none(const char *when)
{
    bool present = true;
    crux_image_attempt_t loaded = {0};
    zassert_true(reload(&present, &loaded), "%s: load failed", when);
    zassert_false(present, "%s: a record is present", when);
}

static void expect_lost(const char *when)
{
    bool present = false;
    crux_image_attempt_t loaded = {0};
    zassert_false(reload(&present, &loaded), "%s: load did not fail", when);
}

static const struct flash_area *partition(void)
{
    const struct flash_area *fa = NULL;
    zassert_ok(flash_area_open(PARTITION_ID(crux_update_record_partition), &fa), "no partition");
    return fa;
}

/* The partition as the driver erases it: every byte the erased value. */
static void erase_partition(void)
{
    const struct flash_area *fa = partition();
    zassert_ok(flash_area_erase(fa, 0, fa->fa_size), "erase failed");
    flash_area_close(fa);
    crux_update_zephyr_record_reset();
}

/* Writes raw bytes under the provider's ZMS id, through a mount of its own. */
static void record_write_raw(const uint8_t *bytes, size_t length)
{
    const struct flash_area *fa = partition();
    const struct device *dev = flash_area_get_device(fa);
    struct flash_pages_info info;
    zassert_ok(flash_get_page_info_by_offs(dev, fa->fa_off, &info), "no page layout");
    static struct zms_fs fs;
    memset(&fs, 0, sizeof(fs));
    fs.flash_device = dev;
    fs.offset = fa->fa_off;
    fs.sector_size = (uint32_t)info.size;
    fs.sector_count = (uint32_t)(fa->fa_size / info.size);
    flash_area_close(fa);
    zassert_ok(zms_mount(&fs), "mount failed");
    zassert_equal(zms_write(&fs, RECORD_ID, bytes, length), (ssize_t)length, "raw write failed");
}

/* ---- record_port: the store contract on the eMMC model ---- */

/* Every case starts on an erased partition; configuration ramlike skips them. */
static bool fresh(void)
{
    if (RAMLIKE) {
        return false;
    }
    erase_partition();
    return true;
}

#define FRESH_OR_SKIP()                                                                            \
    do {                                                                                           \
        if (!fresh()) {                                                                            \
            ztest_test_skip();                                                                     \
        }                                                                                          \
    } while (0)

ZTEST_SUITE(record_port, NULL, NULL, NULL, NULL, NULL);

/* An erased partition holds no record; a store is loaded after a reset; a clear removes it. */
ZTEST(record_port, test_store_load_and_clear)
{
    FRESH_OR_SKIP();
    const crux_image_attempt_t first = attempt(7, false);
    const crux_image_attempt_t second = attempt(7, true);

    expect_none("erased partition");
    zassert_true(crux_update_port_record_store(&first), "first store failed");
    expect_record(&first, "after the first store");
    zassert_true(crux_update_port_record_store(&second), "second store failed");
    expect_record(&second, "after the second store");
    zassert_true(crux_update_port_record_clear(), "clear failed");
    expect_none("after the clear");
    zassert_true(crux_update_port_record_clear(), "a second clear failed");
    expect_none("after a second clear");
}

/*
 * With one 512-byte entry per write block, almost every store closes a 4 KiB sector and collects
 * garbage, so many stores turn every sector of the partition several times.
 */
ZTEST(record_port, test_stores_across_sector_turns_and_remounts)
{
    FRESH_OR_SKIP();
    for (uint32_t i = 1; i <= STORES; i++) {
        const crux_image_attempt_t a = attempt(i, (i % 2u) == 0u);
        zassert_true(crux_update_port_record_store(&a), "store %u failed", i);
        if (i % 8u == 0u) {
            expect_record(&a, "after a remount");
        }
    }
    const crux_image_attempt_t last = attempt(STORES, true);
    expect_record(&last, "after the last store");
}

/*
 * Row U2 rule 4 and TR5: a record that ZMS returns but that does not decode, here a stored record
 * with one CRC byte changed, is unreadable rather than absent; the next store replaces it.
 */
ZTEST(record_port, test_a_record_that_does_not_decode_is_lost_until_the_next_store)
{
    FRESH_OR_SKIP();
    const crux_image_attempt_t a = attempt(7, true);
    uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE];
    update_record_encode(&a, 1u, bytes);
    bytes[UPDATE_RECORD_ENCODED_SIZE - 1u] ^= 0x01u;
    record_write_raw(bytes, sizeof(bytes));
    expect_lost("a corrupt record");

    const crux_image_attempt_t next = attempt(8, false);
    zassert_true(crux_update_port_record_store(&next), "store after a lost record failed");
    expect_record(&next, "after the store");
}

/*
 * A partition that ZMS cannot mount is lost (fail closed: the agent starts with record_lost), and
 * the next store formats it and stores. The damage is the one the power-cut replay found under a
 * torn 512-byte write: blocks between the stored data and the entries that are neither erased nor
 * valid entries. After one store into an erased partition, sector 0 is the only sector in use;
 * every erased block of it is overwritten with 0x5A, which no valid entry can be (its cycle count
 * byte would be 0x5A), so zms_mount() returns -ESPIPE.
 */
ZTEST(record_port, test_an_unmountable_partition_is_lost_until_the_next_store)
{
    FRESH_OR_SKIP();
    const crux_image_attempt_t a = attempt(7, false);
    zassert_true(crux_update_port_record_store(&a), "store failed");

    const struct flash_area *fa = partition();
    static uint8_t block[BLOCK];
    struct flash_pages_info info;
    zassert_ok(flash_get_page_info_by_offs(flash_area_get_device(fa), fa->fa_off, &info));
    unsigned filled = 0;
    for (uint32_t offset = 0; offset < info.size; offset += BLOCK) {
        zassert_ok(flash_area_read(fa, offset, block, BLOCK), "read failed");
        bool erased = true;
        for (size_t i = 0; i < BLOCK; i++) {
            erased = erased && block[i] == 0xFFu;
        }
        if (erased) {
            memset(block, 0x5A, BLOCK);
            zassert_ok(flash_area_write(fa, offset, block, BLOCK), "write failed");
            filled++;
        }
    }
    flash_area_close(fa);
    zassert_true(filled > 0, "no erased block in sector 0");
    expect_lost("an unmountable partition");

    const crux_image_attempt_t next = attempt(8, true);
    zassert_true(crux_update_port_record_store(&next), "store after an unmountable partition");
    expect_record(&next, "after the store");
}

static bool all_erased(const uint8_t *bytes, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        if (bytes[i] != 0xFFu) {
            return false;
        }
    }
    return true;
}

/*
 * A cut after garbage collection wrote its done entry and before the erase of the collected
 * sector landed (the power-cut replay found it under every device model). ZMS's mount finds the
 * done entry, erases that sector and continues; a store after that mount must be loaded after a
 * reset. The case runs stores until one collects a sector that was in use, then writes that
 * sector's previous bytes back, as if its erase had not landed. With one 512-byte entry per write
 * block, the last two blocks of a sector hold ZMS's close and empty entries.
 */
ZTEST(record_port, test_a_store_after_a_mount_that_finishes_an_interrupted_erase_is_loaded)
{
    FRESH_OR_SKIP();
    const struct flash_area *fa = partition();
    struct flash_pages_info info;
    zassert_ok(flash_get_page_info_by_offs(flash_area_get_device(fa), fa->fa_off, &info));
    static uint8_t before[0x4000];
    static uint8_t sector[0x4000];
    zassert_true(fa->fa_size <= sizeof(before) && info.size <= sizeof(sector), "buffers too small");
    const size_t close_block = info.size - 2u * BLOCK;

    uint32_t i = 0;
    off_t collected = -1;
    while (collected < 0 && i < STORES) {
        i++;
        zassert_ok(flash_area_read(fa, 0, before, fa->fa_size), "read failed");
        const crux_image_attempt_t a = attempt(i, false);
        zassert_true(crux_update_port_record_store(&a), "store %u failed", i);
        for (off_t s = 0; s < (off_t)fa->fa_size && collected < 0; s += (off_t)info.size) {
            zassert_ok(flash_area_read(fa, s, sector, info.size), "read failed");
            if (!all_erased(&before[s + close_block], BLOCK) &&
                all_erased(sector, info.size - BLOCK) &&
                !all_erased(&sector[info.size - BLOCK], BLOCK)) {
                collected = s;
            }
        }
    }
    zassert_true(collected >= 0, "no store collected a sector that was in use");
    zassert_ok(flash_area_erase(fa, collected, info.size), "erase failed");
    zassert_ok(flash_area_write(fa, collected, &before[collected], info.size), "write failed");
    flash_area_close(fa);

    const crux_image_attempt_t stored = attempt(i, false);
    expect_record(&stored, "after a mount that finishes an interrupted erase");
    const crux_image_attempt_t next = attempt(i + 1u, true);
    zassert_true(crux_update_port_record_store(&next), "store after that mount failed");
    expect_record(&next, "a store after that mount");
}

/* ---- ramlike: the provider refuses a medium without explicit erase ---- */

ZTEST(record_ramlike, test_a_medium_without_explicit_erase_is_refused)
{
    if (!RAMLIKE) {
        ztest_test_skip();
    }
    const struct flash_area *fa = partition();
    const struct flash_parameters *params = flash_get_parameters(flash_area_get_device(fa));
    flash_area_close(fa);
    zassert_not_null(params, "no flash parameters");
    zassert_equal(flash_params_get_erase_cap(params) & FLASH_ERASE_C_EXPLICIT, 0,
                  "the medium reports explicit erase");

    const crux_image_attempt_t a = attempt(7, false);
    crux_update_zephyr_record_reset();
    expect_lost("a medium without explicit erase");
    zassert_false(crux_update_port_record_store(&a), "a store was accepted");
    zassert_false(crux_update_port_record_clear(), "a clear was accepted");
}

ZTEST_SUITE(record_ramlike, NULL, NULL, NULL, NULL, NULL);

/* ---- record_replay: the workload and the check of run_record_replay.py ---- */

static const char *replay_mode;

static void add_options(void)
{
    static struct args_struct_t options[] = {
        {.option = "record-replay",
         .name = "mode",
         .type = 's',
         .dest = (void *)&replay_mode,
         .descript = "record: the power-cut replay workload; check: load, store, load"},
        ARG_TABLE_ENDMARKER,
    };

    native_add_command_line_opts(options);
}
NATIVE_TASK(add_options, PRE_BOOT_1, 10);

static void replay_record(void)
{
    erase_partition();
    emmc_sim_trace_mark(1u);
    for (uint32_t op = 1; op <= REPLAY_OPS; op++) {
        if (op % 3u == 0u) {
            zassert_true(crux_update_port_record_clear(), "clear %u failed", op);
        } else {
            const crux_image_attempt_t a = attempt(op, op % 3u == 2u);
            zassert_true(crux_update_port_record_store(&a), "store %u failed", op);
        }
        emmc_sim_trace_mark(op + 1u);
    }
    printk("RECORD_REPLAY recorded ops=%u\n", REPLAY_OPS);
}

/* One line, so that run_record_replay.py finds it among the log output. */
static void replay_check(void)
{
    bool present = false;
    crux_image_attempt_t loaded = {0};
    bool load = reload(&present, &loaded);

    const crux_image_attempt_t recovery = attempt(RECOVERY_BUILD, true);
    bool store = crux_update_port_record_store(&recovery);
    bool represent = false;
    crux_image_attempt_t reloaded = {0};
    bool again = reload(&represent, &reloaded);
    bool match = again && represent && same(&reloaded, &recovery);

    printk("RECORD_REPLAY check load=%d present=%d build=%u requested=%d store=%d reload=%d "
           "represent=%d rebuild=%u\n",
           load, load && present, load && present ? loaded.version.build : 0u,
           load && present && loaded.requested, store, again, again && represent,
           match ? reloaded.version.build : 0u);
}

ZTEST(record_replay, test_replay)
{
    if (replay_mode == NULL) {
        ztest_test_skip();
    } else if (strcmp(replay_mode, "record") == 0) {
        replay_record();
    } else if (strcmp(replay_mode, "check") == 0) {
        replay_check();
    } else {
        ztest_test_fail();
    }
}

ZTEST_SUITE(record_replay, NULL, NULL, NULL, NULL, NULL);
