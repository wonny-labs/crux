/* SPDX-License-Identifier: Apache-2.0 */

/* The health verdict and the trial deadline of a test image (specification section 6.1; criterion
 * 25), run against a fake image state port. Plain C, no Crux or Zephyr include.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "device_state.h"
#include "image_state_port.h"
#include "image_trial.h"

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

#define BIT(service) (1u << (service))

/* Trial deadline and stable period of these tests, in milliseconds of the monotonic clock. */
#define DEADLINE_MS ((uint64_t)600000u)
#define STABLE_MS ((uint64_t)60000u)

/* --- the fake image state port --- */

static struct {
    image_state_t state;
    int reads;
    int confirms;
    int resets;
    bool confirm_fails;
    bool reset_fails;
    image_return_t can_return;
} fake;

static void fake_reset(image_state_t state)
{
    memset(&fake, 0, sizeof fake);
    fake.state = state;
    fake.can_return = IMAGE_RETURN_POSSIBLE;
}

image_state_t crux_framework_image_port_read(void)
{
    fake.reads++;
    return fake.state;
}

bool crux_framework_image_port_confirm(void)
{
    fake.confirms++;
    if (fake.confirm_fails) {
        return false;
    }
    fake.state = IMAGE_STATE_CONFIRMED;
    return true;
}

bool crux_framework_image_port_request_reset(void)
{
    fake.resets++;
    return !fake.reset_fails;
}

image_return_t crux_framework_image_port_can_return(void)
{
    return fake.can_return;
}

/* --- helpers --- */

/* Every condition of the verdict holds, with the application running; both device management
 * services are in the build and started. */
static image_health_inputs_t healthy(void)
{
    image_health_inputs_t inputs;

    memset(&inputs, 0, sizeof inputs);
    inputs.device = CRUX_FRAMEWORK_DEVICE_OPERATIONAL;
    for (int service = 0; service < SERVICE_COUNT; service++) {
        inputs.health[service] = SERVICE_HEALTHY;
    }
    inputs.application = APP_RUNNING;
    inputs.configuration_compatible = true;
    return inputs;
}

static image_trial_t trial_new(void)
{
    image_trial_t trial;
    const image_trial_config_t config = {.deadline_ms = DEADLINE_MS, .stable_period_ms = STABLE_MS};

    CHECK(crux_framework_image_trial_init(&trial, &config));
    return trial;
}

/* --- the verdict --- */

static void test_the_verdict_needs_the_stable_period_not_uptime_alone(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 1000u));
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 1000u + STABLE_MS - 1u));
    CHECK(crux_framework_image_trial_verdict(&trial, &inputs, 1000u + STABLE_MS));
}

static void test_each_condition_keeps_the_verdict_not_healthy(void)
{
    image_health_inputs_t inputs;
    image_trial_t trial;

    /* The device is not operational. */
    static const crux_framework_device_state_t states[] = {CRUX_FRAMEWORK_DEVICE_STARTING,
                                                           CRUX_FRAMEWORK_DEVICE_DEGRADED,
                                                           CRUX_FRAMEWORK_DEVICE_RECOVERY};
    for (size_t i = 0; i < sizeof states / sizeof states[0]; i++) {
        trial = trial_new();
        inputs = healthy();
        inputs.device = states[i];
        CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 0u));
        CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS * 2u));
    }

    /* A start prerequisite is not healthy. */
    static const service_health_t not_healthy[] = {SERVICE_DEGRADED, SERVICE_FAILED,
                                                   SERVICE_ABSENT};
    for (size_t i = 0; i < sizeof not_healthy / sizeof not_healthy[0]; i++) {
        trial = trial_new();
        inputs = healthy();
        inputs.prerequisites = BIT(SERVICE_STORAGE);
        inputs.health[SERVICE_STORAGE] = not_healthy[i];
        CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 0u));
        CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS * 2u));
    }

    /* A device management service of the build did not start. */
    static const service_id_t management[] = {SERVICE_WEB, SERVICE_COMMAND_LINE};
    for (size_t i = 0; i < sizeof management / sizeof management[0]; i++) {
        trial = trial_new();
        inputs = healthy();
        inputs.health[management[i]] = SERVICE_FAILED;
        CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 0u));
        CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS * 2u));
    }

    /* The configuration did not load with a compatible version. */
    trial = trial_new();
    inputs = healthy();
    inputs.configuration_compatible = false;
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 0u));
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS * 2u));

    /* The application is not running. */
    static const app_state_t applications[] = {APP_NOT_INITIALISED, APP_INITIALISED, APP_HELD,
                                               APP_STOPPED, APP_FAULT};
    for (size_t i = 0; i < sizeof applications / sizeof applications[0]; i++) {
        trial = trial_new();
        inputs = healthy();
        inputs.application = applications[i];
        CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 0u));
        CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS * 2u));
    }
}

static void test_a_degraded_management_service_has_started(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    /* Some command line transports started: the service has started (section 4.7). */
    inputs.health[SERVICE_COMMAND_LINE] = SERVICE_DEGRADED;
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 0u));
    CHECK(crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS));
}

static void test_a_service_that_is_not_a_prerequisite_does_not_count(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    /* Time is degraded and not a prerequisite; the device is still operational. */
    inputs.health[SERVICE_TIME] = SERVICE_DEGRADED;
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 0u));
    CHECK(crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS));
}

static void test_the_base_image_needs_no_stable_period(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    inputs.application = APP_ABSENT;
    CHECK(crux_framework_image_trial_verdict(&trial, &inputs, 0u));
}

static void test_an_operator_stop_restarts_the_stable_period(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 0u));
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS - 1000u));

    /* An operator stops the application: the verdict stays not healthy while it is stopped. */
    inputs.application = APP_STOPPED;
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS - 500u));
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS * 3u));

    /* Started again, it needs the whole stable period again. */
    inputs.application = APP_RUNNING;
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS * 4u));
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS * 5u - 1u));
    CHECK(crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS * 5u));
}

static void test_an_operator_stop_after_a_healthy_verdict_keeps_it_not_healthy(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 0u));
    CHECK(crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS));
    inputs.application = APP_STOPPED;
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS + 1u));
}

/* The application stops and starts between two polls: both see it running. */
static void test_a_restart_between_two_polls_starts_the_stable_period_again(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    inputs.application_starts = 1u;
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 0u));
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS - 500u));
    inputs.application_starts = 2u;
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS));
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 2u * STABLE_MS - 1u));
    CHECK(crux_framework_image_trial_verdict(&trial, &inputs, 2u * STABLE_MS));
}

static void test_the_verdict_refuses_a_null_argument(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();
    const image_trial_config_t config = {.deadline_ms = DEADLINE_MS, .stable_period_ms = STABLE_MS};

    CHECK(!crux_framework_image_trial_verdict(NULL, &inputs, STABLE_MS));
    CHECK(!crux_framework_image_trial_verdict(&trial, NULL, STABLE_MS));
    CHECK(!crux_framework_image_trial_init(NULL, &config));
    CHECK(!crux_framework_image_trial_init(&trial, NULL));
    CHECK(crux_framework_image_trial_poll(NULL, &inputs, 0u) == IMAGE_TRIAL_NONE);
    CHECK(crux_framework_image_trial_poll(&trial, NULL, 0u) == IMAGE_TRIAL_NONE);
}

/* The file area and SSH have no health entry, and they are the path of the next update. */
static void test_a_management_step_that_failed_keeps_the_verdict_not_healthy(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    inputs.management_step_failed = true;
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, 0u));
    CHECK(!crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS));
    inputs.management_step_failed = false;
    CHECK(crux_framework_image_trial_verdict(&trial, &inputs, STABLE_MS));
}

static bool unmet(const image_trial_t *trial, const image_health_inputs_t *inputs, uint64_t now_ms,
                  const char *expected)
{
    const char *found = crux_framework_image_trial_unmet(trial, inputs, now_ms);

    return expected == NULL ? found == NULL : found != NULL && strcmp(found, expected) == 0;
}

/* The log names what kept the image from being healthy. */
static void test_the_first_unmet_condition_has_a_name(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    (void)crux_framework_image_trial_verdict(&trial, &inputs, 1000u);
    CHECK(unmet(&trial, &inputs, 1000u + STABLE_MS, NULL));
    CHECK(unmet(&trial, &inputs, 1000u + STABLE_MS - 1u, "application"));

    inputs.application_stopping = true;
    CHECK(unmet(&trial, &inputs, 1000u + STABLE_MS, "application stopping"));
    inputs.configuration_compatible = false;
    CHECK(unmet(&trial, &inputs, 1000u + STABLE_MS, "configuration"));
    inputs.management_step_failed = true;
    CHECK(unmet(&trial, &inputs, 1000u + STABLE_MS, "device management"));
    inputs.management_step_failed = false;
    inputs.health[SERVICE_WEB] = SERVICE_FAILED;
    CHECK(unmet(&trial, &inputs, 1000u + STABLE_MS, "device management"));
    inputs.prerequisites = BIT(SERVICE_STORAGE);
    inputs.health[SERVICE_STORAGE] = SERVICE_FAILED;
    CHECK(unmet(&trial, &inputs, 1000u + STABLE_MS, "start prerequisite"));
    inputs.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    CHECK(unmet(&trial, &inputs, 1000u + STABLE_MS, "device state"));
    inputs.fault_latched = true;
    CHECK(unmet(&trial, &inputs, 1000u + STABLE_MS, "latched fault"));

    /* It only looks: asking does not start the stable period. */
    trial = trial_new();
    inputs = healthy();
    CHECK(unmet(&trial, &inputs, 0u, "application"));
    CHECK(unmet(&trial, &inputs, STABLE_MS * 2u, "application"));
    CHECK(unmet(NULL, &inputs, 0u, "device state"));
    CHECK(unmet(&trial, NULL, 0u, "device state"));
}

/* --- the trial with the port --- */

static void test_a_healthy_verdict_leads_to_confirmation(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS - 1u) == IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 0);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS) == IMAGE_TRIAL_CONFIRMED);
    CHECK(fake.confirms == 1);
    CHECK(fake.resets == 0);

    /* Confirmed once: later polls, even past the deadline or unhealthy, do nothing more. */
    inputs.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS * 2u) ==
          IMAGE_TRIAL_CONFIRMED);
    CHECK(fake.confirms == 1);
    CHECK(fake.resets == 0);
    CHECK(fake.reads == 1);
}

static void test_a_verdict_not_healthy_by_the_deadline_requests_a_planned_reset(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    inputs.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS - 1u) ==
          IMAGE_TRIAL_WAITING);
    CHECK(fake.resets == 0);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS) ==
          IMAGE_TRIAL_RESET_REQUESTED);
    CHECK(fake.resets == 1);
    CHECK(fake.confirms == 0);

    /* Requested once; a later healthy verdict confirms nothing. */
    inputs = healthy();
    inputs.application = APP_ABSENT;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS + 1u) ==
          IMAGE_TRIAL_RESET_REQUESTED);
    CHECK(fake.resets == 1);
    CHECK(fake.confirms == 0);
}

/* The supervisor stops feeding and the device state keeps its last value, so only the latch tells
 * that the watchdog is about to reset the image. */
static void test_a_latched_fault_confirms_nothing(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    inputs.fault_latched = true;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS) == IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 0);

    /* Without an application there is no stable period, and the latch counts all the same. */
    trial = trial_new();
    fake_reset(IMAGE_STATE_TEST);
    inputs.application = APP_ABSENT;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 0);
}

/* The application's state stays running until its stop has returned. */
static void test_a_stop_in_progress_confirms_nothing(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    inputs.application_stopping = true;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS) == IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 0);
    inputs.application = APP_FAULT;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS + 500u) ==
          IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 0);
}

static void test_a_healthy_verdict_at_the_deadline_confirms(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS - STABLE_MS) ==
          IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS) == IMAGE_TRIAL_CONFIRMED);
    CHECK(fake.resets == 0);
}

/* The reboot thread was busy across the deadline: nobody saw a healthy image in time. */
static void test_a_first_healthy_verdict_after_the_deadline_confirms_nothing(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    inputs.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS - 1u) ==
          IMAGE_TRIAL_WAITING);
    inputs.device = CRUX_FRAMEWORK_DEVICE_OPERATIONAL;
    fake.reset_fails = true;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS + 1u) ==
          IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 0);
    CHECK(fake.resets == 1);

    /* A reset that has to wait changes nothing about that. */
    fake.reset_fails = false;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS + 1000u) ==
          IMAGE_TRIAL_RESET_REQUESTED);
    CHECK(fake.confirms == 0);
    CHECK(fake.resets == 2);
}

/* Healthy in time, but not confirmed then: a later try may confirm while the image stays healthy.
 */
static void test_an_image_that_was_healthy_in_time_is_confirmed_later(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    fake.confirm_fails = true;
    fake.reset_fails = true;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS - 1u) ==
          IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS + 1u) ==
          IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 2);
    fake.confirm_fails = false;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS + 2u) ==
          IMAGE_TRIAL_CONFIRMED);

    /* Once it was unhealthy after the deadline, it is too late. */
    trial = trial_new();
    fake_reset(IMAGE_STATE_TEST);
    fake.confirm_fails = true;
    fake.reset_fails = true;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS) == IMAGE_TRIAL_WAITING);
    inputs.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS + 1u) ==
          IMAGE_TRIAL_WAITING);
    inputs.device = CRUX_FRAMEWORK_DEVICE_OPERATIONAL;
    fake.confirm_fails = false;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS + 2u) ==
          IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 1);
}

/* With nothing to return to there is no reset, so a late healthy verdict is worth a confirmation.
 */
/* The previous image could not be looked at yet, so a late image is not confirmed on a guess. */
static void test_a_late_healthy_image_waits_while_the_return_is_not_known(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    fake.reset_fails = true;
    fake.can_return = IMAGE_RETURN_UNKNOWN;
    inputs.application = APP_ABSENT;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS + 1u) ==
          IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 0);
    fake.can_return = IMAGE_RETURN_IMPOSSIBLE;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS + 501u) ==
          IMAGE_TRIAL_CONFIRMED);
    CHECK(fake.confirms == 1);
}

static void test_a_late_healthy_image_with_nothing_to_return_to_is_confirmed(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    fake.can_return = IMAGE_RETURN_IMPOSSIBLE;
    fake.reset_fails = true;
    inputs.application = APP_ABSENT;
    inputs.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS) == IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 0);
    inputs.device = CRUX_FRAMEWORK_DEVICE_OPERATIONAL;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS + 1u) ==
          IMAGE_TRIAL_CONFIRMED);
}

static void test_an_operator_stopped_application_runs_into_the_deadline(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    inputs.application = APP_STOPPED;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS) == IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS - 1u) ==
          IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 0);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS) ==
          IMAGE_TRIAL_RESET_REQUESTED);
    CHECK(fake.confirms == 0);
    CHECK(fake.resets == 1);
}

static void test_a_build_without_web_management_is_confirmed_on_the_same_conditions(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    inputs.health[SERVICE_WEB] = SERVICE_ABSENT;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS - 1u) == IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS) == IMAGE_TRIAL_CONFIRMED);
    CHECK(fake.confirms == 1);

    /* Without web management, the same conditions still keep the verdict not healthy. */
    trial = trial_new();
    fake_reset(IMAGE_STATE_TEST);
    inputs.configuration_compatible = false;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS) ==
          IMAGE_TRIAL_RESET_REQUESTED);
    CHECK(fake.confirms == 0);

    /* Without any device management service as well. */
    trial = trial_new();
    fake_reset(IMAGE_STATE_TEST);
    inputs = healthy();
    inputs.health[SERVICE_WEB] = SERVICE_ABSENT;
    inputs.health[SERVICE_COMMAND_LINE] = SERVICE_ABSENT;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS) == IMAGE_TRIAL_CONFIRMED);
}

static void test_a_confirmed_image_or_an_unknown_state_has_no_trial(void)
{
    static const image_state_t states[] = {IMAGE_STATE_CONFIRMED, IMAGE_STATE_UNKNOWN};

    for (size_t i = 0; i < sizeof states / sizeof states[0]; i++) {
        image_trial_t trial = trial_new();
        image_health_inputs_t inputs = healthy();

        fake_reset(states[i]);
        inputs.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
        CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_NONE);
        CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS * 2u) ==
              IMAGE_TRIAL_NONE);
        inputs = healthy();
        CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS * 3u) ==
              IMAGE_TRIAL_NONE);
        CHECK(fake.confirms == 0);
        CHECK(fake.resets == 0);
        /* The state is read once per boot. */
        CHECK(fake.reads == 1);
    }
}

static void test_a_failed_confirmation_is_retried_until_the_deadline(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    fake.confirm_fails = true;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS) == IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 1);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS + 1000u) ==
          IMAGE_TRIAL_WAITING);
    CHECK(fake.confirms == 2);

    /* An image that is still not confirmed at the deadline is not kept running unconfirmed. */
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS) ==
          IMAGE_TRIAL_RESET_REQUESTED);
    CHECK(fake.resets == 1);

    /* A confirmation that succeeds on a retry ends the trial. */
    trial = trial_new();
    fake_reset(IMAGE_STATE_TEST);
    fake.confirm_fails = true;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, 0u) == IMAGE_TRIAL_WAITING);
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS) == IMAGE_TRIAL_WAITING);
    fake.confirm_fails = false;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, STABLE_MS + 1000u) ==
          IMAGE_TRIAL_CONFIRMED);
    CHECK(fake.confirms == 2);
}

static void test_a_failed_reset_request_is_retried(void)
{
    image_trial_t trial = trial_new();
    image_health_inputs_t inputs = healthy();

    fake_reset(IMAGE_STATE_TEST);
    fake.reset_fails = true;
    inputs.configuration_compatible = false;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS) == IMAGE_TRIAL_WAITING);
    CHECK(fake.resets == 1);
    fake.reset_fails = false;
    CHECK(crux_framework_image_trial_poll(&trial, &inputs, DEADLINE_MS + 1000u) ==
          IMAGE_TRIAL_RESET_REQUESTED);
    CHECK(fake.resets == 2);
    CHECK(fake.confirms == 0);
}

static void test_the_phase_names(void)
{
    CHECK(strcmp(crux_framework_image_trial_phase_name(IMAGE_TRIAL_NONE), "none") == 0);
    CHECK(strcmp(crux_framework_image_trial_phase_name(IMAGE_TRIAL_WAITING), "waiting") == 0);
    CHECK(strcmp(crux_framework_image_trial_phase_name(IMAGE_TRIAL_CONFIRMED), "confirmed") == 0);
    CHECK(strcmp(crux_framework_image_trial_phase_name(IMAGE_TRIAL_RESET_REQUESTED),
                 "reset-requested") == 0);
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange): deliberate out-of-range value
    CHECK(strcmp(crux_framework_image_trial_phase_name((image_trial_phase_t)99), "unknown") == 0);
}

int main(void)
{
    test_the_verdict_needs_the_stable_period_not_uptime_alone();
    test_each_condition_keeps_the_verdict_not_healthy();
    test_a_degraded_management_service_has_started();
    test_a_service_that_is_not_a_prerequisite_does_not_count();
    test_the_base_image_needs_no_stable_period();
    test_an_operator_stop_restarts_the_stable_period();
    test_an_operator_stop_after_a_healthy_verdict_keeps_it_not_healthy();
    test_a_restart_between_two_polls_starts_the_stable_period_again();
    test_the_verdict_refuses_a_null_argument();
    test_a_management_step_that_failed_keeps_the_verdict_not_healthy();
    test_the_first_unmet_condition_has_a_name();
    test_a_healthy_verdict_leads_to_confirmation();
    test_a_verdict_not_healthy_by_the_deadline_requests_a_planned_reset();
    test_a_latched_fault_confirms_nothing();
    test_a_stop_in_progress_confirms_nothing();
    test_a_healthy_verdict_at_the_deadline_confirms();
    test_a_first_healthy_verdict_after_the_deadline_confirms_nothing();
    test_an_image_that_was_healthy_in_time_is_confirmed_later();
    test_a_late_healthy_image_waits_while_the_return_is_not_known();
    test_a_late_healthy_image_with_nothing_to_return_to_is_confirmed();
    test_an_operator_stopped_application_runs_into_the_deadline();
    test_a_build_without_web_management_is_confirmed_on_the_same_conditions();
    test_a_confirmed_image_or_an_unknown_state_has_no_trial();
    test_a_failed_confirmation_is_retried_until_the_deadline();
    test_a_failed_reset_request_is_retried();
    test_the_phase_names();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
