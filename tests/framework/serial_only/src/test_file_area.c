/* SPDX-License-Identifier: Apache-2.0 */

/* The framework on native_sim with the file area and no SSH (CONFIG_CRUX_FRAMEWORK_FILE_AREA with
 * the Crux File service), otherwise the image of test_serial_only.c. The step "file area" starts
 * the area before the command line. The test then uses the area as a command of the product would,
 * through the File service: the administrator writes and reads a file, and an account with the
 * read-only role reads it and may not write.
 *
 * One image runs the cases in order, because the start function runs once per program.
 *
 * What this scenario cannot show: a factory reset (the storage scenario runs one), files that
 * outlive a restart (the disk is a RAM disk), anything on a board, stack use or timing. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <crux/access.h>
#include <crux/app.h>
#include <crux/file_service.h>
#include <crux_access_adapter.h>
#include <zephyr/device.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/ztest.h>

#include "scenario.h"

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))

#define USER "operator"
#define PASSWORD "quokka vexillum zymurgy"
#define READER "reader"
#define READER_ROLE "read-only"
#define READER_PASSWORD "jackdaw wyvern xylophone"

#define AREA "update"
#define FILE_NAME "update.bin"
static const char content[] = "the content of an uploaded file";

static crux_access_session_t login(const char *user, const char *password)
{
    const crux_access_origin_t origin = {CRUX_ACCESS_CHANNEL_SERIAL, {0}, 0u};
    crux_access_session_t session = {0u};
    uint32_t retry_after_ms = 0u;

    zassert_equal(crux_access_login_password(user, password, strlen(password), &origin, &session,
                                             &retry_after_ms),
                  CRUX_ACCESS_OK, "login of %s", user);
    return session;
}

/* The file holds the content, read through the File service in the session's name. */
static void check_content(crux_access_session_t session)
{
    crux_file_service_transfer_t *transfer = NULL;
    char text[sizeof content + 1u] = {0};
    size_t moved = 0u;

    zassert_equal(crux_file_service_open(session, AREA, FILE_NAME, CRUX_FILE_SERVICE_OPEN_READ, 0u,
                                         &transfer),
                  CRUX_FILE_SERVICE_OK);
    zassert_equal(crux_file_service_read(session, transfer, 0u, text, sizeof text, &moved),
                  CRUX_FILE_SERVICE_OK);
    zassert_equal(crux_file_service_close(&transfer), CRUX_FILE_SERVICE_OK);
    zassert_equal(moved, sizeof content);
    zassert_mem_equal(text, content, sizeof content);
}

ZTEST_SUITE(file_area, NULL, NULL, NULL, NULL, NULL);

/* The area has a step of its own, after the services that it needs and before the command line,
 * whose commands may use it. */
ZTEST(file_area, test_01_the_area_starts_between_the_services_and_the_command_line)
{
    static char log[32768];

    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    log_flush();
    log[uart_emul_get_tx_data(LOG_UART, (uint8_t *)log, sizeof log - 1u)] = '\0';

    const char *services = strstr(log, "phase device services ok");
    const char *area = strstr(log, "phase file area ok");
    const char *cli = strstr(log, "phase command line ok");

    zassert_true(services != NULL && area != NULL && cli != NULL, "%s", log);
    zassert_true(services < area && area < cli, "%s", log);
    zassert_not_null(strstr(log, "startup done phases=7 failed=0"), "%s", log);
    zassert_is_null(strstr(log, "file area not bound"), "%s", log);
}

/* The framework has started the service, so a second start changes nothing. */
ZTEST(file_area, test_02_the_file_service_is_started_once)
{
    static const crux_file_service_config_t none = {.no_credential_store = true};

    zassert_equal(crux_file_service_start(&none), CRUX_FILE_SERVICE_ERR_EXISTS);
}

ZTEST(file_area, test_03_the_administrator_writes_and_reads)
{
    crux_file_service_transfer_t *transfer = NULL;
    size_t moved = 0u;

    zassert_true(scenario_console_expect("login: "));
    scenario_console_type("!setup");
    zassert_true(scenario_console_expect("new user: "));
    scenario_console_type(USER);
    zassert_true(scenario_console_expect("password: "));
    scenario_console_type(PASSWORD);
    zassert_true(scenario_console_expect("repeat: "));
    scenario_console_type(PASSWORD);
    zassert_true(scenario_console_expect("account created"));

    crux_access_session_t session = login(USER, PASSWORD);

    zassert_equal(crux_file_service_open(session, AREA, FILE_NAME, CRUX_FILE_SERVICE_OPEN_MANAGED,
                                         sizeof content, &transfer),
                  CRUX_FILE_SERVICE_OK);
    zassert_equal(crux_file_service_write(session, transfer, 0u, content, sizeof content, &moved),
                  CRUX_FILE_SERVICE_OK);
    zassert_equal(moved, sizeof content);
    zassert_equal(crux_file_service_commit(session, &transfer), CRUX_FILE_SERVICE_OK);
    check_content(session);
    zassert_equal(crux_access_account_create(session, READER, READER_ROLE, READER_PASSWORD,
                                             strlen(READER_PASSWORD)),
                  CRUX_ACCESS_OK);
    crux_access_logout(&session);
}

ZTEST(file_area, test_04_the_read_only_role_reads_and_may_not_write)
{
    crux_access_session_t session = login(READER, READER_PASSWORD);
    crux_file_service_transfer_t *transfer = NULL;

    check_content(session);
    zassert_equal(crux_file_service_open(session, AREA, "other.bin", CRUX_FILE_SERVICE_OPEN_MANAGED,
                                         1u, &transfer),
                  CRUX_FILE_SERVICE_ERR_DENIED);
    zassert_is_null(transfer);
    zassert_equal(crux_file_service_remove(session, AREA, FILE_NAME), CRUX_FILE_SERVICE_ERR_DENIED);
    check_content(session);
    crux_access_logout(&session);
}
