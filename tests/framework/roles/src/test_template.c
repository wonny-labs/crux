/* SPDX-License-Identifier: Apache-2.0 */

/* The application of the product template (templates/product/app/src/app.c) with its table of
 * roles: the administrator makes an account with the role viewer, and that account sees the status
 * and can change nothing. The test uses the command line only, so a product can take it over for
 * its own roles.
 *
 * One image runs the cases in order, because the start function runs once per program. */

#include <stdbool.h>
#include <stddef.h>

#include <crux/framework.h>
#include <zephyr/ztest.h>

#include "app.h"
#include "scenario.h"

#define USER "operator"
#define PASSWORD "quokka vexillum zymurgy"
#define VIEWER "visitor"
#define VIEWER_PASSWORD "jackdaw wyvern xylophone"

static void expect(const char *text)
{
    zassert_true(scenario_console_expect(text), "the console did not write \"%s\"", text);
}

static void login(const char *user, const char *password)
{
    expect("login: ");
    scenario_console_type(user);
    expect("password: ");
    scenario_console_type(password);
    expect("> ");
}

ZTEST_SUITE(roles_template, NULL, NULL, NULL, NULL, NULL);

ZTEST(roles_template, test_01_the_administrator_makes_a_viewer)
{
    zassert_equal(crux_framework_start(&product_app), CRUX_FRAMEWORK_OK);
    expect("login: ");
    scenario_console_type("!setup");
    expect("new user: ");
    scenario_console_type(USER);
    expect("password: ");
    scenario_console_type(PASSWORD);
    expect("repeat: ");
    scenario_console_type(PASSWORD);
    expect("account created");
    login(USER, PASSWORD);
    scenario_console_type("account create " VIEWER " viewer");
    expect("password: ");
    scenario_console_type(VIEWER_PASSWORD);
    expect("repeat: ");
    scenario_console_type(VIEWER_PASSWORD);
    expect("account created");
    expect("> ");
    scenario_console_type("account list");
    expect(VIEWER " viewer enabled");
    expect("> ");
    scenario_console_type("logout");
}

ZTEST(roles_template, test_02_the_viewer_reads_the_status)
{
    login(VIEWER, VIEWER_PASSWORD);
    scenario_console_type("status");
    expect("\"name\":\"device.health.access\",\"status\":\"ok\",\"type\":\"text\",\"value\":"
           "\"healthy\"");
    expect("> ");
}

/* A command that the role may not use answers like one that does not exist. */
ZTEST(roles_template, test_03_the_viewer_changes_nothing)
{
    static const char *const refused[] = {
        "account list",   "account role visitor administrator",
        "reboot",         "application stop",
        "recovery clear", "factory reset",
    };

    for (size_t index = 0u; index < sizeof refused / sizeof refused[0]; index++) {
        scenario_console_type(refused[index]);
        expect("unknown command");
        expect("> ");
    }
    scenario_console_type("logout");
    expect("login: ");
}
