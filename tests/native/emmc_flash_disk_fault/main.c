/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The flash-API driver (zephyr/drivers/flash/flash_disk.c) when the eMMC simulator fails the
 * accesses to chosen sectors (emmc_sim_fail_range), here the trailer of an image slot. The accesses
 * have the form of MCUboot's: 16 bytes of magic or one flag byte read, one 512-byte write block
 * written. MCUboot is not in this image. Software evidence only.
 *
 * Every case starts without a fault, on a slot of known content that is on the medium.
 */
#include "emmc_sim.h"

#include <errno.h>
#include <string.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>

#define DISK "MMC"
#define SECTOR 512U
#define PAGE 4096U
#define FLASH_DEV DEVICE_DT_GET(DT_NODELABEL(mmcflash))
#define SLOT PARTITION_OFFSET(emmc_slot1)
#define SLOT_SIZE PARTITION_SIZE(emmc_slot1)
#define SLOT_PAGES (SLOT_SIZE / PAGE)

/* The trailer of MCUboot 2.5.2 with BOOT_MAX_ALIGN 512 (bootutil_public.c, boot_magic_off() and the
 * functions beside it): the magic ends the slot, and each flag before it has a write block. */
#define MAGIC_SIZE 16U
#define MAGIC (SLOT + SLOT_SIZE - MAGIC_SIZE)
#define MAGIC_BLOCK (SLOT + SLOT_SIZE - SECTOR)
#define IMAGE_OK (MAGIC_BLOCK - SECTOR)
#define COPY_DONE (IMAGE_OK - SECTOR)

BUILD_ASSERT(CONFIG_CRUX_EMMC_SIM_CACHE_KB > 0, "the cases tell the cache from the medium");
BUILD_ASSERT(CONFIG_CRUX_FLASH_DISK_BUFFER_SECTORS == 8, "the long accesses count 8 a command");

static uint8_t seeded[SLOT_SIZE] __aligned(32);
static uint8_t block[SECTOR] __aligned(32);
static uint8_t actual[SLOT_SIZE + 1U] __aligned(32);

static struct emmc_sim_stats stats(void)
{
    struct emmc_sim_stats out;

    emmc_sim_get_stats(&out);
    return out;
}

/* Fails `count` commands of kind `op` on the write block at byte `offset`, after `skip` of them. */
static void fail_block(enum emmc_sim_op op, off_t offset, uint32_t skip, uint32_t count)
{
    const struct emmc_sim_range_fault fault = {
        .op = op, .sector = offset / SECTOR, .sectors = 1, .skip = skip, .count = count};

    zassert_equal(emmc_sim_fail_range(&fault), 0);
}

/* The medium, without what the cache holds, has `expected` at `offset`. */
static void assert_on_medium(off_t offset, const uint8_t *expected, size_t len)
{
    zassert_equal(emmc_sim_read_persistent(offset / SECTOR, actual, len / SECTOR), 0);
    zassert_mem_equal(actual, expected, len);
}

static void before(void *unused)
{
    ARG_UNUSED(unused);
    emmc_sim_clear_faults();
    for (size_t i = 0; i < sizeof(seeded); i++) {
        seeded[i] = (uint8_t)(i * 7U + i / SECTOR);
    }
    memset(block, 0xFF, sizeof(block));
    block[0] = 0x01; /* a set flag, as MCUboot pads it */
    zassert_equal(disk_access_write(DISK, seeded, SLOT / SECTOR, SLOT_SIZE / SECTOR), 0);
    zassert_equal(disk_access_ioctl(DISK, DISK_IOCTL_CTRL_SYNC, NULL), 0);
    emmc_sim_reset_stats();
}

ZTEST(emmc_flash_disk_fault, test_a_read_of_the_chosen_field_fails_and_its_neighbours_read)
{
    uint8_t flag;

    fail_block(EMMC_SIM_OP_READ, IMAGE_OK, 0, 1);
    zassert_equal(flash_read(FLASH_DEV, MAGIC, actual, MAGIC_SIZE), 0);
    zassert_mem_equal(actual, &seeded[MAGIC - SLOT], MAGIC_SIZE);
    zassert_equal(flash_read(FLASH_DEV, COPY_DONE, &flag, 1), 0);
    zassert_equal(emmc_sim_range_failures(), 0);

    zassert_equal(flash_read(FLASH_DEV, IMAGE_OK, &flag, 1), -EIO);
    zassert_equal(stats().reads, 3, "the simulator counts the failed command too");
    zassert_equal(flash_read(FLASH_DEV, IMAGE_OK, &flag, 1), 0, "one failure was asked for");
    zassert_equal(flag, seeded[IMAGE_OK - SLOT]);
    zassert_equal(emmc_sim_range_failures(), 1);
}

ZTEST(emmc_flash_disk_fault, test_a_failed_write_changes_nothing_and_is_not_flushed)
{
    fail_block(EMMC_SIM_OP_WRITE, IMAGE_OK, 0, 1);
    zassert_equal(flash_write(FLASH_DEV, IMAGE_OK, block, SECTOR), -EIO);
    zassert_equal(stats().writes, 1);
    zassert_equal(stats().flush_commands, 0);
    zassert_equal(flash_read(FLASH_DEV, SLOT, actual, SLOT_SIZE), 0);
    zassert_mem_equal(actual, seeded, SLOT_SIZE, "nothing is in the cache");
    assert_on_medium(SLOT, seeded, SLOT_SIZE);

    zassert_equal(flash_write(FLASH_DEV, IMAGE_OK, block, SECTOR), 0, "a retry succeeds");
    assert_on_medium(IMAGE_OK, block, SECTOR);
    zassert_equal(emmc_sim_range_failures(), 1);
}

ZTEST(emmc_flash_disk_fault, test_a_stored_write_that_fails_is_read_back_but_not_durable)
{
    const struct emmc_sim_range_fault fault = {.op = EMMC_SIM_OP_WRITE,
                                               .sector = IMAGE_OK / SECTOR,
                                               .sectors = 1,
                                               .count = 1,
                                               .stored = true};

    zassert_equal(emmc_sim_fail_range(&fault), 0);
    zassert_equal(flash_write(FLASH_DEV, IMAGE_OK, block, SECTOR), -EIO);
    zassert_equal(stats().flush_commands, 0);
    zassert_equal(flash_read(FLASH_DEV, IMAGE_OK, actual, SECTOR), 0);
    zassert_mem_equal(actual, block, SECTOR);
    assert_on_medium(IMAGE_OK, &seeded[IMAGE_OK - SLOT], SECTOR);
    zassert_equal(emmc_sim_range_failures(), 1);

    /* The flush of the next write makes it durable. */
    zassert_equal(flash_write(FLASH_DEV, COPY_DONE, block, SECTOR), 0);
    assert_on_medium(IMAGE_OK, block, SECTOR);
}

ZTEST(emmc_flash_disk_fault, test_skipped_commands_succeed_first)
{
    uint8_t flag;

    fail_block(EMMC_SIM_OP_READ, COPY_DONE, 2, 1);
    zassert_equal(flash_read(FLASH_DEV, COPY_DONE, &flag, 1), 0);
    zassert_equal(flash_read(FLASH_DEV, IMAGE_OK, &flag, 1), 0, "not a match, so not counted");
    zassert_equal(flash_read(FLASH_DEV, COPY_DONE, &flag, 1), 0);
    zassert_equal(flash_read(FLASH_DEV, COPY_DONE, &flag, 1), -EIO);
    zassert_equal(flash_read(FLASH_DEV, COPY_DONE, &flag, 1), 0);
    zassert_equal(emmc_sim_range_failures(), 1);
}

ZTEST(emmc_flash_disk_fault, test_a_lasting_fault_ends_only_when_the_faults_are_cleared)
{
    fail_block(EMMC_SIM_OP_READ, MAGIC_BLOCK, 0, UINT32_MAX);
    for (uint32_t i = 0; i < 5U; i++) {
        zassert_equal(flash_read(FLASH_DEV, MAGIC, actual, MAGIC_SIZE), -EIO);
    }
    zassert_equal(emmc_sim_range_failures(), 5);
    emmc_sim_clear_faults();
    zassert_equal(flash_read(FLASH_DEV, MAGIC, actual, MAGIC_SIZE), 0);
    zassert_equal(emmc_sim_range_failures(), 0);
}

ZTEST(emmc_flash_disk_fault, test_a_fault_meets_only_its_own_direction)
{
    uint8_t flag;

    fail_block(EMMC_SIM_OP_READ, IMAGE_OK, 0, UINT32_MAX);
    zassert_equal(flash_write(FLASH_DEV, IMAGE_OK, block, SECTOR), 0);
    zassert_equal(flash_read(FLASH_DEV, IMAGE_OK, &flag, 1), -EIO);

    fail_block(EMMC_SIM_OP_WRITE, IMAGE_OK, 0, UINT32_MAX);
    zassert_equal(flash_read(FLASH_DEV, IMAGE_OK, &flag, 1), 0, "the new fault replaced the old");
    zassert_equal(flash_write(FLASH_DEV, IMAGE_OK, block, SECTOR), -EIO);
    zassert_equal(emmc_sim_range_failures(), 1, "the count starts again with each fault");
}

ZTEST(emmc_flash_disk_fault, test_a_long_read_fails_at_the_command_that_reaches_the_range)
{
    /* A destination that is not aligned takes the bounce buffer, one page of the slot a command. */
    fail_block(EMMC_SIM_OP_READ, MAGIC_BLOCK, 0, 1);
    zassert_equal(flash_read(FLASH_DEV, SLOT, &actual[1], SLOT_SIZE), -EIO);
    zassert_equal(stats().reads, SLOT_PAGES, "the last command is the failed one");
    zassert_mem_equal(&actual[1], seeded, SLOT_SIZE - PAGE, "the earlier commands were read");
}

ZTEST(emmc_flash_disk_fault, test_an_erase_fails_at_the_trailer_after_the_pages_before_it)
{
    uint8_t erased[PAGE];

    memset(erased, 0xFF, sizeof(erased));
    fail_block(EMMC_SIM_OP_WRITE, MAGIC_BLOCK, 0, 1);
    zassert_equal(flash_erase(FLASH_DEV, SLOT, SLOT_SIZE), -EIO);
    zassert_equal(stats().writes, SLOT_PAGES, "the last command is the failed one");
    assert_on_medium(SLOT, erased, PAGE);
    assert_on_medium(SLOT + SLOT_SIZE - PAGE, &seeded[SLOT_SIZE - PAGE], PAGE);
}

ZTEST(emmc_flash_disk_fault, test_a_call_that_the_driver_refuses_does_not_use_up_the_fault)
{
    fail_block(EMMC_SIM_OP_WRITE, IMAGE_OK, 0, 1);
    zassert_equal(flash_write(FLASH_DEV, IMAGE_OK + 1U, block, SECTOR), -EINVAL);
    zassert_equal(flash_write(FLASH_DEV, IMAGE_OK, block, 1), -EINVAL);
    zassert_equal(emmc_sim_range_failures(), 0);
    zassert_equal(flash_write(FLASH_DEV, IMAGE_OK, block, SECTOR), -EIO);
}

ZTEST(emmc_flash_disk_fault, test_the_range_has_exact_ends)
{
    const struct emmc_sim_range_fault fault = {
        .op = EMMC_SIM_OP_READ, .sector = COPY_DONE / SECTOR, .sectors = 2, .count = UINT32_MAX};

    zassert_equal(emmc_sim_fail_range(&fault), 0);
    zassert_equal(flash_read(FLASH_DEV, COPY_DONE - 1U, actual, 1), 0);
    zassert_equal(flash_read(FLASH_DEV, COPY_DONE, actual, 1), -EIO);
    zassert_equal(flash_read(FLASH_DEV, MAGIC_BLOCK - 1U, actual, 1), -EIO);
    zassert_equal(flash_read(FLASH_DEV, MAGIC_BLOCK, actual, 1), 0);
}

/* A limit of the simulator: it sees commands and not who sent them. */
ZTEST(emmc_flash_disk_fault, test_every_user_of_the_sectors_meets_the_fault)
{
    fail_block(EMMC_SIM_OP_READ, IMAGE_OK, 0, UINT32_MAX);
    zassert_not_equal(disk_access_read(DISK, actual, IMAGE_OK / SECTOR, 1), 0);
    zassert_equal(disk_access_read(DISK, actual, COPY_DONE / SECTOR, 1), 0);
    zassert_equal(flash_read(FLASH_DEV, IMAGE_OK, actual, SECTOR), -EIO);
}

ZTEST(emmc_flash_disk_fault, test_a_failed_command_still_counts_for_a_numbered_fault)
{
    uint8_t flag;

    fail_block(EMMC_SIM_OP_READ, IMAGE_OK, 0, 1);
    emmc_sim_fail(EMMC_SIM_OP_READ, 2, UINT32_MAX);
    zassert_equal(flash_read(FLASH_DEV, IMAGE_OK, &flag, 1), -EIO);
    zassert_equal(emmc_sim_range_failures(), 1);
    zassert_equal(flash_read(FLASH_DEV, COPY_DONE, &flag, 1), -EIO, "the second read");
}

ZTEST(emmc_flash_disk_fault, test_a_fault_that_could_never_be_met_is_refused_and_leaves_none_armed)
{
    const uint32_t end = CONFIG_CRUX_EMMC_SIM_SECTORS;
    const struct emmc_sim_range_fault valid = {
        .op = EMMC_SIM_OP_READ, .sector = IMAGE_OK / SECTOR, .sectors = 1, .count = UINT32_MAX};
    struct emmc_sim_range_fault cases[6];

    for (size_t c = 0; c < ARRAY_SIZE(cases); c++) {
        cases[c] = valid;
    }
    cases[0].sectors = 0;
    cases[1].count = 0;
    cases[2].sector = end;
    cases[3].sectors = end - valid.sector + 1U;
    cases[4].op = EMMC_SIM_OP_FLUSH;
    cases[5].stored = true; /* for a write only */
    for (size_t c = 0; c < ARRAY_SIZE(cases); c++) {
        zassert_equal(emmc_sim_fail_range(&valid), 0);
        zassert_equal(emmc_sim_fail_range(&cases[c]), -EINVAL, "case %zu", c);
        zassert_equal(flash_read(FLASH_DEV, IMAGE_OK, actual, 1), 0, "case %zu", c);
    }
}

ZTEST_SUITE(emmc_flash_disk_fault, NULL, NULL, before, NULL, NULL);
