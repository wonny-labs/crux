/* SPDX-License-Identifier: Apache-2.0 */

/* The framework's commands that ask Crux Reboot for a restart (framework/compose/
 * supervision_start.c): when the mark of a factory reset stays and when it is withdrawn, and what
 * the restart waits for. Crux Reboot, the command line and the framework behind them are fakes. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "framework_control.h"
#include "framework_status.h"
#include "network_settings_start.h"
#include "reboot_policy.h"
#include "recovery.h"
#include "supervision_compose.h"
#include "supervision_start.h"

#include <crux/logging.h>
#include <crux/management_status.h>
#include <crux/reboot.h>
#include <crux/security_event.h>

static int failures;
static int checks;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

/* --- the fakes that the tests look at --- */

static struct {
    crux_reboot_result_t request;
    int requests;
    crux_cli_result_t write;
    char output[256];
    bool marked;
    bool marked_at_request;
    crux_reboot_config_t reboot;
} fake;

crux_reboot_result_t crux_reboot_request(crux_access_session_t session,
                                         char reason[CRUX_REBOOT_REASON_SIZE])
{
    (void)session;
    fake.requests++;
    fake.marked_at_request = fake.marked;
    (void)snprintf(reason, CRUX_REBOOT_REASON_SIZE, "no");
    return fake.request;
}

crux_reboot_result_t crux_reboot_start(const crux_reboot_config_t *config)
{
    fake.reboot = *config;
    return CRUX_REBOOT_OK;
}

crux_cli_result_t crux_cli_write(crux_cli_call_t *call, const void *data, size_t length)
{
    (void)call;
    if (fake.write == CRUX_CLI_OK) {
        (void)strncat(fake.output, data, length);
    }
    return fake.write;
}

void crux_framework_control_factory_reset(bool requested)
{
    fake.marked = requested;
}

bool crux_framework_network_save_pending(void *context)
{
    (void)context;
    return false;
}

/* --- the rest of what the source calls --- */

crux_access_session_t crux_cli_session(const crux_cli_call_t *call)
{
    (void)call;
    return (crux_access_session_t){1u};
}

crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    (void)level;
    (void)tag;
    (void)text;
    return CRUX_OK;
}

void crux_security_event_emit(const crux_security_event_t *event)
{
    (void)event;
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

bool crux_framework_reboot_policy_allow(const reboot_policy_port_t *port)
{
    (void)port;
    return true;
}

const reboot_policy_port_t *crux_framework_reboot_policy_port(void)
{
    return NULL;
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

/* --- the tests --- */

static crux_cli_result_t run(const char *name)
{
    for (size_t index = 0u; index < SUPERVISION_COMMAND_COUNT; index++) {
        const crux_cli_command_t *command = &crux_framework_supervision_commands[index];

        if (strcmp(command->name, name) == 0) {
            return command->handler(NULL, 0u, NULL, command->context);
        }
    }
    CHECK(false);
    return CRUX_CLI_ERR_FAILED;
}

static void reset(crux_reboot_result_t request, crux_cli_result_t write)
{
    memset(&fake, 0, sizeof fake);
    fake.request = request;
    fake.write = write;
}

static void test_a_factory_reset_marks_the_restart_before_it_asks(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_OK);
    CHECK(run("factory reset") == CRUX_CLI_OK);
    CHECK(fake.requests == 1 && fake.marked_at_request && fake.marked);
    CHECK(strcmp(fake.output, "restart requested\n") == 0);
}

/* The console went away between the request and the answer. The restart happens all the same, so
 * it must be the factory reset that the operator asked for. */
static void test_an_accepted_factory_reset_stays_when_its_answer_is_lost(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_ERR_OUTPUT);
    CHECK(run("factory reset") == CRUX_CLI_ERR_OUTPUT);
    CHECK(fake.requests == 1 && fake.marked);
}

static void test_a_request_that_crux_reboot_does_not_take_withdraws_the_mark(void)
{
    static const crux_reboot_result_t refusals[] = {
        CRUX_REBOOT_ERR_REFUSED, CRUX_REBOOT_ERR_BUSY, CRUX_REBOOT_ERR_DENIED,
        CRUX_REBOOT_ERR_SESSION_INVALID, CRUX_REBOOT_ERR_NOT_READY};

    for (size_t index = 0u; index < sizeof refusals / sizeof refusals[0]; index++) {
        for (int lost = 0; lost < 2; lost++) {
            reset(refusals[index], lost != 0 ? CRUX_CLI_ERR_OUTPUT : CRUX_CLI_OK);
            CHECK(run("factory reset") != CRUX_CLI_OK);
            CHECK(fake.marked_at_request && !fake.marked);
        }
    }
}

static void test_a_plain_restart_marks_nothing(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_OK);
    CHECK(run("reboot") == CRUX_CLI_OK && !fake.marked);
    CHECK(run("recovery exit") == CRUX_CLI_OK && !fake.marked);
}

static void test_a_restart_waits_for_a_save_of_the_network_settings(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_OK);
    CHECK(crux_framework_compose_reboot_start() == 0);
    CHECK(fake.reboot.wait_source_count == 1u);
    CHECK(fake.reboot.wait_sources[0].busy == crux_framework_network_save_pending);
    CHECK(fake.reboot.wait_sources[0].blocks_reset);
}

int main(void)
{
    test_a_factory_reset_marks_the_restart_before_it_asks();
    test_an_accepted_factory_reset_stays_when_its_answer_is_lost();
    test_a_request_that_crux_reboot_does_not_take_withdraws_the_mark();
    test_a_plain_restart_marks_nothing();
    test_a_restart_waits_for_a_save_of_the_network_settings();
    printf("supervision_commands: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
