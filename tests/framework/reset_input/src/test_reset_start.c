/* SPDX-License-Identifier: Apache-2.0 */

/* The reset input scenario of the framework on native_sim. One run, ten boots, on the volume and
 * the reset record of the flash simulator, whose file on the host keeps both across the restarts.
 * main() is the application and the product: it gives the input and the indicator. testcase.yaml
 * says what each boot shows. The rules themselves run on the host (test_reset_*.c), and the hold
 * time is the shortest one here. It shows nothing about a real input, flash or power supply. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/app.h>
#include <crux/credential_store.h>
#include <crux/file.h>
#include <crux/framework.h>

#include <zephyr/devicetree.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/reboot.h>

#include "scenario.h"

#define USER "operator"
#define PASSWORD "reset scenario password"
#define FILE_NAME "kept.bin"

FS_FSTAB_DECLARE_ENTRY(DT_NODELABEL(crux_framework_storage));

static int boot;
static crux_app_context_t *app_context;
static crux_framework_reset_input_stage_t stage;
static bool shown;

static void fail(const char *what)
{
    char text[160];

    (void)snprintf(text, sizeof text, "reset scenario FAILED: %s", what);
    scenario_say(text);
}

static bool expect(const char *text)
{
    if (!scenario_console_expect(text)) {
        fail(text);
        return false;
    }
    return true;
}

/* --- the application, which does nothing --- */

static int app_init(crux_app_context_t *context)
{
    app_context = context;
    return 0;
}

static int app_start(crux_app_context_t *context)
{
    (void)context;
    return 0;
}

static int app_stop(crux_app_context_t *context, crux_app_stop_reason_t reason)
{
    (void)context;
    (void)reason;
    return 0;
}

static void app_safe_state(crux_app_context_t *context)
{
    (void)context;
}

static const crux_app_t app = {app_init, app_start, app_stop, app_safe_state, NULL};

/* --- the input and the indicator --- */

static bool input_active(void *user_data)
{
    (void)user_data;
    switch (boot) {
    case 2: /* stuck */
    case 10:
        return true;
    case 4: /* released too early */
        return !shown;
    case 3:
    case 5:
    case 7: /* a person who follows the indicator */
        return !shown || stage == CRUX_FRAMEWORK_RESET_INPUT_HOLDING;
    default:
        return false;
    }
}

/* printk() and not scenario_say(), which waits for the log and would hold up the samples. */
static void input_show(crux_framework_reset_input_stage_t now, void *user_data)
{
    static const char *const names[] = {"holding", "release", "cancelled",
                                        "erasing", "done",    "failed"};

    (void)user_data;
    stage = now;
    shown = true;
    printk("\nreset scenario stage: %s\n", names[now]);
}

/* --- the power cut of boot 3 and the erase of boot 5 that never ends --- */

crux_credential_result_t __real_crux_credential_erase_accounts(void);
crux_credential_result_t __wrap_crux_credential_erase_accounts(void);

crux_credential_result_t __wrap_crux_credential_erase_accounts(void)
{
    if (boot == 3) {
        scenario_say("reset scenario: power cut before the account erase");
        sys_reboot(SYS_REBOOT_COLD);
    }
    if (boot == 5) {
        scenario_say("reset scenario: the account erase never ends");
        k_sleep(K_FOREVER);
    }
    return __real_crux_credential_erase_accounts();
}

/* --- the serial command line --- */

static bool login(void)
{
    if (!expect("login: ")) {
        return false;
    }
    scenario_console_type(USER);
    if (!expect("password: ")) {
        return false;
    }
    scenario_console_type(PASSWORD);
    return expect("> ");
}

static bool setup_first_account(void)
{
    if (!expect("login: ")) {
        return false;
    }
    scenario_console_type("!setup");
    if (!expect("new user: ")) {
        return false;
    }
    scenario_console_type(USER);
    if (!expect("password: ")) {
        return false;
    }
    scenario_console_type(PASSWORD);
    if (!expect("repeat: ")) {
        return false;
    }
    scenario_console_type(PASSWORD);
    return expect("account created") && login();
}

static bool status_shows(const char *name, const char *value)
{
    char item[160];

    (void)snprintf(item, sizeof item,
                   "{\"name\":\"%s\",\"status\":\"ok\",\"type\":\"text\",\"value\":\"%s\"}", name,
                   value);
    scenario_console_type("status");
    return expect(item) && expect("> ");
}

/* --- the application's file --- */

static bool file_written(void)
{
    static const uint8_t content[] = {1u, 2u, 3u};
    crux_file_t *file = NULL;
    size_t written = 0u;

    if (crux_file_open_at((crux_file_root_t)crux_app_data_root(app_context), FILE_NAME,
                          CRUX_FILE_CREATE_REPLACE, &file) != CRUX_FILE_OK) {
        return false;
    }
    const bool stored = crux_file_write(file, content, sizeof content, &written) == CRUX_FILE_OK &&
                        crux_file_sync(file) == CRUX_FILE_OK;

    return crux_file_close(&file) == CRUX_FILE_OK && stored;
}

static bool file_there(void)
{
    crux_file_t *file = NULL;
    const crux_file_result_t result = crux_file_open_at(
        (crux_file_root_t)crux_app_data_root(app_context), FILE_NAME, CRUX_FILE_READ, &file);

    if (result == CRUX_FILE_OK) {
        (void)crux_file_close(&file);
    }
    return result == CRUX_FILE_OK;
}

/* --- what the test does to the medium --- */

/* The preparation of a device: the framework of this image never formats. */
static bool volume_made(void)
{
    struct fs_mount_t *const volume = &FS_FSTAB_ENTRY(DT_NODELABEL(crux_framework_storage));

    return fs_mkfs(volume->type, (uintptr_t)volume->storage_dev, volume->fs_data, 0) == 0;
}

static bool record_damaged(void)
{
    static const uint8_t other[32] = {0x5au};
    const struct flash_area *area;

    if (flash_area_open(PARTITION_ID(crux_framework_reset_record), &area) != 0) {
        return false;
    }
    const bool written =
        flash_area_flatten(area, 0, area->fa_size) == 0 &&
        flash_area_write(area, 0, other, sizeof other) == 0 &&
        flash_area_write(area, (off_t)(area->fa_size / 2u), other, sizeof other) == 0;

    flash_area_close(area);
    return written;
}

static void restart(void)
{
    sys_reboot(SYS_REBOOT_COLD);
}

/* --- the boots; boots 3, 5 and 7 end inside the start function --- */

static void boot_1(void)
{
    if (!setup_first_account()) {
        return;
    }
    if (shown || !file_written()) {
        fail("a quiet start and the file");
        return;
    }
    scenario_say("reset scenario: account and file made");
    restart();
}

static void boot_2(void)
{
    if (!login()) {
        return;
    }
    if (!file_there()) {
        fail("the file after a stuck input");
        return;
    }
    scenario_say("reset scenario: the account and the file are still there");
    restart();
}

static void boot_4(void)
{
    if (!login() || !status_shows("device.reset", "reset 1 by input not-finished")) {
        return;
    }
    if (file_there()) {
        fail("no file after the power cut");
        return;
    }
    scenario_say("reset scenario: the account is still there and the file is gone");
    restart();
}

static void boot_6(void)
{
    if (!login() || !status_shows("device.reset", "reset 2 by input not-finished")) {
        return;
    }
    scenario_say("reset scenario: the account is still there after the deadline");
    restart();
}

static void boot_8(void)
{
    if (!setup_first_account() || !status_shows("device.reset", "reset 3 by input done") ||
        !status_shows("device.certificate", "stored")) {
        return;
    }
    scenario_say("reset scenario: first-account setup is open and the identity is kept");
    scenario_console_type("factory reset");
    if (expect("restart requested")) {
        scenario_say("reset scenario: factory reset requested");
    }
}

static void boot_9(void)
{
    if (!setup_first_account() || !status_shows("device.reset", "reset 4 by command done")) {
        return;
    }
    scenario_say("reset scenario: first-account setup is open after the command");
    if (!record_damaged()) {
        fail("other content in the partition of the record");
        return;
    }
    restart();
}

static void boot_10(void)
{
    struct fs_dirent entry;

    if (stage != CRUX_FRAMEWORK_RESET_INPUT_FAILED ||
        fs_stat(FS_FSTAB_ENTRY(DT_NODELABEL(crux_framework_storage)).mnt_point, &entry) == 0) {
        fail("an unmounted volume");
        return;
    }
    scenario_say("reset scenario: neither mounted nor erased");
    scenario_say("reset scenario done");
}

int main(void)
{
    static const crux_framework_reset_input_t input = {input_active, input_show, NULL};
    char text[64];

    boot = scenario_boot_number();
    scenario_forward_log();
    (void)snprintf(text, sizeof text, "reset scenario boot %d", boot);
    scenario_say(text);
    if (boot == 1 && !volume_made()) {
        fail("the preparation of the volume");
    }
    if (crux_framework_reset_input_set(&input) != CRUX_FRAMEWORK_OK) {
        fail("the reset input");
    }
    if (crux_framework_start(&app) != CRUX_FRAMEWORK_OK) {
        fail("the start function");
    }
    switch (boot) {
    case 1:
        boot_1();
        break;
    case 2:
        boot_2();
        break;
    case 4:
        boot_4();
        break;
    case 6:
        boot_6();
        break;
    case 8:
        boot_8();
        break;
    case 9:
        boot_9();
        break;
    case 10:
        boot_10();
        break;
    default:
        fail("a boot that should have ended in the start function");
        break;
    }
    for (;;) {
        k_sleep(K_FOREVER);
    }
    return 0;
}
