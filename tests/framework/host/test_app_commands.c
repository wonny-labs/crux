/* SPDX-License-Identifier: Apache-2.0 */

/* The guard of the application's commands (specification section 3.2): plain C, no Crux or Zephyr
 * include. */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "app_commands.h"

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

/* A running application in a normal boot. Each test changes one condition. */
static app_command_conditions_t running(void)
{
    return (app_command_conditions_t){.initialised = true, .state = APP_RUNNING};
}

static void test_a_read_is_refused_in_safe_mode(void)
{
    app_command_conditions_t conditions = running();

    conditions.safe_mode = true;
    CHECK(!crux_framework_app_command_allowed(APP_COMMAND_READ, &conditions));
    CHECK(!crux_framework_app_command_allowed(APP_COMMAND_WRITE, &conditions));
}

static void test_a_running_application_answers_both(void)
{
    const app_command_conditions_t conditions = running();

    CHECK(crux_framework_app_command_allowed(APP_COMMAND_READ, &conditions));
    CHECK(crux_framework_app_command_allowed(APP_COMMAND_WRITE, &conditions));
}

static void test_both_are_refused_without_a_successful_init(void)
{
    app_command_conditions_t conditions = running();

    conditions.initialised = false;
    for (int state = APP_ABSENT; state <= APP_FAULT; state++) {
        conditions.state = (app_state_t)state;
        CHECK(!crux_framework_app_command_allowed(APP_COMMAND_READ, &conditions));
        CHECK(!crux_framework_app_command_allowed(APP_COMMAND_WRITE, &conditions));
    }
}

static void test_both_are_refused_once_the_registrations_are_released(void)
{
    app_command_conditions_t conditions = running();

    conditions.released = true;
    CHECK(!crux_framework_app_command_allowed(APP_COMMAND_READ, &conditions));
    CHECK(!crux_framework_app_command_allowed(APP_COMMAND_WRITE, &conditions));
}

static void test_both_are_refused_after_a_latched_fault(void)
{
    app_command_conditions_t conditions = running();

    conditions.fault_latched = true;
    CHECK(!crux_framework_app_command_allowed(APP_COMMAND_READ, &conditions));
    CHECK(!crux_framework_app_command_allowed(APP_COMMAND_WRITE, &conditions));
}

/* The state is still running while stop runs. */
static void test_a_stop_that_has_begun_refuses_only_a_write(void)
{
    app_command_conditions_t conditions = running();

    conditions.stopping = true;
    CHECK(crux_framework_app_command_allowed(APP_COMMAND_READ, &conditions));
    CHECK(!crux_framework_app_command_allowed(APP_COMMAND_WRITE, &conditions));
}

static void test_a_write_needs_a_running_application_and_a_read_does_not(void)
{
    static const app_state_t others[] = {APP_INITIALISED, APP_HELD, APP_STOPPED};
    app_command_conditions_t conditions = running();

    for (size_t index = 0; index < sizeof others / sizeof others[0]; index++) {
        conditions.state = others[index];
        CHECK(crux_framework_app_command_allowed(APP_COMMAND_READ, &conditions));
        CHECK(!crux_framework_app_command_allowed(APP_COMMAND_WRITE, &conditions));
    }
}

static void test_anything_else_is_refused(void)
{
    const app_command_conditions_t conditions = running();

    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange): deliberate out-of-range value
    CHECK(!crux_framework_app_command_allowed((app_command_access_t)2, &conditions));
    CHECK(!crux_framework_app_command_allowed(APP_COMMAND_READ, NULL));
    CHECK(!crux_framework_app_command_allowed(APP_COMMAND_WRITE, NULL));
}

int main(void)
{
    test_a_read_is_refused_in_safe_mode();
    test_a_running_application_answers_both();
    test_both_are_refused_without_a_successful_init();
    test_both_are_refused_once_the_registrations_are_released();
    test_both_are_refused_after_a_latched_fault();
    test_a_stop_that_has_begun_refuses_only_a_write();
    test_a_write_needs_a_running_application_and_a_read_does_not();
    test_anything_else_is_refused();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
