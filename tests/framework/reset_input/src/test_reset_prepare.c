/* SPDX-License-Identifier: Apache-2.0 */

/* The preparation image of a device with the reset record, on native_sim: an image that formats a
 * volume that does not mount. One run, three boots, on a flash simulator that keeps its bytes.
 *
 *   1. Blank flash: "prepared" is in the record, and the volume is made.
 *   2. The test leaves a full erase open in the record and a volume that does not mount. The image
 *      must not format it: the full erase would then look done.
 *   3. The same with a record that is damaged.
 *
 * It shows the framework's order and refusals, and nothing about a real medium. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/framework.h>

#include <zephyr/devicetree.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/reboot.h>

#include "scenario.h"

/* The stored format of a copy (framework/src/reset_record.c), written here by hand, so that a
 * change of the format shows. */
#define COPY_SIZE 32u
#define STATE_PREPARED 2u
#define STATE_REQUESTED 6u
#define OPERATION_ERASE 2u
#define SOURCE_COMMAND 2u

FS_FSTAB_DECLARE_ENTRY(DT_NODELABEL(crux_framework_storage));

static void fail(const char *what)
{
    char text[160];

    (void)snprintf(text, sizeof text, "prepare scenario FAILED: %s", what);
    scenario_say(text);
}

static void open_copy(uint8_t copy, uint8_t out[COPY_SIZE])
{
    memset(out, 0, COPY_SIZE);
    memcpy(out, "CRST", 4u);
    out[4] = 1u; /* format */
    out[5] = copy;
    out[6] = STATE_REQUESTED;
    out[7] = OPERATION_ERASE;
    out[8] = SOURCE_COMMAND;
    sys_put_le32(1u, &out[12]);  /* number of the operation */
    sys_put_le32(50u, &out[16]); /* sequence */
    sys_put_le32(crc32_ieee(out, COPY_SIZE - 4u), &out[COPY_SIZE - 4u]);
}

static bool record_written(bool valid)
{
    const struct flash_area *area;
    uint8_t copies[2][COPY_SIZE];

    if (flash_area_open(PARTITION_ID(crux_framework_reset_record), &area) != 0) {
        return false;
    }
    for (uint8_t copy = 0u; copy < 2u; copy++) {
        open_copy(copy, copies[copy]);
        copies[copy][9] ^= valid ? 0u : 1u;
    }
    /* The partition has two pages, and each copy is at the start of one. */
    const bool written =
        flash_area_flatten(area, 0, area->fa_size) == 0 &&
        flash_area_write(area, 0, copies[0], COPY_SIZE) == 0 &&
        flash_area_write(area, (off_t)(area->fa_size / 2u), copies[1], COPY_SIZE) == 0;

    flash_area_close(area);
    return written;
}

/* Both copies say that the device was prepared. */
static bool record_prepared(void)
{
    const struct flash_area *area;
    uint8_t copies[2][COPY_SIZE];

    if (flash_area_open(PARTITION_ID(crux_framework_reset_record), &area) != 0) {
        return false;
    }
    const bool prepared =
        flash_area_read(area, 0, copies[0], COPY_SIZE) == 0 &&
        flash_area_read(area, (off_t)(area->fa_size / 2u), copies[1], COPY_SIZE) == 0 &&
        copies[0][6] == STATE_PREPARED && copies[1][6] == STATE_PREPARED;

    flash_area_close(area);
    return prepared;
}

static bool volume_blanked(void)
{
    const struct flash_area *area;

    if (flash_area_open(PARTITION_ID(crux_framework_partition), &area) != 0) {
        return false;
    }
    const bool blanked = flash_area_flatten(area, 0, area->fa_size) == 0;

    flash_area_close(area);
    return blanked;
}

static bool volume_blank(void)
{
    static uint8_t chunk[4096];
    const struct flash_area *area;
    bool blank = true;

    if (flash_area_open(PARTITION_ID(crux_framework_partition), &area) != 0) {
        return false;
    }
    for (size_t offset = 0u; blank && offset < area->fa_size; offset += sizeof chunk) {
        blank = flash_area_read(area, (off_t)offset, chunk, sizeof chunk) == 0;
        for (size_t index = 0u; blank && index < sizeof chunk; index++) {
            blank = chunk[index] == 0xffu;
        }
    }
    flash_area_close(area);
    return blank;
}

static void boot_1(void)
{
    struct fs_dirent entry;

    if (fs_stat("/lfs/settings", &entry) != 0 || volume_blank()) {
        fail("a volume that was made");
        return;
    }
    if (!record_prepared()) {
        fail("a record that says prepared");
        return;
    }
    if (fs_unmount(&FS_FSTAB_ENTRY(DT_NODELABEL(crux_framework_storage))) != 0 ||
        !volume_blanked() || !record_written(true)) {
        fail("an open full erase beside a blank volume");
        return;
    }
    scenario_say("prepare scenario: record and volume made; now a full erase is open");
    sys_reboot(SYS_REBOOT_COLD);
}

static void boot_2(void)
{
    if (!volume_blank()) {
        fail("a volume that is not formatted while a full erase is open");
        return;
    }
    if (!record_written(false)) {
        fail("a damaged record");
        return;
    }
    scenario_say("prepare scenario: not formatted; now the record is damaged");
    sys_reboot(SYS_REBOOT_COLD);
}

static void boot_3(void)
{
    if (!volume_blank()) {
        fail("a volume that is not formatted with a damaged record");
        return;
    }
    scenario_say("prepare scenario: not formatted");
    scenario_say("prepare scenario done");
}

int main(void)
{
    const int boot = scenario_boot_number();
    char text[64];

    scenario_forward_log();
    (void)snprintf(text, sizeof text, "prepare scenario boot %d", boot);
    scenario_say(text);
    if (crux_framework_start(NULL) != CRUX_FRAMEWORK_OK) {
        fail("the start function");
    }
    if (boot == 1) {
        boot_1();
    } else if (boot == 2) {
        boot_2();
    } else {
        boot_3();
    }
    for (;;) {
        k_sleep(K_FOREVER);
    }
    return 0;
}
