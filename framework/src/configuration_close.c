/* SPDX-License-Identifier: Apache-2.0 */

#include "configuration_close.h"

#include <crux/logging.h>
#include <crux/time.h>

#include <stdint.h>
#include <stdio.h>

#define LOG_TAG "mgmt"

/* Withdraw every parameter. False when one waits for the service's lock, which a save holds. */
static bool withdraw_all(const crux_config_service_entry_t *table, size_t count)
{
    bool all = true;

    for (size_t index = 0u; index < count; index++) {
        const crux_config_service_result_t result =
            crux_config_service_disable(crux_config_key(table[index].parameter));

        all = all && result == CRUX_CONFIG_SERVICE_OK;
    }
    return all;
}

/* Whether the longest wait of one more save still fits. Without a clock it does not. */
static bool time_for_a_round(crux_monotonic_time_t start)
{
    crux_monotonic_time_t now;

    return crux_monotonic_now(&now) == CRUX_OK &&
           crux_duration_to_ms_ceil(crux_monotonic_diff(now, start)) +
                   (int64_t)CONFIGURATION_CLOSE_SAVE_WAIT_MS <=
               (int64_t)CONFIGURATION_CLOSE_WAIT_MS;
}

/* A failed save after which no later save writes either: the image saves nothing, or its store did
 * not become ready in this boot. */
static bool nothing_can_be_saved(crux_config_result_t failure, bool store_ready)
{
    return failure == CRUX_CONFIG_ERR_NOT_SUPPORTED ||
           (!store_ready && failure == CRUX_CONFIG_ERR_NOT_READY);
}

/* Not inlined, so that the text is not on the stack below a save (docs/framework/architecture.md,
 * the reboot thread). */
__attribute__((noinline)) static void say_failed(crux_config_service_result_t result,
                                                 crux_config_result_t store)
{
    char text[CRUX_LOG_TEXT_MAX];

    (void)snprintf(text, sizeof text,
                   "factory reset: a save could not be ended, nothing removed result=%d store=%d",
                   (int)result, (int)store);
    (void)crux_log_write(CRUX_LOG_ERROR, LOG_TAG, text);
}

bool crux_framework_configuration_close(const crux_config_service_entry_t *table, size_t count,
                                        bool store_ready)
{
    crux_config_service_save_report_t report = {0};
    crux_config_service_result_t result;
    crux_monotonic_time_t start = {0};
    const bool have_clock = crux_monotonic_now(&start) == CRUX_OK;

    /* A save that runs during the withdrawal makes one more round. */
    do {
        const bool withdrawn = withdraw_all(table, count);

        /* This save takes the marks, and waits for the lock where the withdrawal did not. */
        result = crux_config_service_save_local(&report);
        if (result == CRUX_CONFIG_SERVICE_ERR_STORE &&
            nothing_can_be_saved(report.failed_result, store_ready)) {
            result = CRUX_CONFIG_SERVICE_OK;
        }
        if (result == CRUX_CONFIG_SERVICE_OK && withdrawn) {
            return true;
        }
    } while (result == CRUX_CONFIG_SERVICE_OK && have_clock && time_for_a_round(start));
    say_failed(result, report.failed_result);
    return false;
}
