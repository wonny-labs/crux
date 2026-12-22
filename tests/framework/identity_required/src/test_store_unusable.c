/* SPDX-License-Identifier: Apache-2.0 */

/* The framework on native_sim with CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY, whose
 * credential store cannot start: Crux's credential store start is wrapped to answer
 * CRUX_CREDENTIAL_ERR_UNUSABLE, so the core part of Access ends before the TLS certificate start
 * that checks the device identity. The identity is then not established, and the boot must not run
 * the application as if it were present: it enters safe mode and holds the application
 * (specification section 5.5, fail closed).
 *
 * One image runs the cases in order, because the start function runs once per program.
 *
 * What this scenario cannot show: a damaged store on a persistent medium (the wrap stands in for
 * it), anything on a board, an armed watchdog, stack use or timing. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <crux/app.h>
#include <crux/credential_store.h>
#include <zephyr/device.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/ztest.h>

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))
/* How long the test waits for a start that must not come. */
#define NO_START_WAIT_MS 1000

/* How often Crux's credential store start was called. */
static unsigned store_starts;

// NOLINTBEGIN(bugprone-reserved-identifier): the name that GNU ld's --wrap gives.
crux_credential_result_t __wrap_crux_credential_start(crux_file_root_t slot_a,
                                                      crux_file_root_t slot_b);

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the wrapped function's signature.
crux_credential_result_t __wrap_crux_credential_start(crux_file_root_t slot_a,
                                                      crux_file_root_t slot_b)
{
    (void)slot_a;
    (void)slot_b;
    store_starts++;
    return CRUX_CREDENTIAL_ERR_UNUSABLE;
}
// NOLINTEND(bugprone-reserved-identifier)

static unsigned inits;
static unsigned starts;

static int app_init(crux_app_context_t *context)
{
    (void)context;
    inits++;
    return 0;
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

ZTEST_SUITE(identity_store_unusable, NULL, NULL, NULL, NULL, NULL);

/* The core part refuses at the credential store, before the identity is checked, and the boot
 * enters safe mode before the application's init. */
ZTEST(identity_store_unusable, test_01_an_unusable_store_enters_safe_mode)
{
    zassert_equal(crux_framework_start(&application), CRUX_FRAMEWORK_OK);
    const char *log = drain_log();
    const char *refused = strstr(log, "management start refused at credential store");
    const char *safe = strstr(log, "device identity not established: safe mode for this boot");
    const char *held = strstr(log, "application held: safe mode");

    zassert_equal(store_starts, 1u);
    zassert_true(refused != NULL && safe != NULL && held != NULL, "%s", log);
    zassert_true(refused < safe && safe < held, "%s", log);
    zassert_not_null(strstr(log, "phase storage access failed"), "%s", log);
    zassert_not_null(strstr(log, "startup done phases="), "%s", log);
    zassert_is_null(strstr(log, "https management started"), "%s", log);
}

/* The application is held: neither its init nor its start runs. */
ZTEST(identity_store_unusable, test_02_the_application_is_held)
{
    k_msleep(NO_START_WAIT_MS);
    zassert_equal(inits, 0u, "the application's init ran");
    zassert_equal(starts, 0u, "the application's start ran");
}
