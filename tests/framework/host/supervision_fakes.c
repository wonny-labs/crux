/* SPDX-License-Identifier: Apache-2.0 */

/* What framework/compose/supervision_start.c calls and no test of its commands looks at. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "framework_control.h"
#include "framework_status.h"
#include "network_settings_start.h"
#include "recovery.h"

#include <crux/cli.h>
#include <crux/logging.h>
#include <crux/management_status.h>

crux_access_session_t crux_cli_session(const crux_cli_call_t *call)
{
    (void)call;
    return (crux_access_session_t){1u};
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the contract fixes this signature.
crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    (void)level;
    (void)tag;
    (void)text;
    return CRUX_OK;
}

crux_status_t crux_mgmt_status_next(crux_access_session_t session, size_t *cursor,
                                    crux_mgmt_status_entry_t *entry)
{
    (void)session;
    (void)cursor;
    (void)entry;
    return CRUX_ERR_NOT_READY;
}

crux_status_t crux_mgmt_status_entry_json(const crux_mgmt_status_entry_t *entry, char *text,
                                          size_t capacity, size_t *length)
{
    (void)entry;
    (void)text;
    (void)capacity;
    (void)length;
    return CRUX_ERR_NOT_READY;
}

framework_control_t crux_framework_control_app_stop(void)
{
    return FRAMEWORK_CONTROL_REQUESTED;
}

framework_control_t crux_framework_control_app_start(void)
{
    return FRAMEWORK_CONTROL_REQUESTED;
}

void crux_framework_recovery_clear_counter(void)
{
}

#define TEXT_SOURCE(name)                                                                          \
    void name(char *text, size_t size)                                                             \
    {                                                                                              \
        (void)snprintf(text, size, "-");                                                           \
    }
TEXT_SOURCE(crux_framework_status_device)
TEXT_SOURCE(crux_framework_status_app)
TEXT_SOURCE(crux_framework_status_boot)
TEXT_SOURCE(crux_framework_status_watchdog)
TEXT_SOURCE(crux_framework_status_last_fault)
TEXT_SOURCE(crux_framework_status_stack)

void crux_framework_status_late_channel(char *text, size_t size)
{
    (void)snprintf(text, size, "late channel");
}

void crux_framework_status_ssh(char *text, size_t size)
{
    (void)snprintf(text, size, "ssh health");
}

void crux_framework_status_health(int service, char *text, size_t size)
{
    (void)service;
    (void)snprintf(text, size, "-");
}

bool crux_framework_status_safe_mode(void)
{
    return false;
}

uint32_t crux_framework_status_boot_counter(void)
{
    return 0u;
}

bool crux_framework_status_app_items(void)
{
    return true;
}

bool crux_framework_network_save_pending(void *context)
{
    (void)context;
    return false;
}
