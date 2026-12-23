/* SPDX-License-Identifier: Apache-2.0 */

/* The framework on native_sim with web management off, whose services part refuses after the
 * configuration service took the application's parameter table: Crux's status start is wrapped to
 * refuse, so the step "device services" fails after the configuration service started. The
 * application's start then fails, which releases its registrations, and the framework must still
 * withdraw the parameter, so that a read answers it as missing (gap C20).
 *
 * One image runs the cases in order, because the start function runs once per program.
 *
 * What this scenario cannot show: a refusal of the event thread, the configuration's hook or the
 * web part (each refuses after the configuration service started, as the status start does here),
 * anything on a board, an armed watchdog, stack use or timing. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <crux/app.h>
#include <crux/app_management.h>
#include <crux/config_service.h>
#include <crux/configuration.h>
#include <crux/management_status.h>
#include <crux/status.h>
#include <zephyr/device.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/ztest.h>

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))

#define LEVEL_KEY "refused.level"
/* The withdrawal may wait for the service's lock, and the supervisor retries it once per period, so
 * the read is repeated for up to five seconds. */
#define WITHDRAWAL_ATTEMPTS 50
#define WITHDRAWAL_POLL_MS 100

/* How often Crux's status start was called. */
static unsigned status_starts;

// NOLINTBEGIN(bugprone-reserved-identifier): the name that GNU ld's --wrap gives.
crux_status_t __wrap_crux_mgmt_status_start(const crux_mgmt_status_config_t *config);

crux_status_t __wrap_crux_mgmt_status_start(const crux_mgmt_status_config_t *config)
{
    (void)config;
    status_starts++;
    return CRUX_ERR_INVALID_ARGUMENT;
}
// NOLINTEND(bugprone-reserved-identifier)

static const crux_config_spec_t level_spec = {
    .key = LEVEL_KEY,
    .schema_version = 1u,
    .default_value = {.type = CRUX_CONFIG_U32, .data = {.u32 = 10u}},
    .validate = NULL,
    .validation_context = NULL,
};
static crux_config_param_t level;

static const crux_config_service_entry_t parameters[] = {
    {&level, CRUX_MGMT_STATUS_PERMISSION_READ, CRUX_CONFIG_SERVICE_PERMISSION_SAVE, false,
     CRUX_CONFIG_ACTIVATION_APPLICATION},
};

static unsigned inits;
static unsigned starts;
/* What the configuration service answered for the parameter inside start, before the release. */
static crux_config_service_result_t read_before_release = CRUX_CONFIG_SERVICE_ERR_NOT_READY;

static int app_init(crux_app_context_t *context)
{
    inits++;
    if (crux_config_init(&level, &level_spec) != CRUX_CONFIG_OK) {
        return -1;
    }
    /* No save provider in this image: a load gives the default. */
    (void)crux_config_load(&level);
    return crux_app_parameters_register(context, parameters, 1u) == CRUX_APP_OK ? 0 : -1;
}

/* The service holds the parameter here; the start then fails, which releases the registrations. */
static int app_start(crux_app_context_t *context)
{
    crux_config_value_t value;

    (void)context;
    starts++;
    read_before_release = crux_config_service_try_read(LEVEL_KEY, &value, NULL, 0u);
    return -1;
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

static const crux_app_t application = {
    .init = app_init,
    .start = app_start,
    .stop = app_stop,
    .safe_state = app_safe_state,
    .user_data = NULL,
};

static char log_text[32768];
static size_t log_length;

/* Everything that Crux Logging wrote since the last call, appended to what was read before. */
static const char *drain_log(void)
{
    log_flush();
    log_length += uart_emul_get_tx_data(LOG_UART, (uint8_t *)log_text + log_length,
                                        sizeof log_text - 1u - log_length);
    log_text[log_length] = '\0';
    zassert_true(log_length < sizeof log_text - 1u, "the log buffer is full");
    return log_text;
}

ZTEST_SUITE(serial_only_status_refused, NULL, NULL, NULL, NULL, NULL);

/* The services part refuses at the status start, after the configuration service took the table;
 * the application's start runs and fails. */
ZTEST(serial_only_status_refused, test_01_the_services_part_refuses_after_configuration)
{
    zassert_equal(crux_framework_start(&application), CRUX_FRAMEWORK_OK);
    const char *log = drain_log();

    zassert_equal(status_starts, 1u);
    zassert_equal(inits, 1u);
    zassert_equal(starts, 1u);
    zassert_not_null(strstr(log, "management start refused at status"), "%s", log);
    zassert_not_null(strstr(log, "phase device services failed"), "%s", log);
    zassert_not_null(strstr(log, "application fault: activation or start failed"), "%s", log);
    /* The service held the parameter until the release. */
    zassert_equal(read_before_release, CRUX_CONFIG_SERVICE_OK, "result=%d",
                  (int)read_before_release);
}

/* After the release the framework withdraws the parameter, although the services part refused. */
ZTEST(serial_only_status_refused, test_02_the_released_parameter_is_withdrawn)
{
    crux_config_value_t value;
    crux_config_service_result_t result = CRUX_CONFIG_SERVICE_OK;

    for (int attempt = 0; attempt < WITHDRAWAL_ATTEMPTS; attempt++) {
        result = crux_config_service_try_read(LEVEL_KEY, &value, NULL, 0u);
        if (result == CRUX_CONFIG_SERVICE_ERR_NOT_FOUND) {
            break;
        }
        k_msleep(WITHDRAWAL_POLL_MS);
    }
    zassert_equal(result, CRUX_CONFIG_SERVICE_ERR_NOT_FOUND, "result=%d", (int)result);
    zassert_not_null(strstr(drain_log(), "application parameters withdrawn"), "%s", log_text);
}
