/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The restart that the application asks for (crux_app_restart() of <crux/app.h>; specification
 * section 5.1). The record comes first, so that a watchdog that ends a slow reset still leaves the
 * name of the caller, and safe_state before the log line, which can write to a slow UART. Nothing
 * else is waited for: the caller can have only milliseconds left, as after a failing supply.
 */

#include <crux/app.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <crux/logging.h>
#include <crux/status.h>
#include <crux/system.h>

#include "app_port.h"
#include "boot_record.h"
#include "framework_control.h"
#include "recovery.h"
#include "supervisor_port.h"

#define LOG_TAG "framework"

crux_app_result_t crux_app_restart(const char *reason)
{
    const char *name = reason != NULL && reason[0] != '\0' ? reason : "application";
    char text[80];

    if (crux_framework_app_port_in_interrupt() ||
        !crux_framework_recovery_restart(name, (uint32_t)crux_framework_supv_port_uptime_ms())) {
        return CRUX_APP_ERR_REFUSED;
    }
    crux_framework_control_safe_state();
    (void)snprintf(text, sizeof text, "restart requested by the application: %.*s",
                   (int)(BOOT_NAME_SIZE - 1u), name);
    (void)crux_log_write(CRUX_LOG_WARN, LOG_TAG, text);

    const crux_status_t status = crux_system_reset();

    crux_framework_recovery_cancel_restart();
    (void)snprintf(text, sizeof text, "restart refused status=%d", (int)status);
    (void)crux_log_write(CRUX_LOG_ERROR, LOG_TAG, text);
    return CRUX_APP_ERR_REFUSED;
}
