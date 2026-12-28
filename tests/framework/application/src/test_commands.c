/* SPDX-License-Identifier: Apache-2.0 */

/* The commands scenario of the framework on native_sim (specification section 3.2): a product
 * module, pump, adds two commands to the serial command line with a record and no call
 * (pump_record.c). One run, four boots of the fixture application (../fixture), with a safe-mode
 * threshold of one fault reset. Each boot checks what the two commands answer in one or more
 * states, and prints what the console harness of testcase.yaml matches, in order:
 *
 *   1. Running: help lists the commands beside the framework's, and both run. The read-only role
 * may show and does not know pump start. After an operator stop pump show still runs and pump start
 *      answers "service unavailable"; after an operator start both run again. After a reported
 * fault the registrations are released and both answer "service unavailable". Then the reboot
 * command.
 *   2. stop returns an error: from the latched fault until the watchdog restarts the image, both
 *      answer "service unavailable".
 *   3. Safe mode: init does not run, both answer "service unavailable", and the framework's status
 *      command runs. The recovery exit command restarts the image.
 *   4. init fails: both answer "service unavailable", and the framework's status command runs. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/access.h>
#include <crux/app.h>
/* Test-only: Crux's session creation for channel adapters, which no product includes, so that this
 * test can make an account of the read-only role (CMakeLists.txt). */
#include <crux_access_adapter.h>
#include <zephyr/kernel.h>

#include "fixture.h"
#include "pump.h"
#include "scenario.h"

#define USER "operator"
#define PASSWORD "commands scenario password"
#define READER "reader"
#define READER_PASSWORD "commands scenario reader"
#define READER_ROLE "read-only"
#define UNAVAILABLE "service unavailable"
#define SHOWN "the pump is ready"
#define STARTED "the pump will run"
#define WAIT_STEP_MS 100
#define WAIT_STEPS 100

static void fail(const char *what)
{
    char text[160];

    (void)snprintf(text, sizeof text, "commands scenario FAILED: %s", what);
    scenario_say(text);
}

static void say(const char *what)
{
    char text[160];

    (void)snprintf(text, sizeof text, "commands scenario: %s", what);
    scenario_say(text);
}

static bool expect(const char *text)
{
    if (!scenario_console_expect(text)) {
        fail(text);
        return false;
    }
    return true;
}

/* Type each answer after its prompt. */
static bool answer(const char *const (*steps)[2], size_t count)
{
    for (size_t index = 0; index < count; index++) {
        if (!expect(steps[index][0])) {
            return false;
        }
        scenario_console_type(steps[index][1]);
    }
    return true;
}

/* Log in on the serial command line. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
static bool login(const char *user, const char *password)
{
    const char *const steps[][2] = {{"login: ", user}, {"password: ", password}};

    return answer(steps, 2u) && expect("> ");
}

/* Make the first account, the administrator's, and log in with it. */
static bool setup_and_login(void)
{
    static const char *const steps[][2] = {
        {"login: ", "!setup"},
        {"new user: ", USER},
        {"password: ", PASSWORD},
        {"repeat: ", PASSWORD},
    };

    return answer(steps, 4u) && expect("account created") && login(USER, PASSWORD);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
static bool relogin(const char *user, const char *password)
{
    scenario_console_type("logout");
    return login(user, password);
}

/* Make the read-only account through Crux Access, in the administrator's name. */
static bool reader_created(void)
{
    const crux_access_origin_t origin = {CRUX_ACCESS_CHANNEL_SERIAL, {0}, 0u};
    crux_access_session_t session = {0u};
    uint32_t retry_after_ms = 0u;

    if (crux_access_login_password(USER, PASSWORD, strlen(PASSWORD), &origin, &session,
                                   &retry_after_ms) != CRUX_ACCESS_OK) {
        fail("the administrator's login for the read-only account");
        return false;
    }
    const crux_access_result_t created = crux_access_account_create(
        session, READER, READER_ROLE, READER_PASSWORD, strlen(READER_PASSWORD));

    crux_access_logout(&session);
    if (created != CRUX_ACCESS_OK) {
        fail("the read-only account");
        return false;
    }
    return true;
}

/* A command whose output holds reply, and the prompt after it. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
static bool command(const char *line, const char *reply)
{
    scenario_console_type(line);
    return expect(reply) && expect("> ");
}

/* pump show and pump start answer these texts, and the handler of pump start ran only when it
 * answered itself. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
static bool pump_answers(const char *show, const char *start)
{
    const unsigned before = pump_start_requests();
    const unsigned expected = before + (strcmp(start, STARTED) == 0 ? 1u : 0u);

    if (!command("pump show", show) || !command("pump start", start)) {
        return false;
    }
    if (pump_start_requests() != expected) {
        fail("the requests of pump start");
        return false;
    }
    return true;
}

static bool count_reaches(unsigned (*count)(void), unsigned value)
{
    for (int step = 0; step < WAIT_STEPS; step++) {
        if (count() >= value) {
            return true;
        }
        k_msleep(WAIT_STEP_MS);
    }
    fail("a count of the fixture");
    return false;
}

/* Wait until the status command shows this state of the application. */
static bool application_is(const char *state)
{
    char shown[128];

    (void)snprintf(shown, sizeof shown,
                   "{\"name\":\"device.application\",\"status\":\"ok\",\"type\":\"text\","
                   "\"value\":\"%s\"}",
                   state);
    for (int step = 0; step < WAIT_STEPS; step++) {
        scenario_console_type("status");
        const int found = scenario_console_expect_either(shown, "> ");

        if (found == 1) {
            return expect("> ");
        }
        if (found == 0) {
            break;
        }
        k_msleep(WAIT_STEP_MS);
    }
    fail("the state of the application");
    return false;
}

static void start_or_fail(fixture_behaviour_t behaviour)
{
    if (crux_framework_start(fixture_descriptor(behaviour)) != CRUX_FRAMEWORK_OK) {
        fail("the start function");
    }
}

/* Boot 1. */
static void running_stopped_and_released(void)
{
    start_or_fail(FIXTURE_NORMAL);
    if (!setup_and_login() || !application_is("running")) {
        return;
    }
    scenario_console_type("help");
    if (!expect("application stop") || !expect("pump show") || !expect("pump start") ||
        !expect("> ")) {
        return;
    }
    say("help lists the commands of the framework and of the pump");
    if (!pump_answers(SHOWN, STARTED)) {
        return;
    }
    say("running: show and start run");

    if (!reader_created() || !relogin(READER, READER_PASSWORD) ||
        !pump_answers(SHOWN, "unknown command") || !relogin(USER, PASSWORD)) {
        return;
    }
    say("read-only account: show runs, start is unknown");

    if (!command("application stop", "application stop requested") || !application_is("stopped") ||
        !pump_answers(SHOWN, UNAVAILABLE)) {
        return;
    }
    say("stopped: show runs, start unavailable");
    if (!command("application start", "application start requested") ||
        !application_is("running") || !pump_answers(SHOWN, STARTED)) {
        return;
    }
    say("started again: show and start run");

    fixture_report_fault();
    if (!application_is("fault") || !pump_answers(UNAVAILABLE, UNAVAILABLE)) {
        return;
    }
    say("released after a reported fault: show and start unavailable");
    if (command("reboot", "restart requested")) {
        say("restart requested");
    }
}

/* Boot 2. The simulated watchdog restarts the image 2 s after the last feed, in simulated time, and
 * the two commands take a few milliseconds of it. */
static void fault_latched(void)
{
    start_or_fail(FIXTURE_STOP_FAILS);
    if (!setup_and_login() || !application_is("running") || !pump_answers(SHOWN, STARTED) ||
        !command("application stop", "application stop requested") ||
        !count_reaches(fixture_stops, 1u)) {
        return;
    }
    k_msleep(WAIT_STEP_MS);
    if (pump_answers(UNAVAILABLE, UNAVAILABLE)) {
        say("fault latched: show and start unavailable");
    }
}

/* Boot 3. */
static void safe_mode(void)
{
    start_or_fail(FIXTURE_NORMAL);
    if (!setup_and_login() || !pump_answers(UNAVAILABLE, UNAVAILABLE)) {
        return;
    }
    if (fixture_inits() != 0u ||
        !command("status", "{\"name\":\"device.safe_mode\",\"status\":\"ok\",\"type\":\"bool\","
                           "\"value\":true}")) {
        fail("safe mode");
        return;
    }
    say("safe mode: show and start unavailable, status runs");
    if (command("recovery exit", "restart requested")) {
        say("restart requested");
    }
}

/* Boot 4. */
static void init_failed(void)
{
    start_or_fail(FIXTURE_INIT_FAILS);
    if (!setup_and_login() || !application_is("fault") || !pump_answers(UNAVAILABLE, UNAVAILABLE)) {
        return;
    }
    say("init failed: show and start unavailable, status runs");
    scenario_say("commands scenario done");
}

int main(void)
{
    char text[64];
    const int boot = scenario_boot_number();

    scenario_forward_log();
    (void)snprintf(text, sizeof text, "commands scenario boot %d", boot);
    scenario_say(text);
    switch (boot) {
    case 1:
        running_stopped_and_released();
        break;
    case 2:
        fault_latched();
        break;
    case 3:
        safe_mode();
        break;
    case 4:
        init_failed();
        break;
    default:
        fail("more boots than planned");
        break;
    }
    for (;;) {
        k_sleep(K_FOREVER);
    }
    return 0;
}
