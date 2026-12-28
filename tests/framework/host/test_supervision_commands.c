/* SPDX-License-Identifier: Apache-2.0 */

/* The framework's commands that ask Crux Reboot for a restart (framework/compose/
 * supervision_start.c): what a factory reset asks for and answers, and what the restart waits for.
 * Crux Reboot, the command line and the framework behind them are fakes. CMakeLists.txt builds the
 * test for an image without SFTP, for one that serves it, whose help texts differ, for one with
 * the update commands, which also gets the reports of the update agent, and for a development image
 * with the command that causes a fatal error. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "factory_reset.h"
#include "framework_events.h"
#include "network_settings_start.h"
#include "reboot_policy.h"
#include "reboot_port.h"
#include "supervision_compose.h"
#include "supervision_start.h"
#ifdef CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND
#include "supervisor_port.h"
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS
#include "service_alarm.h"
#include "service_progress.h"

#include <crux/service_priority_zephyr.h>
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
#include "update_start.h"
#endif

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
    int requests;       /* of an ordinary restart, on the thread of the command */
    int factory_resets; /* asked of the reboot thread */
    bool taken;
    crux_cli_result_t write;
    char output[256];
    crux_reboot_config_t reboot;
    int events;
    crux_security_event_t event;
    const char *refusal; /* of the framework's policy, or NULL */
#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS
    crux_service_progress_t progress;
    int update_reports;
    int reboot_reports;
    int thread_reports;
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND
    int fatal_errors;
    char output_before_fatal[256];
#endif
} fake;

void crux_security_event_emit(const crux_security_event_t *event)
{
    fake.events++;
    fake.event = *event;
}

/* One record for the command, with its outcome. */
static bool recorded(crux_security_event_result_t result)
{
    return fake.events == 1 && fake.event.id == FRAMEWORK_EVENT_FACTORY_RESET &&
           fake.event.result == result;
}

crux_reboot_result_t crux_reboot_request(crux_access_session_t session,
                                         char reason[CRUX_REBOOT_REASON_SIZE])
{
    (void)session;
    fake.requests++;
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

bool crux_framework_factory_reset_ask(const factory_reset_port_t *port,
                                      crux_access_session_t session, crux_reboot_result_t *result,
                                      char reason[CRUX_REBOOT_REASON_SIZE])
{
    CHECK(port == NULL && session.value == 1u);
    fake.factory_resets++;
    if (fake.taken) {
        *result = fake.request;
        (void)snprintf(reason, CRUX_REBOOT_REASON_SIZE, "no");
    }
    return fake.taken;
}

const factory_reset_port_t *crux_framework_reboot_port_factory_reset(void)
{
    return NULL;
}

bool crux_framework_reboot_policy_allow(const reboot_policy_port_t *port, const char **reason)
{
    (void)port;
    if (fake.refusal != NULL) {
        *reason = fake.refusal;
    }
    return fake.refusal == NULL;
}

const reboot_policy_port_t *crux_framework_reboot_policy_port(void)
{
    return NULL;
}

#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS
crux_status_t crux_service_progress_register(crux_service_progress_t progress, void *context)
{
    CHECK(context == NULL);
    fake.progress = progress;
    return CRUX_OK;
}

void crux_framework_progress_report(service_thread_t thread)
{
    (void)thread;
    fake.thread_reports++;
}

#endif

#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
void crux_framework_update_progress(void)
{
    fake.update_reports++;
}

void crux_framework_reboot_port_progress(void)
{
    fake.reboot_reports++;
}
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND
/* The real one never returns. */
void crux_framework_supv_port_fatal(void)
{
    fake.fatal_errors++;
    memcpy(fake.output_before_fatal, fake.output, sizeof fake.output);
}
#endif

/* --- the tests --- */

static const crux_cli_command_t *command_named(const char *name)
{
    for (size_t index = 0u; index < SUPERVISION_COMMAND_COUNT; index++) {
        if (strcmp(crux_framework_supervision_commands[index].name, name) == 0) {
            return &crux_framework_supervision_commands[index];
        }
    }
    return NULL;
}

static crux_cli_result_t run(const char *name)
{
    const crux_cli_command_t *command = command_named(name);

    CHECK(command != NULL);
    return command != NULL ? command->handler(NULL, 0u, NULL, command->context)
                           : CRUX_CLI_ERR_FAILED;
}

/* The help names SFTP only in an image that serves it. */
static void test_the_help_of_a_factory_reset_fits_the_image(void)
{
    const crux_cli_command_t *command = command_named("factory reset");

    CHECK(command != NULL);
    if (command != NULL) {
#if defined(CONFIG_CRUX_FRAMEWORK_SSH) && defined(CONFIG_CRUX_SSH_SFTP)
        CHECK(strcmp(command->summary, "Remove application data, SFTP files and settings, "
                                       "erase accounts, restart") == 0);
#else
        CHECK(strcmp(command->summary, "Remove application data, uploaded files and settings, "
                                       "erase accounts, restart") == 0);
#endif
    }
}

static void reset(crux_reboot_result_t request, crux_cli_result_t write)
{
    memset(&fake, 0, sizeof fake);
    fake.request = request;
    fake.write = write;
    fake.taken = true;
}

static void test_an_accepted_factory_reset_says_so(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_OK);
    CHECK(run("factory reset") == CRUX_CLI_OK);
    CHECK(fake.factory_resets == 1);
    CHECK(strcmp(fake.output, "restart requested\n") == 0);
    /* The thread of the command must not ask for the restart itself (factory_reset.h). */
    CHECK(fake.requests == 0);
    CHECK(recorded(CRUX_SECURITY_EVENT_OK));
}

static void test_a_lost_answer_fails_the_command(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_ERR_OUTPUT);
    CHECK(run("factory reset") == CRUX_CLI_ERR_OUTPUT);
    CHECK(fake.factory_resets == 1);
    CHECK(recorded(CRUX_SECURITY_EVENT_OK));
}

static void test_a_refused_factory_reset_never_answers_that_a_restart_follows(void)
{
    static const struct {
        crux_reboot_result_t result;
        crux_security_event_result_t recorded;
    } refusals[] = {
        {CRUX_REBOOT_ERR_REFUSED, CRUX_SECURITY_EVENT_DENIED},
        {CRUX_REBOOT_ERR_BUSY, CRUX_SECURITY_EVENT_BUSY},
        {CRUX_REBOOT_ERR_DENIED, CRUX_SECURITY_EVENT_DENIED},
        {CRUX_REBOOT_ERR_SESSION_INVALID, CRUX_SECURITY_EVENT_DENIED},
        {CRUX_REBOOT_ERR_NOT_READY, CRUX_SECURITY_EVENT_FAILED},
    };

    for (size_t index = 0u; index < sizeof refusals / sizeof refusals[0]; index++) {
        reset(refusals[index].result, CRUX_CLI_OK);
        CHECK(run("factory reset") != CRUX_CLI_OK);
        CHECK(strstr(fake.output, "restart requested") == NULL);
        CHECK(recorded(refusals[index].recorded));
    }
}

/* An earlier factory reset can be erasing at this moment, so the answer speaks of this request. */
static void test_a_factory_reset_that_is_not_taken_speaks_of_that_request_only(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_OK);
    fake.taken = false;
    CHECK(run("factory reset") == CRUX_CLI_ERR_FAILED);
    CHECK(strstr(fake.output, "This request erases nothing") != NULL);
    CHECK(strstr(fake.output, "a factory reset accepted before it still runs") != NULL);
    CHECK(strstr(fake.output, "othing is erased") == NULL);
    CHECK(recorded(CRUX_SECURITY_EVENT_BUSY));
    CHECK(strstr(fake.output, "restart requested") == NULL);
}

static void test_a_plain_restart_asks_for_no_factory_reset(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_OK);
    CHECK(run("reboot") == CRUX_CLI_OK && run("recovery exit") == CRUX_CLI_OK);
    CHECK(fake.requests == 2 && fake.factory_resets == 0 && fake.events == 0);
}

static void test_a_restart_waits_for_a_save_of_the_network_settings(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_OK);
    CHECK(crux_framework_compose_reboot_start() == 0);
    CHECK(fake.reboot.wait_source_count == 1u);
    CHECK(fake.reboot.wait_sources[0].busy == crux_framework_network_save_pending);
    CHECK(fake.reboot.wait_sources[0].blocks_reset);
}

/* Crux Reboot shows the operator the reason of the framework's policy. */
static void test_the_policy_gives_crux_reboot_its_reason(void)
{
    crux_reboot_refusal_t refusal = {{0}};

    reset(CRUX_REBOOT_OK, CRUX_CLI_OK);
    CHECK(crux_framework_compose_reboot_start() == 0);
    CHECK(fake.reboot.policy(fake.reboot.policy_context, &refusal));
    CHECK(strcmp(refusal.reason, "") == 0);
    fake.refusal = "an update is running";
    CHECK(!fake.reboot.policy(fake.reboot.policy_context, &refusal));
    CHECK(strcmp(refusal.reason, "an update is running") == 0);
    CHECK(!fake.reboot.policy(fake.reboot.policy_context, NULL));
}

#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
/* The agent has no thread of its own and no watchdog channel: its reports go to the interlock with
 * a restart (update_start.h). */
static void test_the_reports_of_the_update_agent_reach_the_interlock(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_OK);
    CHECK(crux_framework_compose_progress_start() == 0 && fake.progress != NULL);
    if (fake.progress == NULL) {
        return;
    }
    fake.progress(CRUX_SERVICE_THREAD_UPDATE, NULL);
    CHECK(fake.update_reports == 1 && fake.thread_reports == 0);
    /* The check of the previous image and a confirmation run on the reboot thread. */
    CHECK(fake.reboot_reports == 1);
    fake.progress(CRUX_SERVICE_THREAD_CLI_CONSOLE, NULL);
    CHECK(fake.update_reports == 1 && fake.thread_reports == 1);
    CHECK(fake.reboot_reports == 1);
}
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS
#ifdef CONFIG_CRUX_FRAMEWORK_SSH
#define SSH_LIMIT_MS 60000u

/* A supervisor check at that time: 1 when it raises the alarm of SSH, -1 when it ends it, else 0.
 */
static int ssh_alarm_at(uint64_t now_ms)
{
    service_alarm_report_t report = {0};

    if (!crux_framework_alarm_check(SERVICE_ALARM_SSH, now_ms, &report)) {
        return 0;
    }
    return report.late ? 1 : -1;
}
#endif

/* A hang of SSH raises an alarm and has no watchdog channel. A command over SSH that applies an
 * update holds its connection for longer than the alarm allows, so an update prevents the alarm. It
 * says nothing about a connection that already hangs, so only SSH itself ends the alarm. */
static void test_an_update_prevents_the_alarm_of_ssh_and_does_not_end_it(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_OK);
    CHECK(crux_framework_compose_progress_start() == 0 && fake.progress != NULL);
    if (fake.progress == NULL) {
        return;
    }
#ifdef CONFIG_CRUX_FRAMEWORK_SSH
    crux_framework_alarm_start(SERVICE_ALARM_SSH, SSH_LIMIT_MS);
    CHECK(ssh_alarm_at(0u) == 0);
    fake.progress(CRUX_SERVICE_THREAD_SSH, NULL);
    CHECK(ssh_alarm_at(50000u) == 0);
    fake.progress(CRUX_SERVICE_THREAD_UPDATE, NULL);
    CHECK(ssh_alarm_at(100000u) == 0);
    CHECK(ssh_alarm_at(100000u + SSH_LIMIT_MS) == 0);

    /* The console is no progress of SSH. */
    CHECK(fake.thread_reports == 0);
    fake.progress(CRUX_SERVICE_THREAD_CLI_CONSOLE, NULL);
    CHECK(fake.thread_reports == 1);
    CHECK(ssh_alarm_at(100001u + SSH_LIMIT_MS) == 1);

    fake.progress(CRUX_SERVICE_THREAD_UPDATE, NULL);
    CHECK(ssh_alarm_at(200000u) == 0 && crux_framework_alarm_late(SERVICE_ALARM_SSH));
    fake.progress(CRUX_SERVICE_THREAD_SSH, NULL);
    CHECK(ssh_alarm_at(201000u) == -1 && !crux_framework_alarm_late(SERVICE_ALARM_SSH));
    /* What the update reported during the alarm does not count after it. */
    CHECK(ssh_alarm_at(201001u + SSH_LIMIT_MS) == 1);
    crux_framework_alarm_stop(SERVICE_ALARM_SSH);
#else
    fake.progress(CRUX_SERVICE_THREAD_SSH, NULL);
    CHECK(fake.thread_reports == 0);
#endif
}
#endif

/* The framework's item of that name, or NULL. */
static const crux_mgmt_status_item_t *framework_item(const char *name)
{
    size_t count = 0u;
    const crux_mgmt_status_item_t *items = crux_framework_compose_status_items(NULL, 0u, &count);

    CHECK(items != NULL);
    for (size_t index = 0u; items != NULL && index < count; index++) {
        if (strcmp(items[index].name, name) == 0) {
            return &items[index];
        }
    }
    return NULL;
}

/* Whether the item needs the read permission and shows the text of its source. */
static bool shows(const crux_mgmt_status_item_t *item, const char *text)
{
    crux_mgmt_status_value_t value = {.type = CRUX_MGMT_STATUS_BOOL};

    return item != NULL && strcmp(item->permission, CRUX_MGMT_STATUS_PERMISSION_READ) == 0 &&
           item->read(item->context, &value) == CRUX_OK && value.type == CRUX_MGMT_STATUS_TEXT &&
           strcmp(value.data.text, text) == 0;
}

/* SSH is no service that an application can require, so it has an item of its own. */
static void test_the_status_shows_ssh_only_in_an_image_with_it(void)
{
    const crux_mgmt_status_item_t *ssh = framework_item("device.health.ssh");

#ifdef CONFIG_CRUX_FRAMEWORK_SSH
    CHECK(shows(ssh, "ssh health"));
#else
    CHECK(ssh == NULL);
#endif
}

/* The alarm of a report-only channel of the application (specification section 4.3). */
static void test_the_status_shows_a_late_channel(void)
{
    CHECK(shows(framework_item("device.late_channel"), "late channel"));
}

#ifdef CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND
static void test_the_fault_command_has_the_permission_of_reboot_and_the_serial_channel_only(void)
{
    const crux_cli_command_t *fault = command_named("test fault");
    const crux_cli_command_t *reboot = command_named("reboot");

    CHECK(fault != NULL && reboot != NULL);
    if (fault != NULL && reboot != NULL) {
        CHECK(fault->flags == CRUX_CLI_CHANNEL_SERIAL);
        CHECK(fault->access_class == CRUX_CLI_ACCESS_PERMISSION &&
              strcmp(fault->permission, reboot->permission) == 0);
        CHECK(fault->min_args == 0u && fault->max_args == 0u);
    }
}

static void test_the_fault_command_answers_and_then_raises_one_fatal_error(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_OK);
    (void)run("test fault");
    CHECK(fake.fatal_errors == 1);
    CHECK(strcmp(fake.output_before_fatal, "fatal error follows\n") == 0);
    /* A fault is no planned restart, so nothing asks Crux Reboot for one. */
    CHECK(fake.requests == 0 && fake.factory_resets == 0);
}

static void test_an_answer_that_is_lost_causes_no_fatal_error(void)
{
    reset(CRUX_REBOOT_OK, CRUX_CLI_ERR_OUTPUT);
    CHECK(run("test fault") == CRUX_CLI_ERR_OUTPUT);
    CHECK(fake.fatal_errors == 0);
}
#else
static void test_an_image_without_the_option_has_no_fault_command(void)
{
    CHECK(command_named("test fault") == NULL);
}
#endif

int main(void)
{
#ifdef CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND
    test_the_fault_command_has_the_permission_of_reboot_and_the_serial_channel_only();
    test_the_fault_command_answers_and_then_raises_one_fatal_error();
    test_an_answer_that_is_lost_causes_no_fatal_error();
#else
    test_an_image_without_the_option_has_no_fault_command();
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
    test_the_reports_of_the_update_agent_reach_the_interlock();
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS
    test_an_update_prevents_the_alarm_of_ssh_and_does_not_end_it();
#endif
    test_the_status_shows_ssh_only_in_an_image_with_it();
    test_the_status_shows_a_late_channel();
    test_the_policy_gives_crux_reboot_its_reason();
    test_the_help_of_a_factory_reset_fits_the_image();
    test_an_accepted_factory_reset_says_so();
    test_a_lost_answer_fails_the_command();
    test_a_refused_factory_reset_never_answers_that_a_restart_follows();
    test_a_factory_reset_that_is_not_taken_speaks_of_that_request_only();
    test_a_plain_restart_asks_for_no_factory_reset();
    test_a_restart_waits_for_a_save_of_the_network_settings();
    printf("supervision_commands: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
