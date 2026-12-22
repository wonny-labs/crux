/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Modules whose commands register at build time with CRUX_CLI_MODULE(). This file names no table:
 * it passes every record of the image to the command line. The test then logs in over an emulated
 * UART and runs the commands. With CONFIG_PUMP_CLI=n the pump module stays, and its commands are
 * gone. The services start as in the console fixture one level up. Test only: the entropy is
 * test-only.
 */
#include <crux/access.h>
#include <crux/cli.h>
#include <crux/cli_zephyr.h>
#include <crux/credential_store.h>
#include <crux/file_zephyr.h>
#include <crux/security_event.h>
#include <crux/time.h>

#include "pump.h"

#include <ff.h>
#include <string.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

enum { ROOT_SLOT_A = 1, ROOT_SLOT_B = 2 };
#define MOUNT_POINT "/SD:"
#define DISK_NAME "SD:"
#define PATH_SLOT_A MOUNT_POINT "/secure-a"
#define PATH_SLOT_B MOUNT_POINT "/secure-b"
#define USER "admin"
#define USER_PASSWORD "console test password"
#define SETUP_ROLE "administrator"
#define MODULES_MAX 4u

static const char *const permissions[] = {CRUX_ACCESS_PERMISSION_MANAGE, "app.read", "app.write"};
static const crux_access_role_t roles[] = {{SETUP_ROLE, permissions, ARRAY_SIZE(permissions)}};
static const crux_access_policy_t policy = {roles, ARRAY_SIZE(roles), 15u * 60u, 8u * 3600u, NULL};

static FATFS fat;
static struct fs_mount_t mount = {
    .type = FS_FATFS,
    .mnt_point = MOUNT_POINT,
    .fs_data = &fat,
    .flags = FS_MOUNT_FLAG_NO_FORMAT,
};
static const struct device *const console_uart = DEVICE_DT_GET(DT_NODELABEL(serial_test));

static bool directory_ready(const char *path)
{
    int result = fs_mkdir(path);
    return result == 0 || result == -EEXIST;
}

static bool medium_ready(void)
{
    return fs_mkfs(FS_FATFS, (uintptr_t)DISK_NAME, NULL, 0) == 0 && fs_mount(&mount) == 0 &&
           directory_ready(PATH_SLOT_A) && directory_ready(PATH_SLOT_B) &&
           crux_file_zephyr_bind_root(ROOT_SLOT_A, PATH_SLOT_A) == CRUX_FILE_OK &&
           crux_file_zephyr_bind_root(ROOT_SLOT_B, PATH_SLOT_B) == CRUX_FILE_OK;
}

/* What the console has written, not yet consumed by an expectation. */
static char capture[2048];
static size_t captured;

static void expect(const char *text)
{
    for (int attempt = 0; attempt < 1000; ++attempt) {
        uint8_t chunk[64];
        uint32_t got;
        while ((got = uart_emul_get_tx_data(console_uart, chunk, sizeof(chunk))) > 0u) {
            zassert_true(captured + got < sizeof(capture), "the console wrote too much");
            memcpy(&capture[captured], chunk, got);
            captured += got;
            capture[captured] = '\0';
        }
        char *found = strstr(capture, text);
        if (found != NULL) {
            size_t consumed = (size_t)(found - capture) + strlen(text);
            memmove(capture, &capture[consumed], captured - consumed + 1u);
            captured -= consumed;
            return;
        }
        k_msleep(10);
    }
    zassert_unreachable("the console did not write \"%s\"; it wrote \"%s\"", text, capture);
}

static void type_line(const char *text)
{
    zassert_equal(uart_emul_put_rx_data(console_uart, (const uint8_t *)text, strlen(text)),
                  strlen(text));
    zassert_equal(uart_emul_put_rx_data(console_uart, (const uint8_t *)"\r", 1u), 1u);
}

static void *start_with_the_modules_of_the_image(void)
{
    static const crux_cli_command_t *tables[MODULES_MAX];
    static size_t counts[MODULES_MAX];
    static const crux_cli_serial_config_t console = {.setup_role = SETUP_ROLE};
    size_t count = 0;
    size_t failed = MODULES_MAX;
    const crux_cli_module_t *modules = crux_cli_zephyr_modules(&count);

    zassert_true(count > 0u && count <= MODULES_MAX);
    for (size_t index = 0; index < count; ++index) {
        tables[index] = modules[index].table;
        counts[index] = modules[index].count;
    }
    zassert_equal(crux_cli_check(tables, counts, count, &failed), CRUX_CLI_OK);
    zassert_equal(failed, MODULES_MAX);

    zassert_equal(crux_security_event_init(NULL, 0), CRUX_OK);
    zassert_equal(crux_realtime_init(), CRUX_OK);
    zassert_true(medium_ready());
    crux_credential_result_t store = crux_credential_start(ROOT_SLOT_A, ROOT_SLOT_B);
    zassert_true(store == CRUX_CREDENTIAL_OK || store == CRUX_CREDENTIAL_ERR_UNUSABLE);
    zassert_equal(crux_access_init(&policy), CRUX_ACCESS_OK);
    zassert_equal(crux_security_event_start(), CRUX_OK);
    zassert_equal(crux_cli_init(tables, counts, count), CRUX_CLI_OK);
    zassert_equal(crux_cli_serial_start(&console), CRUX_CLI_OK);
    return NULL;
}

ZTEST_SUITE(cli_modules, NULL, start_with_the_modules_of_the_image, NULL, NULL, NULL);

ZTEST(cli_modules, test_01_the_records_of_the_image_come_sorted_by_id)
{
    size_t count = 0;
    const crux_cli_module_t *modules = crux_cli_zephyr_modules(&count);

    zassert_is_null(crux_cli_zephyr_modules(NULL));
    zassert_equal(count, IS_ENABLED(CONFIG_PUMP_CLI) ? 2u : 1u);
    zassert_str_equal(modules[0].id, "fan");
    zassert_equal(modules[0].count, 1u);
#if defined(CONFIG_PUMP_CLI)
    zassert_str_equal(modules[1].id, "pump");
    zassert_equal(modules[1].table, pump_commands);
    zassert_equal(modules[1].count, PUMP_COMMAND_COUNT);
#endif
}

ZTEST(cli_modules, test_02_the_commands_of_a_module_run_only_when_its_record_is_in_the_image)
{
    expect("login: ");
    type_line("!setup");
    expect("new user: ");
    type_line(USER);
    expect("password: ");
    type_line(USER_PASSWORD);
    expect("repeat: ");
    type_line(USER_PASSWORD);
    expect("account created");
    expect("login: ");
    type_line(USER);
    expect("password: ");
    type_line(USER_PASSWORD);
    expect("> ");

    type_line("help");
    expect("fan show");
    expect("> ");

    /* The module is there either way. */
    pump_set_speed(3u);
    type_line("pump show");
    expect(IS_ENABLED(CONFIG_PUMP_CLI) ? "speed 3" : "unknown command");
    expect("> ");
    type_line("pump stop");
    expect(IS_ENABLED(CONFIG_PUMP_CLI) ? "> " : "unknown command");
    zassert_equal(pump_speed(), IS_ENABLED(CONFIG_PUMP_CLI) ? 0u : 3u);
}
