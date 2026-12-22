/* SPDX-License-Identifier: Apache-2.0 */

#include "configuration_close.h"

#include <crux/logging.h>

#include <stdio.h>

#define LOG_TAG "mgmt"
/* A save that runs during the withdrawal makes one more round; more than a few in a row are a
 * session that saves without a pause. */
#define ROUNDS_MAX 5u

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

bool crux_framework_configuration_close(const crux_config_service_entry_t *table, size_t count)
{
    crux_config_service_save_report_t report = {0};
    crux_config_service_result_t result = CRUX_CONFIG_SERVICE_ERR_BUSY;
    char text[CRUX_LOG_TEXT_MAX];

    for (unsigned int round = 0u; round < ROUNDS_MAX; round++) {
        const bool withdrawn = withdraw_all(table, count);

        /* This save takes the marks, and waits for the lock where the withdrawal did not. */
        result = crux_config_service_save_local(&report);
        if (result == CRUX_CONFIG_SERVICE_ERR_STORE &&
            report.failed_result == CRUX_CONFIG_ERR_NOT_SUPPORTED) {
            result = CRUX_CONFIG_SERVICE_OK; /* an image that saves nothing */
        }
        if (result != CRUX_CONFIG_SERVICE_OK) {
            break;
        }
        if (withdrawn) {
            return true;
        }
    }
    (void)snprintf(text, sizeof text,
                   "factory reset: a save could not be ended, nothing removed result=%d store=%d",
                   (int)result, (int)report.failed_result);
    (void)crux_log_write(CRUX_LOG_ERROR, LOG_TAG, text);
    return false;
}
