/* SPDX-License-Identifier: Apache-2.0 */

/* A product with two roles and a permission of its own (table.c): each role has exactly the
 * permissions that the table names, and the administrator has all of them. test_product_roles.c of
 * the Host suite has the rules of a table.
 *
 * One image runs the cases in order, because the start function runs once per program. */

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include <crux/app_management.h>
#include <crux_access_adapter.h>
#include <zephyr/ztest.h>

#include "device.h"

#define SERVICE_USER "technician"
#define SERVICE_PASSWORD "jackdaw wyvern xylophone"
#define OBSERVER_USER "visitor"
#define OBSERVER_PASSWORD "gazebo plinth marzipan"

static const char *const every_permission[] = {
    "access.manage", "app.read",        "app.write",   "config.save",          "events.read",
    "file.read",     "file.write",      "log.read",    "network.read",         "network.write",
    "status.read",   "system.reboot",   "tls.manage",  "update.install",       "update.read",
    "app.start",     "network.private", "log.private", CALIBRATION_PERMISSION,
};
#define EVERY_PERMISSION_COUNT (sizeof every_permission / sizeof every_permission[0])

/* The session may use the listed permissions and no other one of every_permission. */
static void check_exactly(crux_access_session_t session, const char *const *allowed, size_t count)
{
    for (size_t index = 0u; index < EVERY_PERMISSION_COUNT; index++) {
        bool expected = false;

        for (size_t at = 0u; at < count; at++) {
            expected = expected || strcmp(allowed[at], every_permission[index]) == 0;
        }
        zassert_equal(device_permitted(session, every_permission[index]), expected, "%s",
                      every_permission[index]);
    }
}

ZTEST_SUITE(roles_product, NULL, NULL, NULL, NULL, NULL);

ZTEST(roles_product, test_01_the_start_takes_the_table)
{
    const char *log = device_start();

    zassert_not_null(strstr(log, "roles: administrator and 2 of the product"), "%s", log);
    zassert_is_null(strstr(log, "product roles"), "%s", log);
    zassert_equal(device_application_starts(), 1u, "%s", log);
}

ZTEST(roles_product, test_02_the_administrator_has_every_permission)
{
    device_setup();
    crux_access_session_t session = device_administrator();

    for (size_t index = 0u; index < EVERY_PERMISSION_COUNT; index++) {
        const char *permission = every_permission[index];
        const bool nobody = strcmp(permission, "app.start") == 0 ||
                            strcmp(permission, "network.private") == 0 ||
                            strcmp(permission, "log.private") == 0;

        zassert_equal(device_permitted(session, permission), !nobody, "%s", permission);
    }
    zassert_true(device_shows(session, "device.health.access", "healthy"));
    zassert_true(device_shows(session, CALIBRATION_ITEM, NULL));
    zassert_equal(crux_access_account_create(session, SERVICE_USER, SERVICE_ROLE, SERVICE_PASSWORD,
                                             strlen(SERVICE_PASSWORD)),
                  CRUX_ACCESS_OK);
    zassert_equal(crux_access_account_create(session, OBSERVER_USER, OBSERVER_ROLE,
                                             OBSERVER_PASSWORD, strlen(OBSERVER_PASSWORD)),
                  CRUX_ACCESS_OK);
    crux_access_logout(&session);
}

ZTEST(roles_product, test_03_a_role_has_exactly_what_it_names)
{
    static const char *const allowed[] = {"status.read", "app.write", CALIBRATION_PERMISSION};
    crux_access_session_t session = {0u};

    zassert_equal(device_login(SERVICE_USER, SERVICE_PASSWORD, &session), CRUX_ACCESS_OK);
    check_exactly(session, allowed, sizeof allowed / sizeof allowed[0]);
    zassert_true(device_shows(session, CALIBRATION_ITEM, NULL));
    crux_access_logout(&session);
}

/* The framework adds nothing to a role that reads the status. */
ZTEST(roles_product, test_04_a_role_that_reads_the_status_has_nothing_else)
{
    static const char *const allowed[] = {"status.read"};
    crux_access_session_t session = {0u};

    zassert_equal(device_login(OBSERVER_USER, OBSERVER_PASSWORD, &session), CRUX_ACCESS_OK);
    check_exactly(session, allowed, 1u);
    zassert_true(device_shows(session, "device.health.access", "healthy"));
    zassert_false(device_shows(session, CALIBRATION_ITEM, NULL));
    zassert_equal(crux_access_account_create(session, "another", OBSERVER_ROLE, OBSERVER_PASSWORD,
                                             strlen(OBSERVER_PASSWORD)),
                  CRUX_ACCESS_ERR_DENIED);
    crux_access_logout(&session);
}
