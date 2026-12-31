/* SPDX-License-Identifier: Apache-2.0 */
/*
 * CONFIG_CRUX_FLASH_DISK_BOOT_PROTECTION against the eMMC model: init reads the protection of the
 * boot partitions with one read command and nothing else, and only two protected partitions read as
 * protected. The first case checks the state that the kernel's own init found; the others run the
 * driver's init again over a card that is already up, so that every command they count is the
 * driver's. The model holds a register and no boot partitions: nothing here is evidence about a
 * device or about the protection itself.
 */
#include "emmc_sim.h"

#include <zephyr/drivers/flash.h>
#include <zephyr/init.h>
#include <zephyr/sd/sd_spec.h>
#include <zephyr/ztest.h>

#define FLASH_DEV DEVICE_DT_GET(DT_NODELABEL(mmcflash))

/* EXT_CSD bytes. */
#define BOOT_WP_STATUS 174U
#define REVISION 192U
#define SECTOR_COUNT 212U

#define BOTH_AREAS_POWER_ON 0x05U

/* As a bootloader leaves the card, before the disk and the driver start. */
static int protect_before_the_drivers(void)
{
    emmc_sim_set_ext_csd(BOOT_WP_STATUS, BOTH_AREAS_POWER_ON);
    return 0;
}
SYS_INIT(protect_before_the_drivers, POST_KERNEL, 0);

static struct emmc_sim_stats stats_now(void)
{
    struct emmc_sim_stats stats;

    emmc_sim_get_stats(&stats);
    return stats;
}

static int init_again(void)
{
    emmc_sim_reset_stats();
    return FLASH_DEV->ops.init(FLASH_DEV);
}

#if defined(CONFIG_CRUX_FLASH_DISK_BOOT_PROTECTION)
#include "flash_disk_boot_protection.h"

#define ON CRUX_FLASH_DISK_BOOT_PROTECTION_ON
#define OFF CRUX_FLASH_DISK_BOOT_PROTECTION_OFF
#define UNREADABLE CRUX_FLASH_DISK_BOOT_PROTECTION_UNREADABLE

static enum crux_flash_disk_boot_protection state(void)
{
    return crux_flash_disk_boot_protection(FLASH_DEV);
}

#if DT_NODE_EXISTS(DT_PATH(ramdisk))
ZTEST(emmc_boot_protection, test_a_disk_that_is_no_emmc_is_unreadable)
{
    zassert_true(device_is_ready(FLASH_DEV));
    zassert_equal(state(), UNREADABLE);
    zassert_ok(init_again());
    zassert_equal(state(), UNREADABLE);
    zassert_equal(stats_now().requests, 0U, "a command to an eMMC that holds no slot");
}
#else
/* Init over a protected card, then over the card as the test changed it: the second state must not
 * be left over from the first. */
static void start_from_protected(void)
{
    emmc_sim_set_ext_csd(BOOT_WP_STATUS, BOTH_AREAS_POWER_ON);
    zassert_ok(init_again());
    zassert_equal(state(), ON);
}

/* The driver still works, whatever the state. */
static void check_reads_work(void)
{
    uint8_t byte;

    zassert_ok(flash_read(FLASH_DEV, 0, &byte, 1));
}

static void restore(void *fixture)
{
    ARG_UNUSED(fixture);
    emmc_sim_clear_faults();
    emmc_sim_set_ext_csd(BOOT_WP_STATUS, BOTH_AREAS_POWER_ON);
    emmc_sim_set_ext_csd(REVISION, 8U);
    emmc_sim_set_ext_csd(SECTOR_COUNT, CONFIG_CRUX_EMMC_SIM_SECTORS & 0xFFU);
}

/* The name sorts first, and no case before it runs init again. */
ZTEST(emmc_boot_protection, test_0_the_state_at_boot)
{
    zassert_true(device_is_ready(FLASH_DEV));
    zassert_equal(state(), ON, "the state that the kernel's own init found");
    zassert_equal(stats_now().ext_csd_reads, 2U,
                  "the stack reads the register once, the driver once");
}

ZTEST(emmc_boot_protection, test_the_read_is_one_read_command_and_nothing_else)
{
    zassert_ok(init_again());
    zassert_equal(state(), ON);

    struct emmc_sim_stats stats = stats_now();

    zassert_equal(stats.requests, 1U, "%u commands", stats.requests);
    zassert_equal(stats.ext_csd_reads, 1U);
    zassert_equal(stats.misaligned_transfers, 0U);

    (void)state();
    zassert_equal(stats_now().requests, 1U, "asking for the state sends a command");
}

ZTEST(emmc_boot_protection, test_only_two_protected_areas_are_protected)
{
    static const struct {
        uint8_t status; /* bits 1:0 area 1, bits 3:2 area 2 */
        enum crux_flash_disk_boot_protection expected;
    } cases[] = {
        {0x05, ON},         {0x0A, ON},         {0x06, ON},         {0x09, ON},
        {0x00, OFF},        {0x01, OFF},        {0x02, OFF},        {0x04, OFF},
        {0x08, OFF},        {0x03, UNREADABLE}, {0x07, UNREADABLE}, {0x0B, UNREADABLE},
        {0x0C, UNREADABLE}, {0x0D, UNREADABLE}, {0x0E, UNREADABLE}, {0x0F, UNREADABLE},
        {0xF5, ON},         {0xF0, OFF},        {0xFF, UNREADABLE}, /* reserved bits 7:4 */
    };

    for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
        start_from_protected();
        emmc_sim_set_ext_csd(BOOT_WP_STATUS, cases[i].status);
        zassert_ok(init_again());
        zassert_equal(state(), cases[i].expected, "status 0x%02x reads as %d", cases[i].status,
                      state());
    }
}

ZTEST(emmc_boot_protection, test_a_failed_read_is_unreadable_and_does_not_fail_init)
{
    start_from_protected();
    emmc_sim_fail_command(MMC_SEND_EXT_CSD, 1, UINT32_MAX);
    zassert_ok(init_again());
    zassert_equal(state(), UNREADABLE);
    check_reads_work();
}

ZTEST(emmc_boot_protection, test_a_read_without_data_is_unreadable)
{
    start_from_protected();
    emmc_sim_drop_next_ext_csd();
    zassert_ok(init_again());
    zassert_equal(state(), UNREADABLE);
    check_reads_work();
}

ZTEST(emmc_boot_protection, test_a_register_of_another_size_is_unreadable)
{
    start_from_protected();
    emmc_sim_set_ext_csd(SECTOR_COUNT, (CONFIG_CRUX_EMMC_SIM_SECTORS & 0xFFU) + 1U);
    zassert_ok(init_again());
    zassert_equal(state(), UNREADABLE);
}

ZTEST(emmc_boot_protection, test_a_revision_without_the_status_is_unreadable)
{
    start_from_protected();
    emmc_sim_set_ext_csd(REVISION, 4U);
    zassert_ok(init_again());
    zassert_equal(state(), UNREADABLE);
    emmc_sim_set_ext_csd(REVISION, 5U);
    zassert_ok(init_again());
    zassert_equal(state(), ON);
}

ZTEST_SUITE(emmc_boot_protection, NULL, NULL, NULL, restore, NULL);
#endif

#if DT_NODE_EXISTS(DT_PATH(ramdisk))
ZTEST_SUITE(emmc_boot_protection, NULL, NULL, NULL, NULL, NULL);
#endif

#else
ZTEST(emmc_boot_protection, test_0_no_read_at_boot)
{
    zassert_true(device_is_ready(FLASH_DEV));
    zassert_equal(stats_now().ext_csd_reads, 1U, "more than the read of the stack itself");
}

ZTEST(emmc_boot_protection, test_init_sends_no_command)
{
    zassert_ok(init_again());
    zassert_equal(stats_now().requests, 0U);
}

ZTEST_SUITE(emmc_boot_protection, NULL, NULL, NULL, NULL, NULL);
#endif
