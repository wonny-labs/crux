/* SPDX-License-Identifier: Apache-2.0 */

/* The reset after an alarm that lasts, on native_sim (specification section 4.3,
 * CONFIG_CRUX_FRAMEWORK_ALARM_RESET): the fixture application runs, and the progress reports of
 * time synchronisation stop from the start on. One run, two boots, in simulated time:
 *
 *   1. The alarm is raised and lasts for the configured time. An operator has stopped the
 *      application meanwhile, so the reset waits. The operator starts it again. The reboot thread
 *      then stops it with the reason planned reset, and the device restarts.
 *   2. The boot reports the cause and counts no fault. The hang is there again, so the reset is due
 *      again, but the device has just restarted by itself: the reset waits and the application runs
 *      on. The hang then ends, and so does the alarm. */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include <crux/app.h>
#include <crux/framework_test.h>
#include <zephyr/kernel.h>

#include "fixture.h"
#include "scenario.h"

#define USER "operator"
#define PASSWORD "alarm reset scenario password"
/* Longer than the time before the alarm (some seconds) and the configured time together. */
#define PAST_THE_RESET_S (CONFIG_CRUX_FRAMEWORK_ALARM_RESET_DELAY_S + 60)

static void say(const char *what)
{
    char text[128];

    (void)snprintf(text, sizeof text, "alarm reset scenario%s", what);
    scenario_say(text);
}

static bool start(void)
{
    if (crux_framework_inject(CRUX_FRAMEWORK_FAULT_THREAD_STALL, "time") != 0 ||
        crux_framework_start(fixture_descriptor(FIXTURE_NORMAL)) != CRUX_FRAMEWORK_OK) {
        say(" FAILED: the start");
        return false;
    }
    return true;
}

/* Type each answer after its prompt on the serial command line. */
static bool answer(const char *const (*steps)[2], size_t count)
{
    for (size_t index = 0; index < count; index++) {
        if (!scenario_console_expect(steps[index][0])) {
            say(" FAILED: the serial command line");
            return false;
        }
        scenario_console_type(steps[index][1]);
    }
    return true;
}

/* Log in, run a command that replies "<command> requested", and log out: a session ends when nobody
 * types for as long as this scenario waits. */
static bool login_and_run(const char *command)
{
    const char *const steps[][2] = {
        {"login: ", USER}, {"password: ", PASSWORD}, {"> ", command}, {" requested", "logout"}};

    return answer(steps, ARRAY_SIZE(steps));
}

/* The log lines of the stop come too late before the reset, so this thread, of the application
 * thread's priority and above the reboot thread's, checks the fixture and prints at once, as the
 * planned reset of test_application.c does. */
static void lasting_alarm(void)
{
    static const char *const setup[][2] = {{"login: ", "!setup"},
                                           {"new user: ", USER},
                                           {"password: ", PASSWORD},
                                           {"repeat: ", PASSWORD}};

    if (!start() || !answer(setup, ARRAY_SIZE(setup)) || !login_and_run("application stop")) {
        return;
    }
    k_sleep(K_SECONDS(PAST_THE_RESET_S));
    fixture_expect_stop();
    if (!login_and_run("application start")) {
        return;
    }
    if (!fixture_wait_for_stop(60000) || fixture_starts() != 2u ||
        fixture_last_stop_reason() != (int)CRUX_APP_STOP_PLANNED_RESET) {
        say(" FAILED: the stop before the reset");
        return;
    }
    printk("\nalarm reset scenario: started by the operator, then stopped with the reason planned "
           "reset\n");
}

static void lasting_alarm_after_the_reset(void)
{
    if (!start()) {
        return;
    }
    k_sleep(K_SECONDS(PAST_THE_RESET_S));

    const uint32_t before = fixture_counter();

    k_sleep(K_SECONDS(1));
    if (fixture_stops() != 0u || fixture_counter() == before) {
        say(" FAILED: the application does not run");
        return;
    }
    say(": the reset waits, the application runs");
    if (crux_framework_inject(CRUX_FRAMEWORK_FAULT_NONE, NULL) != 0) {
        say(" FAILED: the end of the hang");
        return;
    }
    /* Longer than a slice of the time thread's sleep and a period of the supervisor. */
    k_sleep(K_SECONDS(5));
    say(" done");
}

int main(void)
{
    char text[16];
    const int boot = scenario_boot_number();

    scenario_forward_log();
    (void)snprintf(text, sizeof text, " boot %d", boot);
    say(text);
    if (boot == 1) {
        lasting_alarm();
    } else if (boot == 2) {
        lasting_alarm_after_the_reset();
    } else {
        say(" FAILED: more boots than planned");
    }
    for (;;) {
        k_sleep(K_FOREVER);
    }
    return 0;
}
