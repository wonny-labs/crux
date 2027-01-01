/* SPDX-License-Identifier: Apache-2.0 */

/* An image without a table of roles: the administrator is the only role, and nothing is degraded.
 *
 * One image runs the cases in order, because the start function runs once per program. */

#include <stdbool.h>

#include <zephyr/ztest.h>

#include "device.h"

ZTEST_SUITE(roles_administrator, NULL, NULL, NULL, NULL, NULL);

ZTEST(roles_administrator, test_01_the_device_starts_and_the_log_says_why)
{
    administrator_only_start(false, "roles: administrator only", "startup done");
}

ZTEST(roles_administrator, test_02_the_administrator_sets_up_the_device_and_logs_in)
{
    administrator_only_login(false);
}

ZTEST(roles_administrator, test_03_no_account_gets_a_role_of_the_product)
{
    administrator_only_accounts();
}
