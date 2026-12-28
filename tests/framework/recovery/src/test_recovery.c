/* SPDX-License-Identifier: Apache-2.0 */

/* The recovery scenario of the framework on native_sim. One run, fourteen boots: the
 * simulated watchdog of Crux System restarts the simulated process after a missed feed, which
 * then reads the reset cause SOFTWARE (gap C11), and the retained region over the test-only
 * retained memory of ../common survives the restart. Each boot arms one fault, starts the framework
 * and prints what the console harness of testcase.yaml matches, in order:
 *
 *   1. A startup step stalls past its deadline: the supervisor stops feeding and the simulated
 *      watchdog restarts the image (criterion 7).
 *   2. The record names the step and the reset counts (counter 1). The supervisor thread raises a
 *      fatal error: the handler writes the minimal record and restarts the image (criterion 16).
 *   3. The record names the fatal error and the reset counts (counter 2). The reports of the Crux
 *      security event drain stop feeding its channel: the expiry is recorded and the image
 * restarts.
 *   4. Counter 3 = N: safe mode, with no time synchronisation and no application. The framework's
 *      reboot thread, a safe-mode service, stalls: the image restarts (criterion 17).
 *   5. Safe mode again, the counter saturated. Device management answers: first-account setup and
 *      a login over the serial command line, and the status command shows the recovery state; the
 *      recovery exit command clears the counter and restarts through Crux Reboot with the operator
 *      reset marker (criterion 11).
 *   6. A normal boot: the marker makes the reset a planned one, and the counter is zero. The
 *      reports of the Crux web session worker stop feeding its channel: the expiry is recorded and
 *      the image restarts (criterion 33).
 *   7. The record names the web session worker's channel and the reset counts (counter 1). The
 *      program asks for a restart with crux_app_restart(): in an interrupt it is refused, and then
 *      it restarts the image (criterion 18).
 *   8. The restart does not count (counter 1): it is the one that the limit of prj.conf allows. The
 *      program asks again.
 *   9. The second restart in a row counts (counter 2). The program asks again.
 *  10. The third counts too: counter 3 = N, safe mode. The program asks once more, without a name.
 *  11. A restart does not leave safe mode. The program latches a failed stop and asks for a restart
 *      before the supervisor's next pass.
 *  12. The record names the failed stop and not the restart. The program asks for a restart, and a
 *      fault comes up while the reset writes out the log.
 *  13. The record names that fault and not the restart. An operator types test fault, the command
 *      of a development image, which raises a fatal error on the thread of the console.
 *  14. The status command shows the record of that fatal error.
 *
 * The base image has no application, so "the application is not initialised" of criterion 11 shows
 * as "no application: safe mode"; the fixture application of delivery stage 3 shows the rest. */

#include <stdbool.h>
#include <stdio.h>

#include <crux/app.h>
#include <crux/framework_test.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_backend.h>

#include "../../../../framework/src/supervisor_port.h"
#include "scenario.h"

#define USER "operator"
#define PASSWORD "recovery scenario password"

static void fail(const char *what)
{
    char text[160];

    (void)snprintf(text, sizeof text, "recovery scenario FAILED: %s", what);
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

/* Set up the first account, which each boot needs again because the disk is a RAM disk, and log in.
 */
static bool log_in(void)
{
    if (!expect("login: ")) {
        return false;
    }
    scenario_console_type("!setup");
    if (!expect("new user: ")) {
        return false;
    }
    scenario_console_type(USER);
    if (!expect("password: ")) {
        return false;
    }
    scenario_console_type(PASSWORD);
    if (!expect("repeat: ")) {
        return false;
    }
    scenario_console_type(PASSWORD);
    if (!expect("account created") || !expect("login: ")) {
        return false;
    }
    scenario_console_type(USER);
    if (!expect("password: ")) {
        return false;
    }
    scenario_console_type(PASSWORD);
    return expect("> ");
}

/* Boot 5: log in, check the status and leave safe mode. */
static void leave_safe_mode(void)
{
    if (!log_in()) {
        return;
    }
    scenario_console_type("status");
    if (!expect("{\"name\":\"device.state\",\"status\":\"ok\",\"type\":\"text\","
                "\"value\":\"recovery\"}") ||
        !expect("{\"name\":\"device.safe_mode\",\"status\":\"ok\",\"type\":\"bool\","
                "\"value\":true}") ||
        !expect("{\"name\":\"device.boot_counter\",\"status\":\"ok\",\"type\":\"u32\","
                "\"value\":3}") ||
        !expect("> ")) {
        return;
    }
    scenario_say("recovery scenario: status shows safe mode");
    scenario_console_type("recovery exit");
    if (!expect("restart requested")) {
        return;
    }
    scenario_say("recovery scenario: restart requested");
}

/* Boot 13: the command of a development image that raises a fatal error. At the login prompt it is
 * only a wrong user name, and the device runs on. */
static void type_the_fault_command(void)
{
    if (!expect("login: ")) {
        return;
    }
    scenario_console_type("test fault");
    if (!expect("password: ")) {
        return;
    }
    scenario_console_type("not a password");
    if (!expect("login failed")) {
        return;
    }
    scenario_say("recovery scenario: test fault refused without a login");
    if (!log_in()) {
        return;
    }
    scenario_say("recovery scenario: an operator types test fault");
    scenario_console_type("test fault");
    /* The reset follows the answer at once, so this thread may not get to read it. */
    if (scenario_console_expect("fatal error follows")) {
        k_sleep(K_SECONDS(5));
    }
    fail("the fault command did not reset the device");
}

/* Boot 14: the status command shows the record. The thread of the console has no name, so the
 * record shows Zephyr's reason instead: 3 is K_ERR_KERNEL_OOPS (zephyr/fatal_types.h). */
static void show_the_fatal_error(void)
{
    if (!log_in()) {
        return;
    }
    scenario_console_type("status");
    if (!expect("{\"name\":\"device.boot\",\"status\":\"ok\",\"type\":\"text\","
                "\"value\":\"fault\"}") ||
        !expect("{\"name\":\"device.last_fault\",\"status\":\"ok\",\"type\":\"text\","
                "\"value\":\"fatal reason-3 ")) {
        return;
    }
    scenario_say("recovery scenario: status shows the fatal error");
}

static crux_app_result_t in_interrupt;

/* The expiry of a kernel timer: it runs in the interrupt of the system clock. */
static void restart_in_interrupt(struct k_timer *timer)
{
    ARG_UNUSED(timer);
    in_interrupt = crux_app_restart("interrupt");
}

/* Boot 7: a restart that an interrupt handler asks for does not happen. */
static void refuse_in_interrupt(void)
{
    static struct k_timer timer;

    k_timer_init(&timer, restart_in_interrupt, NULL);
    k_timer_start(&timer, K_MSEC(1), K_NO_WAIT);
    (void)k_timer_status_sync(&timer);
    if (in_interrupt != CRUX_APP_ERR_REFUSED) {
        fail("a restart in an interrupt");
        return;
    }
    scenario_say("recovery scenario: restart refused in an interrupt");
}

/* Boot 12: a log backend that a reset finds slow. A fault comes up while it writes, and the
 * supervisor does not get the CPU before the reset. */
static bool fault_in_panic;

static void slow_process(const struct log_backend *const backend, union log_msg_generic *msg)
{
    ARG_UNUSED(backend);
    ARG_UNUSED(msg);
}

static void slow_panic(const struct log_backend *const backend)
{
    ARG_UNUSED(backend);
    if (fault_in_panic) {
        k_sched_lock();
        crux_framework_supv_port_latch(BOOT_FAULT_STOP, "in the reset");
        k_busy_wait(50000);
    }
}

static const struct log_backend_api slow_api = {.process = slow_process, .panic = slow_panic};
LOG_BACKEND_DEFINE(recovery_slow_backend, slow_api, true);

/* Ask for a restart; it returns only when no reset happened. The line before it also copies the log
 * of this boot to the console, which the reset would otherwise cut. */
static void restart(const char *reason)
{
    scenario_say("recovery scenario: ask for a restart");
    (void)crux_app_restart(reason);
    fail("the restart returned");
}

int main(void)
{
    char text[64];
    const int boot = scenario_boot_number();

    scenario_forward_log();
    (void)snprintf(text, sizeof text, "recovery scenario boot %d", boot);
    scenario_say(text);

    switch (boot) {
    case 1:
        (void)crux_framework_inject(CRUX_FRAMEWORK_FAULT_STEP_STALL, "command line");
        break;
    case 2:
        (void)crux_framework_inject(CRUX_FRAMEWORK_FAULT_FATAL, NULL);
        break;
    case 3:
        (void)crux_framework_inject(CRUX_FRAMEWORK_FAULT_THREAD_STALL, "event drain");
        break;
    case 4:
        (void)crux_framework_inject(CRUX_FRAMEWORK_FAULT_THREAD_STALL, "reboot");
        break;
    case 6:
        (void)crux_framework_inject(CRUX_FRAMEWORK_FAULT_THREAD_STALL, "web session");
        break;
    default:
        break;
    }
    if (crux_framework_start(NULL) != CRUX_FRAMEWORK_OK) {
        fail("the start function");
    }
    if (boot == 5) {
        leave_safe_mode();
    } else if (boot == 7) {
        refuse_in_interrupt();
        restart("supply");
    } else if (boot == 8 || boot == 9) {
        restart("supply");
    } else if (boot == 10) {
        restart(NULL);
    } else if (boot == 11) {
        scenario_say("recovery scenario: latch a failed stop");
        /* No time passes on native_sim between the two calls, so the supervisor cannot run. */
        crux_framework_supv_port_latch(BOOT_FAULT_STOP, "app stop");
        (void)crux_app_restart("supply");
        fail("the restart returned");
    } else if (boot == 12) {
        fault_in_panic = true;
        restart("supply");
    } else if (boot == 13) {
        type_the_fault_command();
    } else if (boot == 14) {
        show_the_fatal_error();
        scenario_say("recovery scenario done");
    } else if (boot > 14) {
        fail("more boots than planned");
    }
    for (;;) {
        k_sleep(K_FOREVER);
    }
    return 0;
}
