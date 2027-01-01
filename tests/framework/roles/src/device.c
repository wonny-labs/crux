/* SPDX-License-Identifier: Apache-2.0 */

#include "device.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <crux/app.h>
#include <crux/app_management.h>
#include <crux_access_adapter.h>
#include <zephyr/device.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/ztest.h>

#include "scenario.h"

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))

static unsigned starts;

static crux_status_t read_offset(void *context, crux_mgmt_status_value_t *out)
{
    (void)context;
    out->type = CRUX_MGMT_STATUS_U32;
    out->data.u32 = 7u;
    return CRUX_OK;
}

static const crux_mgmt_status_item_t items[] = {
    {CALIBRATION_ITEM, CALIBRATION_PERMISSION, read_offset, NULL},
};

static int app_init(crux_app_context_t *context)
{
    return crux_app_status_register(context, items, 1u) == CRUX_APP_OK ? 0 : -1;
}

static int app_start(crux_app_context_t *context)
{
    (void)context;
    starts++;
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

static const crux_app_t application = {
    .init = app_init,
    .start = app_start,
    .stop = app_stop,
    .safe_state = app_safe_state,
    .user_data = NULL,
};

const char *device_start(void)
{
    static char log[32768];

    zassert_equal(crux_framework_start(&application), CRUX_FRAMEWORK_OK);
    log_flush();
    log[uart_emul_get_tx_data(LOG_UART, (uint8_t *)log, sizeof log - 1u)] = '\0';
    return log;
}

unsigned device_application_starts(void)
{
    return starts;
}

void device_setup(void)
{
    zassert_true(scenario_console_expect("login: "));
    scenario_console_type("!setup");
    zassert_true(scenario_console_expect("new user: "));
    scenario_console_type(ADMINISTRATOR);
    zassert_true(scenario_console_expect("password: "));
    scenario_console_type(ADMINISTRATOR_PASSWORD);
    zassert_true(scenario_console_expect("repeat: "));
    scenario_console_type(ADMINISTRATOR_PASSWORD);
    zassert_true(scenario_console_expect("account created"));
}

crux_access_result_t device_login(const char *user, const char *password,
                                  crux_access_session_t *session)
{
    const crux_access_origin_t origin = {CRUX_ACCESS_CHANNEL_SERIAL, {0}, 0u};
    uint32_t retry_after_ms = 0u;

    return crux_access_login_password(user, password, strlen(password), &origin, session,
                                      &retry_after_ms);
}

crux_access_session_t device_administrator(void)
{
    crux_access_session_t session = {0u};

    zassert_equal(device_login(ADMINISTRATOR, ADMINISTRATOR_PASSWORD, &session), CRUX_ACCESS_OK);
    return session;
}

bool device_permitted(crux_access_session_t session, const char *permission)
{
    bool permitted = false;

    zassert_equal(crux_access_permitted(session, permission, &permitted), CRUX_ACCESS_OK, "%s",
                  permission);
    return permitted;
}

bool device_shows(crux_access_session_t session, const char *name, const char *text)
{
    crux_mgmt_status_entry_t entry;
    size_t cursor = 0u;

    while (crux_mgmt_status_next(session, &cursor, &entry) == CRUX_OK) {
        if (strcmp(entry.name, name) == 0) {
            return entry.status == CRUX_OK &&
                   (text == NULL || (entry.value.type == CRUX_MGMT_STATUS_TEXT &&
                                     strcmp(entry.value.data.text, text) == 0));
        }
    }
    return false;
}
