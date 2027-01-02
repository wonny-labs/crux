/* SPDX-License-Identifier: Apache-2.0 */

/* A table that the framework refuses, because a role names access.manage (table.c with
 * ROLES_INVALID): the administrator can still set up the device and log in, Access is degraded, and
 * the application, which waits for Access, is held.
 *
 * What this scenario cannot show: an update that is not confirmed, which needs the update commands.
 * The Host test of the image health and test_framework_product_roles.py hold the two halves of
 * that.
 *
 * One image runs the cases in order, because the start function runs once per program. */

#include <stdbool.h>

#include <zephyr/ztest.h>

#include "device.h"

ZTEST_SUITE(roles_invalid, NULL, NULL, NULL, NULL, NULL);

ZTEST(roles_invalid, test_01_the_device_starts_and_the_log_says_why)
{
    administrator_only_start(true,
                             "product roles refused: access.manage is for the administrator only "
                             "(role 2, permission 2)",
                             "roles: administrator only");
}

ZTEST(roles_invalid, test_02_the_administrator_sets_up_the_device_and_logs_in)
{
    administrator_only_login(true);
}

ZTEST(roles_invalid, test_03_no_account_gets_a_role_of_the_product)
{
    administrator_only_accounts();
}
