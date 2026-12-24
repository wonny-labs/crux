/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The restart that the application asks for (crux_app_restart() of <crux/app.h>; specification
 * section 5.1). The record comes first, so that a watchdog that ends a slow reset still leaves the
 * name of the caller, and safe_state before the log line, which can write to a slow UART. Nothing
 * else is waited for but another restart: the caller can have only milliseconds left, as after a
 * failing supply.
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

static uint32_t uptime_ms(void)
{
    return (uint32_t)crux_framework_supv_port_uptime_ms();
}

/* The supervisor writes the record of a fault in its next pass, up to a period after it. This reset
 * comes before that pass, so write the record here: it replaces the restart record. */
static void record_waiting_fault(void)
{
    boot_fault_reason_t reason = BOOT_FAULT_STOP;
    char name[BOOT_NAME_SIZE] = CALL_STOP; /* when only the application thread knows of it */

    if (crux_framework_supv_port_fault(&reason, name) || crux_framework_control_stop_failed()) {
        crux_framework_recovery_fault(reason, name, uptime_ms(), 0u);
    }
}

/* Under the restart lock. Returns only when no reset happened. */
static void restart(const char *name)
{
    char text[80];

    if (!crux_framework_recovery_restart(name, uptime_ms())) {
        return;
    }
    record_waiting_fault();
    crux_framework_control_safe_state();
    (void)snprintf(text, sizeof text, "restart requested by the application: %.*s",
                   (int)(BOOT_NAME_SIZE - 1u), name);
    (void)crux_log_write(CRUX_LOG_WARN, LOG_TAG, text);
    record_waiting_fault();

    const crux_status_t status = crux_system_reset();

    crux_framework_recovery_cancel_restart();
    (void)snprintf(text, sizeof text, "restart refused status=%d", (int)status);
    (void)crux_log_write(CRUX_LOG_ERROR, LOG_TAG, text);
}

crux_app_result_t crux_app_restart(const char *reason)
{
    if (!crux_framework_app_port_in_interrupt()) {
        crux_framework_app_port_lock_restart();
        restart(reason != NULL && reason[0] != '\0' ? reason : "application");
        crux_framework_app_port_unlock_restart();
    }
    return CRUX_APP_ERR_REFUSED;
}
