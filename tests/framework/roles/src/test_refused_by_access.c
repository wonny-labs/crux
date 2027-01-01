/* SPDX-License-Identifier: Apache-2.0 */

/* A table that the framework takes and Access refuses, which needs a rule in Access that the
 * framework does not know. The start then runs Access with the administrator only.
 *
 * One image runs the cases in order, because the start function runs once per program. */

#include <stdbool.h>

#include <crux/access.h>
#include <zephyr/ztest.h>

#include "device.h"

static unsigned refusals;

// NOLINTBEGIN(bugprone-reserved-identifier): the names that GNU ld's --wrap gives.
crux_access_result_t __real_crux_access_init(const crux_access_policy_t *policy);
crux_access_result_t __wrap_crux_access_init(const crux_access_policy_t *policy);

/* Access with a stricter rule: no role beside the administrator. */
crux_access_result_t __wrap_crux_access_init(const crux_access_policy_t *policy)
{
    if (policy->role_count > 1u) {
        refusals++;
        return CRUX_ACCESS_ERR_INVALID_ARGUMENT;
    }
    return __real_crux_access_init(policy);
}
// NOLINTEND(bugprone-reserved-identifier)

ZTEST_SUITE(roles_refused_by_access, NULL, NULL, NULL, NULL, NULL);

ZTEST(roles_refused_by_access, test_01_the_device_starts_and_the_log_says_why)
{
    administrator_only_start(true, "access refused the product roles: administrator only",
                             "roles: administrator and 2 of the product");
    zassert_equal(refusals, 1u);
}

ZTEST(roles_refused_by_access, test_02_the_administrator_sets_up_the_device_and_logs_in)
{
    administrator_only_login(true);
}

ZTEST(roles_refused_by_access, test_03_no_account_gets_a_role_of_the_product)
{
    administrator_only_accounts();
}
