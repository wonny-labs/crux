/* SPDX-License-Identifier: Apache-2.0 */

/* The start of the update agent in a framework image (framework/src/update_start.h), against fakes
 * of the agent, the security events and Logging: the grants of the roles, what the start logs, and
 * the event that says what became of the last update. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "management_policy.h"
#include "management_port.h"
#include "update_start.h"

#include <crux/logging.h>
#include <crux/security_event.h>
#include <crux/time.h>
#include <crux/update_agent.h>
#include <crux/update_agent_cli.h>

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

static struct {
    crux_update_result_t started;
    crux_update_result_t read;
    crux_update_status_t status;
    crux_update_config_t config;
    int starts;
    int events;
    crux_security_event_t event;
    char subject[32];
    crux_log_level_t level;
    char logged[512];
} fake;

crux_update_result_t crux_update_start(const crux_update_config_t *config)
{
    fake.starts++;
    fake.config = *config;
    return fake.started;
}

crux_update_result_t crux_update_status_get(crux_update_status_t *status)
{
    *status = fake.status;
    return fake.read;
}

crux_update_result_t crux_update_reset_prepare(void)
{
    return CRUX_UPDATE_OK;
}

void crux_update_reset_abandon(void)
{
}

crux_status_t crux_monotonic_now(crux_monotonic_time_t *out)
{
    out->private_ns = 0;
    return CRUX_OK;
}

void crux_security_event_emit(const crux_security_event_t *event)
{
    fake.events++;
    fake.event = *event;
    (void)snprintf(fake.subject, sizeof fake.subject, "%s",
                   event->subject == NULL ? "" : event->subject);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the contract fixes this signature.
crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    const size_t length = strlen(fake.logged);

    (void)tag;
    fake.level = level;
    (void)snprintf(&fake.logged[length], sizeof fake.logged - length, "%s\n", text);
    return CRUX_OK;
}

static void start(crux_update_state_t state, crux_image_outcome_t outcome)
{
    static const crux_update_config_t config = {.header_size = 512u, .load_address = 0x80000000u};

    fake.status.state = state;
    fake.status.outcome = outcome;
    crux_framework_update_start(&config, 60000u);
}

static void reset(void)
{
    memset(&fake, 0, sizeof fake);
}

/* The permission texts are those that the commands check. */
static void test_the_permissions_are_those_of_the_commands(void)
{
    CHECK(strcmp(UPDATE_PERMISSION_INSTALL, CRUX_UPDATE_PERMISSION_INSTALL) == 0);
    CHECK(strcmp(UPDATE_PERMISSION_READ, CRUX_UPDATE_PERMISSION_READ) == 0);
}

static bool granted(const char *name, const char *permission)
{
    const management_policy_t *policy = crux_framework_mgmt_policy_get();
    const char *added[UPDATE_GRANTS];

    for (size_t index = 0; index < policy->role_count; index++) {
        if (strcmp(policy->roles[index].name, name) != 0) {
            continue;
        }
        const size_t count = crux_framework_mgmt_grants_for(
            &policy->roles[index], crux_framework_update_grants, UPDATE_GRANTS, added);

        for (size_t at = 0; at < count; at++) {
            if (strcmp(added[at], permission) == 0) {
                return true;
            }
        }
        return false;
    }
    CHECK(!"the policy has the role");
    return false;
}

/* Only the administrator changes the firmware; the read-only role sees the update status. */
static void test_the_read_only_role_may_not_install(void)
{
    CHECK(granted(MANAGEMENT_ROLE_ADMINISTRATOR, CRUX_UPDATE_PERMISSION_INSTALL));
    CHECK(granted(MANAGEMENT_ROLE_ADMINISTRATOR, CRUX_UPDATE_PERMISSION_READ));
    CHECK(granted("read-only", CRUX_UPDATE_PERMISSION_READ));
    CHECK(!granted("read-only", CRUX_UPDATE_PERMISSION_INSTALL));
    CHECK(MANAGEMENT_PORT_GRANTS_MAX == 9u); /* application 3, network settings 3, updates 3 */
}

static void test_the_agent_gets_the_configuration_of_the_build(void)
{
    reset();
    start(CRUX_UPDATE_STATE_IDLE, CRUX_IMAGE_OUTCOME_NONE);
    CHECK(fake.starts == 1 && fake.config.header_size == 512u &&
          fake.config.load_address == 0x80000000u);
    CHECK(fake.events == 0);
    CHECK(strcmp(fake.logged, "update agent started\n") == 0 && fake.level == CRUX_LOG_INFO);
}

/* A failed start refuses nothing, records no outcome and is in the log. */
static void test_a_failed_start_is_logged(void)
{
    reset();
    fake.started = CRUX_UPDATE_ERR_NOT_READY;
    start(CRUX_UPDATE_STATE_UNAVAILABLE, CRUX_IMAGE_OUTCOME_REVERTED);
    CHECK(fake.events == 0);
    CHECK(strcmp(fake.logged, "update agent not started result=-2: the update commands answer that "
                              "it is not ready\n") == 0);
    CHECK(fake.level == CRUX_LOG_ERROR);
}

static bool recorded(crux_security_event_result_t result, const char *subject)
{
    return fake.events == 1 && fake.event.id == CRUX_SECURITY_EVENT_ID_UPDATE_OUTCOME &&
           fake.event.result == result && strcmp(fake.subject, subject) == 0 &&
           fake.event.user == NULL && fake.event.channel == 0u && fake.event.source_length == 0u;
}

/* The outcomes of docs/security-event-contract.md, "From the update agent port". */
static void test_the_outcome_is_recorded(void)
{
    reset();
    start(CRUX_UPDATE_STATE_TESTING, CRUX_IMAGE_OUTCOME_TESTING);
    CHECK(recorded(CRUX_SECURITY_EVENT_OK, "testing"));
    CHECK(strstr(fake.logged, "on trial") != NULL && fake.level == CRUX_LOG_WARN);

    /* An image on trial that no attempt record names is on trial all the same. */
    reset();
    start(CRUX_UPDATE_STATE_TESTING, CRUX_IMAGE_OUTCOME_NONE);
    CHECK(recorded(CRUX_SECURITY_EVENT_OK, "testing"));

    reset();
    start(CRUX_UPDATE_STATE_OUTCOME, CRUX_IMAGE_OUTCOME_NOT_BOOTED);
    CHECK(recorded(CRUX_SECURITY_EVENT_FAILED, "not_booted"));
    CHECK(strstr(fake.logged, "was not booted") != NULL && fake.level == CRUX_LOG_WARN);

    reset();
    start(CRUX_UPDATE_STATE_OUTCOME, CRUX_IMAGE_OUTCOME_REVERTED);
    CHECK(recorded(CRUX_SECURITY_EVENT_FAILED, "reverted"));
    CHECK(strstr(fake.logged, "was reverted") != NULL && fake.level == CRUX_LOG_WARN);

    /* A confirmed update is no news: its confirmation has an event of its own. */
    reset();
    start(CRUX_UPDATE_STATE_OUTCOME, CRUX_IMAGE_OUTCOME_CONFIRMED);
    CHECK(fake.events == 0);
}

static void test_a_lost_attempt_record_and_an_unread_status_are_logged(void)
{
    reset();
    fake.status.record_lost = true;
    start(CRUX_UPDATE_STATE_IDLE, CRUX_IMAGE_OUTCOME_NONE);
    CHECK(fake.events == 0);
    CHECK(strstr(fake.logged, "attempt record") != NULL && fake.level == CRUX_LOG_WARN);

    reset();
    fake.read = CRUX_UPDATE_ERR_BUSY;
    start(CRUX_UPDATE_STATE_OUTCOME, CRUX_IMAGE_OUTCOME_REVERTED);
    CHECK(fake.events == 0);
    CHECK(strstr(fake.logged, "outcome") != NULL && fake.level == CRUX_LOG_ERROR);
}

/* What a restart that nobody asked for must not decide: the end of a trial, and when an installed
 * image starts. */
static void test_what_an_update_keeps_from_an_unasked_restart(void)
{
    static const struct {
        crux_update_state_t state;
        const char *reason;
    } cases[] = {
        /* The running image can be on trial, and nobody knows. */
        {CRUX_UPDATE_STATE_NOT_STARTED, "the state of the running image is not known"},
        {CRUX_UPDATE_STATE_UNAVAILABLE, "the state of the running image is not known"},
        {CRUX_UPDATE_STATE_IDLE, NULL},
        {CRUX_UPDATE_STATE_OUTCOME, NULL},
        {CRUX_UPDATE_STATE_FAILED, NULL},
        /* An operation that runs is for the interlock, which knows when it hangs. */
        {CRUX_UPDATE_STATE_BODY_WRITTEN, NULL},
        {CRUX_UPDATE_STATE_TESTING, "a new image is on trial"},
        {CRUX_UPDATE_STATE_WAITING_RESET, "an installed update waits for a restart"},
    };

    reset();
    for (size_t index = 0; index < sizeof cases / sizeof cases[0]; index++) {
        fake.status.state = cases[index].state;
        const char *reason = crux_framework_update_holds_reset();

        CHECK((reason == NULL) == (cases[index].reason == NULL));
        CHECK(reason == NULL || cases[index].reason == NULL ||
              strcmp(reason, cases[index].reason) == 0);
    }
    /* A state that cannot be read now: ask again later. */
    reset();
    fake.read = CRUX_UPDATE_ERR_BUSY;
    CHECK(crux_framework_update_holds_reset() != NULL);
}

int main(void)
{
    test_the_permissions_are_those_of_the_commands();
    test_the_read_only_role_may_not_install();
    test_the_agent_gets_the_configuration_of_the_build();
    test_a_failed_start_is_logged();
    test_the_outcome_is_recorded();
    test_a_lost_attempt_record_and_an_unread_status_are_logged();
    test_what_an_update_keeps_from_an_unasked_restart();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
