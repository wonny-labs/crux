/* SPDX-License-Identifier: Apache-2.0 */

/* The checks that the three starts with the administrator only share (device.h). */

#include <stdbool.h>
#include <string.h>

#include <crux/access.h>
#include <crux_access_adapter.h>
#include <zephyr/ztest.h>

#include "device.h"

#define OTHER_PASSWORD "jackdaw wyvern xylophone"

void administrator_only_start(bool refused, const char *reason, const char *roles)
{
    const char *log = device_start();

    zassert_not_null(strstr(log, reason), "%s", log);
    zassert_not_null(strstr(log, roles), "%s", log);
    zassert_not_null(strstr(log, "phase storage access ok"), "%s", log);
    zassert_equal(strstr(log, "application held reason=start prerequisite") != NULL, refused, "%s",
                  log);
    zassert_equal(device_application_starts(), refused ? 0u : 1u, "%s", log);
}

void administrator_only_login(bool refused)
{
    device_setup();
    crux_access_session_t session = device_administrator();

    zassert_true(device_permitted(session, "access.manage"));
    zassert_true(device_permitted(session, "update.install"));
    zassert_false(device_permitted(session, CALIBRATION_PERMISSION));
    zassert_true(device_shows(session, "device.health.access", refused ? "degraded" : "healthy"));
    zassert_false(device_shows(session, CALIBRATION_ITEM, NULL));
    crux_access_logout(&session);
}

void administrator_only_accounts(void)
{
    crux_access_session_t session = device_administrator();
    crux_access_session_t other = {0u};

    zassert_equal(crux_access_account_create(session, "technician", SERVICE_ROLE, OTHER_PASSWORD,
                                             strlen(OTHER_PASSWORD)),
                  CRUX_ACCESS_ERR_INVALID_ARGUMENT);
    zassert_equal(crux_access_account_create(session, "deputy", ADMINISTRATOR, OTHER_PASSWORD,
                                             strlen(OTHER_PASSWORD)),
                  CRUX_ACCESS_OK);
    crux_access_logout(&session);
    zassert_equal(device_login("deputy", OTHER_PASSWORD, &other), CRUX_ACCESS_OK);
    crux_access_logout(&other);
}
