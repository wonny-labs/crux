/* SPDX-License-Identifier: Apache-2.0 */

/* The update commands of a framework image on native_sim, as an operator uses them on the serial
 * console. One test, seven starts of the simulated process; the flash simulator keeps the slots,
 * the attempt record and the volume in a file of the host.
 *
 *   1. Version 1.0.0 runs. The administrator uploads two images. The read-only account sees the
 *      status and no other update command. An image of an untrusted key is refused; the other one
 *      is staged, and the restart command is accepted.
 *   2. The bootloader model starts version 1.1.0 on trial. The framework records the outcome as a
 *      security event. A service reads as failed, so the framework does not confirm the image; the
 *      administrator confirms it and restarts.
 *   3. Version 1.1.0 runs again. The status shows the outcome, confirmed, until the administrator
 *      acknowledges it. A confirmed outcome is no security event at a start. The administrator
 *      installs version 1.3.0.
 *   4. Version 1.3.0 runs on trial with a failed service and nobody confirms it. At the trial
 *      deadline the framework resets the device.
 *   5. Version 1.1.0 runs again: the update was reverted. The administrator installs it once more.
 *   6. Version 1.3.0 is healthy, and the framework confirms it with no command.
 *   7. Version 1.3.0 stays.
 *
 * What this scenario cannot show: a real bootloader (a hand model selects the slot, and the
 * scenario supplies the boot data), a restart that is refused during an update (one console cannot
 * ask for it; tests/framework/host/test_update_interlock.c does), SSH and SFTP, or anything about a
 * board. */

#include "product.h"
#include "scenario.h"
#include "suite.h"

#include <crux/access.h>
#include <crux/app.h>
#include <crux/file_service.h>
#include <crux/framework_test.h>
#include <crux_access_adapter.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/printk.h>
#include <zephyr/ztest.h>

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))

#define USER "operator"
#define PASSWORD "quokka vexillum zymurgy"
#define READER "reader"
#define READER_ROLE "read-only"
#define READER_PASSWORD "jackdaw wyvern xylophone"

#define AREA "update"
#define UPDATE_FILE "update.bin"
#define FOREIGN_FILE "foreign.bin"
#define NEXT_FILE "next.bin"
#define WRITE_BYTES 512u

#define LOG_POLLS 200
#define LOG_POLL_MS 10
#define RESTART_WAIT_S 30
/* Longer than a supervisor period and a pass of the reboot thread, which checks the image. */
#define CHECK_WAIT_S 5

/* --- the log --- */

static char log_text[32768];
static size_t log_length;

static void read_log(void)
{
    log_flush();
    log_length += uart_emul_get_tx_data(LOG_UART, (uint8_t *)&log_text[log_length],
                                        sizeof log_text - log_length - 1u);
    log_text[log_length] = '\0';
}

/* The security events reach the log through their own thread, so the text may come late. */
static bool log_shows(const char *text)
{
    for (int poll = 0; poll < LOG_POLLS; poll++) {
        read_log();
        if (strstr(log_text, text) != NULL) {
            return true;
        }
        k_msleep(LOG_POLL_MS);
    }
    return false;
}

/* --- the serial console --- */

static void expect(const char *text)
{
    zassert_true(scenario_console_expect(text), "no \"%s\" on the console", text);
}

static void answer(const char *prompt, const char *text)
{
    expect(prompt);
    scenario_console_type(text);
}

static void console_login(const char *user, const char *password)
{
    answer("login: ", user);
    answer("password: ", password);
    expect("> ");
}

/* Run a command at the prompt and wait for its answer and the next prompt. */
static void command(const char *line, const char *result)
{
    scenario_console_type(line);
    expect(result);
    expect("> ");
}

/* The framework restarts the process, so this does not return. */
static void restart(void)
{
    scenario_console_type("reboot");
    expect("restart requested");
    k_sleep(K_SECONDS(RESTART_WAIT_S));
    read_log();
    zassert_unreachable("no restart: %s", log_text);
}

/* --- the upload, through the File service in the administrator's name --- */

static crux_access_session_t access_login(void)
{
    const crux_access_origin_t origin = {CRUX_ACCESS_CHANNEL_SERIAL, {0}, 0u};
    crux_access_session_t session = {0u};
    uint32_t retry_after_ms = 0u;

    zassert_equal(crux_access_login_password(USER, PASSWORD, strlen(PASSWORD), &origin, &session,
                                             &retry_after_ms),
                  CRUX_ACCESS_OK);
    return session;
}

static void upload(crux_access_session_t session, const char *name, product_image_t image)
{
    crux_file_service_transfer_t *transfer = NULL;

    zassert_equal(crux_file_service_open(session, AREA, name, CRUX_FILE_SERVICE_OPEN_MANAGED,
                                         image.size, &transfer),
                  CRUX_FILE_SERVICE_OK, "%s", name);
    for (size_t offset = 0u; offset < image.size;) {
        const size_t length = MIN(image.size - offset, WRITE_BYTES);
        size_t moved = 0u;

        zassert_equal(crux_file_service_write(session, transfer, offset, &image.bytes[offset],
                                              length, &moved),
                      CRUX_FILE_SERVICE_OK, "%s at %zu", name, offset);
        zassert_true(moved > 0u, "%s at %zu", name, offset);
        offset += moved;
    }
    zassert_equal(crux_file_service_commit(session, &transfer), CRUX_FILE_SERVICE_OK, "%s", name);
}

/* --- the seven starts --- */

static void start_framework(void)
{
    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    zassert_true(log_shows("update agent started"), "%s", log_text);
    zassert_true(log_shows("phase command line ok"), "%s", log_text);

    /* The area runs before the command line, whose commands read it. */
    const char *area = strstr(log_text, "phase file area ok");

    zassert_not_null(area, "%s", log_text);
    zassert_true(area < strstr(log_text, "phase command line ok"), "%s", log_text);
}

static void first_start(void)
{
    const product_image_t running = product_running_image();

    model_erase_all();
    model_install_confirmed(0u, running.bytes, running.size);
    model_boot();
    start_framework();

    answer("login: ", "!setup");
    answer("new user: ", USER);
    answer("password: ", PASSWORD);
    answer("repeat: ", PASSWORD);
    expect("account created");

    crux_access_session_t session = access_login();

    upload(session, UPDATE_FILE, product_update_image());
    upload(session, FOREIGN_FILE, product_foreign_image());
    zassert_equal(crux_access_account_create(session, READER, READER_ROLE, READER_PASSWORD,
                                             strlen(READER_PASSWORD)),
                  CRUX_ACCESS_OK);
    crux_access_logout(&session);

    console_login(READER, READER_PASSWORD);
    command("update status", "state: idle");
    command("update apply " AREA " " UPDATE_FILE, "unknown command");
    command("update confirm", "unknown command");
    scenario_console_type("logout");

    console_login(USER, PASSWORD);
    command("update apply " AREA " " FOREIGN_FILE,
            "refused: the signature is missing or not from a trusted key");
    command("update apply " AREA " " UPDATE_FILE, "image checked and staged");
    command("update status", "state: waiting reset");
    restart();
}

/* The image starts on trial. A service that is not healthy keeps it from being confirmed. */
static void start_on_trial(bool healthy)
{
    if (!healthy) {
        zassert_ok(crux_framework_inject(CRUX_FRAMEWORK_FAULT_SERVICE_DOWN, "configuration"));
    }
    model_boot();
    start_framework();
    zassert_true(log_shows("update.outcome"), "%s", log_text);
    zassert_true(log_shows("the running image is on trial"), "%s", log_text);
}

static void trial_start(void)
{
    start_on_trial(false);
    /* The check looks first: it leaves the image alone, and the command then ends it. */
    k_sleep(K_SECONDS(CHECK_WAIT_S));
    console_login(USER, PASSWORD);
    command("update status", "outcome: testing");
    command("update confirm", "running image confirmed");
    zassert_true(log_shows("the running image was confirmed by a command"), "%s", log_text);
    restart();
}

static void confirmed_start(void)
{
    model_boot();
    start_framework();

    crux_access_session_t session = access_login();

    upload(session, NEXT_FILE, product_next_image());
    crux_access_logout(&session);

    console_login(USER, PASSWORD);
    command("update status", "outcome: confirmed");
    zassert_false(log_shows("update.outcome"), "%s", log_text);
    command("update acknowledge", "outcome acknowledged");
    zassert_true(log_shows("update.acknowledged"), "%s", log_text);
    command("update status", "state: idle");
    command("update apply " AREA " " NEXT_FILE, "image checked and staged");
    restart();
}

static void unhealthy_start(void)
{
    start_on_trial(false);
    k_sleep(K_SECONDS(CONFIG_CRUX_FRAMEWORK_UPDATE_TRIAL_DEADLINE_S + RESTART_WAIT_S));
    read_log();
    zassert_unreachable("no reset at the trial deadline: %s", log_text);
}

static void reverted_start(void)
{
    model_boot();
    start_framework();
    zassert_true(log_shows("the last update was reverted"), "%s", log_text);

    console_login(USER, PASSWORD);
    command("update status", "outcome: reverted");
    command("update acknowledge", "outcome acknowledged");
    command("update apply " AREA " " NEXT_FILE, "image checked and staged");
    restart();
}

static void healthy_start(void)
{
    start_on_trial(true);
    k_sleep(K_SECONDS(CHECK_WAIT_S));
    zassert_true(log_shows("the running image is healthy: confirmed"), "%s", log_text);
    zassert_true(log_shows("update.confirmed"), "%s", log_text);

    console_login(USER, PASSWORD);
    command("update status", "outcome: confirmed");
    restart();
}

static void last_start(void)
{
    model_boot();
    start_framework();
    console_login(USER, PASSWORD);
    command("update status", "outcome: confirmed");
}

ZTEST_SUITE(update, NULL, NULL, NULL, NULL, NULL);

ZTEST(update, test_an_operator_installs_and_confirms_an_image)
{
    const int start = scenario_boot_number();

    printk("update scenario start %d\n", start);
    switch (start) {
    case 1:
        first_start();
        break;
    case 2:
        trial_start();
        break;
    case 3:
        confirmed_start();
        break;
    case 4:
        unhealthy_start();
        break;
    case 5:
        reverted_start();
        break;
    case 6:
        healthy_start();
        break;
    case 7:
        last_start();
        break;
    default:
        zassert_unreachable("start %d", start);
    }
}
