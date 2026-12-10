/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The update agent's ZMS record provider through the record port (src/update_agent_port.h), on
 * the flash-disk driver over the eMMC model: a 512-byte write block and an erase that the driver
 * carries out by writing the erased value (explicit erase). The record_port suite covers the store
 * contract, sector turns and remounts, a record that does not decode, a partition that ZMS cannot
 * mount, and a clear that leaves the record; configuration ramlike covers a medium without explicit
 * erase, and configuration twopage a partition of two erase pages.
 *
 * The record_replay suite skips itself unless --record-replay is given. run_record_replay.py gives
 * it with -test=record_replay::*, so that the record_port suite does not run:
 *   --record-replay=record  prepare the partition (trace mark 1), then run REPLAY_OPS operations
 *                           in the order of an attempt (store, store with requested set, clear),
 *                           with trace mark op+1 after operation op (use with --emmc-image and
 *                           --emmc-trace). A store records the operation number as the build.
 *                           The last line names the kind of each operation (replay_op()).
 *   --record-replay=record-clear  the same for stores, damage that leaves ZMS unmountable, and a
 *                           store that must clear the partition first.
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

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kvss/zms.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>

#define RAMLIKE IS_ENABLED(CONFIG_FLASH_SIMULATOR_RAMLIKE)
/* Configuration twopage: the partition on the eMMC model holds two 4 KiB erase pages. */
#define TWO_PAGES                                                                                  \
    (!RAMLIKE && DT_REG_SIZE(DT_NODELABEL(crux_update_record_partition)) == 2u * 4096u)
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

bool crux_update_zephyr_standby_public_key(const uint8_t **key, size_t *length)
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

/*
 * Faults through GNU ld's --wrap (CMakeLists.txt): a delete that fails, and an erase of the ZMS
 * sectors (offset 0) that returns success and leaves the data, as a faulty device can. Off unless a
 * case sets them; the record_port suite turns them off after every case.
 */
static bool delete_fails;
static bool erase_keeps_zms_sectors;

int __real_zms_delete(struct zms_fs *fs, uint32_t id);
int __wrap_zms_delete(struct zms_fs *fs, uint32_t id)
{
    return delete_fails ? -EIO : __real_zms_delete(fs, id);
}

int __real_flash_area_erase(const struct flash_area *fa, off_t off, size_t len);
int __wrap_flash_area_erase(const struct flash_area *fa, off_t off, size_t len)
{
    return erase_keeps_zms_sectors && off == 0 ? 0 : __real_flash_area_erase(fa, off, len);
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

/* Writes raw bytes under the provider's ZMS id, through a mount of its own on the provider's ZMS
 * sectors: every erase page but the last, which holds the provider's clear marker. */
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
    fs.sector_count = (uint32_t)(fa->fa_size / info.size) - 1u;
    flash_area_close(fa);
    zassert_ok(zms_mount(&fs), "mount failed");
    zassert_equal(zms_write(&fs, RECORD_ID, bytes, length), (ssize_t)length, "raw write failed");
}

/*
 * Overwrites every erased 512-byte block of `count` erase pages from page `first` with 0x5A, which
 * no valid ZMS entry can be (its cycle count byte would be 0x5A). ZMS expects erased space after
 * the last entry of the sector that it writes, so zms_mount() fails (-ESPIPE) when that sector is
 * among them: the damage that the power-cut replay found under a torn 512-byte write. Returns the
 * number of blocks overwritten.
 */
static unsigned fill_erased_blocks(uint32_t first, uint32_t count)
{
    const struct flash_area *fa = partition();
    struct flash_pages_info info;
    zassert_ok(flash_get_page_info_by_offs(flash_area_get_device(fa), fa->fa_off, &info));
    static uint8_t block[BLOCK];
    unsigned filled = 0;
    for (off_t offset = (off_t)(first * info.size); offset < (off_t)((first + count) * info.size);
         offset += BLOCK) {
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
    return filled;
}

/* The number of erase pages of the partition. */
static uint32_t partition_pages(void)
{
    const struct flash_area *fa = partition();
    struct flash_pages_info info;
    zassert_ok(flash_get_page_info_by_offs(flash_area_get_device(fa), fa->fa_off, &info));
    uint32_t pages = (uint32_t)(fa->fa_size / info.size);
    flash_area_close(fa);
    return pages;
}

/* ---- record_port: the store contract on the eMMC model ---- */

/* Every case starts on an erased partition; configurations ramlike and twopage skip them. */
static bool fresh(void)
{
    if (RAMLIKE || TWO_PAGES) {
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

static void faults_off(void *fixture)
{
    (void)fixture;
    delete_fails = false;
    erase_keeps_zms_sectors = false;
}

ZTEST_SUITE(record_port, NULL, NULL, NULL, faults_off, NULL);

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
 * A stored length other than the record's encoded size is unreadable: zms_read() returns at most
 * the buffer's length (zms.c at Zephyr 41d10b59), so a longer entry whose first bytes decode would
 * otherwise load. The next store replaces it.
 */
ZTEST(record_port, test_a_stored_length_other_than_the_record_size_is_lost_until_the_next_store)
{
    FRESH_OR_SKIP();
    const crux_image_attempt_t a = attempt(7, true);
    uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE + 1u];
    update_record_encode(&a, 1u, bytes);
    bytes[UPDATE_RECORD_ENCODED_SIZE] = 0u;
    record_write_raw(bytes, sizeof(bytes));
    expect_lost("a record one byte longer than its encoding");

    const crux_image_attempt_t next = attempt(8, false);
    zassert_true(crux_update_port_record_store(&next), "store after a longer record failed");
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
    zassert_true(fill_erased_blocks(0, 1u) > 0, "no erased block in sector 0");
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
 * The medium of the power-cut replay's stuck recoveries: a cut after ZMS closed sector 0 and
 * before the next sector got its empty entry (zms_gc() erases a sector that was never used, then
 * writes that entry). Two stores and a clear fill sector 0 (one 512-byte entry per write block;
 * the last two blocks of a sector hold the close and empty entries); the fourth operation closes
 * it, and the case erases every other sector, as if the cut came before them. ZMS mounts this
 * medium and writes into the sector without its header. The load reads the clear; a store must
 * then be loaded after a reset, and a clear after it must hold.
 */
ZTEST(record_port, test_a_store_into_a_sector_that_a_cut_left_without_its_header_is_loaded)
{
    FRESH_OR_SKIP();
    const crux_image_attempt_t first = attempt(1, false);
    const crux_image_attempt_t second = attempt(2, true);
    const crux_image_attempt_t fourth = attempt(4, false);
    zassert_true(crux_update_port_record_store(&first), "store 1 failed");
    zassert_true(crux_update_port_record_store(&second), "store 2 failed");
    zassert_true(crux_update_port_record_clear(), "clear 3 failed");
    zassert_true(crux_update_port_record_store(&fourth), "store 4 failed");

    const struct flash_area *fa = partition();
    struct flash_pages_info info;
    zassert_ok(flash_get_page_info_by_offs(flash_area_get_device(fa), fa->fa_off, &info));
    static uint8_t block[BLOCK];
    zassert_ok(flash_area_read(fa, info.size - 2u * BLOCK, block, BLOCK), "read failed");
    zassert_false(all_erased(block, BLOCK), "store 4 did not close sector 0");
    zassert_ok(flash_area_erase(fa, info.size, fa->fa_size - info.size), "erase failed");
    flash_area_close(fa);

    expect_none("after the cut");
    const crux_image_attempt_t recovery = attempt(RECOVERY_BUILD, true);
    zassert_true(crux_update_port_record_store(&recovery), "store after the cut failed");
    expect_record(&recovery, "a store after the cut");
    zassert_true(crux_update_port_record_clear(), "clear after the cut failed");
    expect_none("a clear after the cut");
}

/*
 * A clear returns true only when no record is read afterwards. Here the delete fails, so the clear
 * clears the partition, and the erase of the ZMS sectors returns success but leaves the record. The
 * clear must fail and leave the marker set, so that the load fails (record_lost) instead of
 * reading the record; the next store recovers.
 */
ZTEST(record_port, test_a_clear_fails_when_the_record_survives_the_recovery)
{
    FRESH_OR_SKIP();
    const crux_image_attempt_t a = attempt(7, true);
    zassert_true(crux_update_port_record_store(&a), "store failed");

    delete_fails = true;
    erase_keeps_zms_sectors = true;
    zassert_false(crux_update_port_record_clear(), "a clear that left the record returned true");
    faults_off(NULL);
    expect_lost("after a clear that left the record");

    const crux_image_attempt_t next = attempt(8, false);
    zassert_true(crux_update_port_record_store(&next), "store after the failed clear failed");
    expect_record(&next, "after the store");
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

/* ---- twopage: the provider refuses a partition without room for the marker page ---- */

/* ZMS needs two sectors and the marker needs its own page, so two erase pages are refused even on
 * a medium with explicit erase. */
ZTEST(record_two_pages, test_a_partition_of_two_erase_pages_is_refused)
{
    if (!TWO_PAGES) {
        ztest_test_skip();
    }
    const struct flash_area *fa = partition();
    const struct flash_parameters *params = flash_get_parameters(flash_area_get_device(fa));
    flash_area_close(fa);
    zassert_not_null(params, "no flash parameters");
    zassert_not_equal(flash_params_get_erase_cap(params) & FLASH_ERASE_C_EXPLICIT, 0,
                      "the medium reports no explicit erase");
    zassert_equal(partition_pages(), 2u, "the partition is not two erase pages");

    erase_partition();
    const crux_image_attempt_t a = attempt(7, false);
    expect_lost("a partition of two erase pages");
    zassert_false(crux_update_port_record_store(&a), "a store was accepted");
    zassert_false(crux_update_port_record_clear(), "a clear was accepted");

    /* The provider refused before any write: without its own page-count check, the store would
     * set the marker in the last page before ZMS refused its single sector. */
    fa = partition();
    static uint8_t block[BLOCK];
    for (off_t offset = 0; offset < (off_t)fa->fa_size; offset += BLOCK) {
        zassert_ok(flash_area_read(fa, offset, block, BLOCK), "read failed");
        zassert_true(all_erased(block, BLOCK), "the partition was written at offset %ld",
                     (long)offset);
    }
    flash_area_close(fa);
}

ZTEST_SUITE(record_two_pages, NULL, NULL, NULL, NULL, NULL);

/* ---- record_replay: the workload and the check of run_record_replay.py ---- */

static const char *replay_mode;

static void add_options(void)
{
    static struct args_struct_t options[] = {
        {.option = "record-replay",
         .name = "mode",
         .type = 's',
         .dest = (void *)&replay_mode,
         .descript = "record or record-clear: a power-cut replay workload; check: load, store, "
                     "load"},
        ARG_TABLE_ENDMARKER,
    };

    native_add_command_line_opts(options);
}
NATIVE_TASK(add_options, PRE_BOOT_1, 10);

/*
 * Runs one operation of a workload and names its kind for run_record_replay.py: s a store, r a
 * store with requested set (both with the operation number as the build), c a clear, d damage. The
 * damage stands for a cut that left ZMS unmountable: the erased blocks of every page but the last
 * are filled (fill_erased_blocks()), and the provider restarts and loads, as the agent does.
 */
static void replay_op(uint32_t op, char kind)
{
    if (kind == 'c') {
        zassert_true(crux_update_port_record_clear(), "clear %u failed", op);
    } else if (kind == 'd') {
        (void)fill_erased_blocks(0, partition_pages() - 1u);
        bool present = false;
        crux_image_attempt_t loaded = {0};
        (void)reload(&present, &loaded);
    } else {
        const crux_image_attempt_t a = attempt(op, kind == 'r');
        zassert_true(crux_update_port_record_store(&a), "store %u failed", op);
    }
    emmc_sim_trace_mark(op + 1u);
}

/* Prepares the partition (trace mark 1), runs the workload and prints its kinds. */
static void replay_workload(const char *workload)
{
    erase_partition();
    emmc_sim_trace_mark(1u);
    size_t ops = strlen(workload);
    for (size_t i = 0; i < ops; i++) {
        replay_op((uint32_t)i + 1u, workload[i]);
    }
    printk("RECORD_REPLAY recorded ops=%u kinds=%s\n", (unsigned)ops, workload);
}

/* The order of an attempt: store, store with requested set, clear; REPLAY_OPS operations. */
static void replay_record(void)
{
    static char workload[REPLAY_OPS + 1u];
    for (uint32_t op = 1; op <= REPLAY_OPS; op++) {
        workload[op - 1u] = "csr"[op % 3u];
    }
    replay_workload(workload);
}

/*
 * The clear after a cut: stores fill and turn the ZMS sectors, damage leaves ZMS unmountable, and
 * the next store must clear the partition and store. A cut during that clear must load the new
 * record, the previous one, or fail (record_lost), and never an older record.
 */
static void replay_record_clear(void)
{
    replay_workload("srsrsrsrsrsrds");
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
    } else if (strcmp(replay_mode, "record-clear") == 0) {
        replay_record_clear();
    } else if (strcmp(replay_mode, "check") == 0) {
        replay_check();
    } else {
        ztest_test_fail();
    }
}

ZTEST_SUITE(record_replay, NULL, NULL, NULL, NULL, NULL);
