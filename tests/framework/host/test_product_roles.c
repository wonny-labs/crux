/* SPDX-License-Identifier: Apache-2.0 */

/* The roles of a product (<crux/app_management.h>): what the framework accepts, each reason why it
 * refuses a table, and the administrator alone that a refused table leaves. */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <crux/access.h>
#include <crux/app_management.h>
#include <crux/config_service.h>
#include <crux/management_status.h>

#include "product_roles.h"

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

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

static const char *const reading[] = {CRUX_MGMT_STATUS_PERMISSION_READ, CRUX_APP_PERMISSION_READ};

static bool is_administrator_only(const management_policy_t *policy)
{
    const management_policy_t *shipped = crux_framework_mgmt_policy_get();

    return policy->role_count == 1u &&
           strcmp(policy->roles[0].name, MANAGEMENT_ROLE_ADMINISTRATOR) == 0 &&
           policy->roles[0].permission_count == shipped->roles[0].permission_count;
}

/* The table is refused for this reason at this role and permission (from 1, 0 for none), and only
 * the administrator stays, without a permission that the product declared. */
static void refused(const crux_app_access_t *product, const char *reason, size_t role,
                    size_t permission)
{
    product_roles_refusal_t refusal = {"not written", 99u, 99u};
    const management_policy_t *policy = crux_framework_product_roles_policy(product, &refusal);

    CHECK(refusal.reason != NULL && strcmp(refusal.reason, reason) == 0);
    CHECK(refusal.role == role);
    CHECK(refusal.permission == permission);
    if (refusal.reason == NULL || strcmp(refusal.reason, reason) != 0 || refusal.role != role ||
        refusal.permission != permission) {
        printf("expected \"%s\" %u %u, got \"%s\" %u %u\n", reason, (unsigned)role,
               (unsigned)permission, refusal.reason != NULL ? refusal.reason : "accepted",
               (unsigned)refusal.role, (unsigned)refusal.permission);
    }
    CHECK(is_administrator_only(policy));
    CHECK(!crux_framework_mgmt_role_holds(&policy->roles[0], "product.recipe"));
    CHECK(crux_framework_mgmt_policy_valid(policy));
}

static const management_policy_t *accepted(const crux_app_access_t *product)
{
    product_roles_refusal_t refusal = {"not written", 99u, 99u};
    const management_policy_t *policy = crux_framework_product_roles_policy(product, &refusal);

    CHECK(refusal.reason == NULL);
    CHECK(refusal.role == 0u && refusal.permission == 0u);
    if (refusal.reason != NULL) {
        printf("refused: %s\n", refusal.reason);
    }
    /* What the framework accepts, Crux Access accepts too. */
    CHECK(crux_framework_mgmt_policy_valid(policy));
    return policy;
}

/* One role with this name and the reading permissions. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a swap makes the check fail.
static void name_refused(const char *name, const char *reason)
{
    const crux_access_role_t roles[] = {{name, reading, COUNT(reading)}};
    const crux_app_access_t product = {.roles = roles, .role_count = 1u};

    refused(&product, reason, 1u, 0u);
}

/* One role that reads the status and holds this permission. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a swap makes the check fail.
static void permission_refused(const char *permission, const char *reason)
{
    const char *const list[] = {CRUX_MGMT_STATUS_PERMISSION_READ, permission};
    const crux_access_role_t roles[] = {{"viewer", list, 2u}};
    const crux_app_access_t product = {.roles = roles, .role_count = 1u};

    refused(&product, reason, 1u, 2u);
}

/* A table without roles that declares this permission. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a swap makes the check fail.
static void declared_refused(const char *permission, const char *reason)
{
    const char *const list[] = {"product.recipe", permission};
    const crux_app_access_t product = {.permissions = list, .permission_count = 2u};

    refused(&product, reason, 0u, 2u);
}

static void a_role_gets_exactly_the_permissions_that_it_names(void)
{
    static const char *const declared[] = {"product.recipe"};
    static const char *const operating[] = {CRUX_MGMT_STATUS_PERMISSION_READ, "product.recipe"};
    static const crux_access_role_t roles[] = {
        {"viewer", reading, COUNT(reading)},
        {"Operator_2.b", operating, COUNT(operating)},
        {"guest", NULL, 0u},
    };
    static const crux_app_access_t product = {roles, COUNT(roles), declared, COUNT(declared)};
    const management_policy_t *shipped = crux_framework_mgmt_policy_get();
    const management_policy_t *policy = accepted(&product);

    CHECK(policy->role_count == 4u);
    if (policy->role_count != 4u) {
        return;
    }
    CHECK(strcmp(policy->roles[0].name, "administrator") == 0);
    CHECK(strcmp(policy->roles[1].name, "viewer") == 0);
    CHECK(strcmp(policy->roles[2].name, "Operator_2.b") == 0);
    CHECK(strcmp(policy->roles[3].name, "guest") == 0);

    /* No role gains a permission from another one that it holds. */
    CHECK(policy->roles[1].permission_count == 2u);
    CHECK(crux_framework_mgmt_role_holds(&policy->roles[1], "status.read"));
    CHECK(crux_framework_mgmt_role_holds(&policy->roles[1], "app.read"));
    CHECK(policy->roles[2].permission_count == 2u);
    CHECK(crux_framework_mgmt_role_holds(&policy->roles[2], "product.recipe"));
    CHECK(policy->roles[3].permission_count == 0u);

    /* The administrator has the published ones and the product's. */
    CHECK(policy->roles[0].permission_count == shipped->roles[0].permission_count + 1u);
    for (size_t index = 0u; index < shipped->roles[0].permission_count; index++) {
        CHECK(crux_framework_mgmt_role_holds(&policy->roles[0],
                                             shipped->roles[0].permissions[index]));
    }
    CHECK(crux_framework_mgmt_role_holds(&policy->roles[0], "product.recipe"));

    CHECK(policy->session_idle_limit_s == shipped->session_idle_limit_s);
    CHECK(policy->session_absolute_limit_s == shipped->session_absolute_limit_s);
}

static void an_empty_table_leaves_the_administrator(void)
{
    static const crux_app_access_t product = {0};

    CHECK(is_administrator_only(accepted(&product)));
}

/* Whether the image has the feature or not: a role is the same in each image of a product. */
static void every_published_permission_except_access_manage_is_accepted(void)
{
    const management_role_t *administrator = &crux_framework_mgmt_policy_get()->roles[0];
    size_t accepted_count = 0u;

    for (size_t index = 0u; index < administrator->permission_count; index++) {
        const char *const list[] = {administrator->permissions[index]};
        const crux_access_role_t roles[] = {{"one", list, 1u}};
        const crux_app_access_t product = {.roles = roles, .role_count = 1u};

        if (strcmp(list[0], CRUX_ACCESS_PERMISSION_MANAGE) != 0) {
            (void)accepted(&product);
            accepted_count++;
        }
    }
    CHECK(accepted_count == 14u);
}

static void a_role_name_outside_the_rule_is_refused(void)
{
    static const char longest[] = "0123456789012345678901234567890";
    static const char too_long[] = "01234567890123456789012345678901";
    static const crux_access_role_t roles[] = {{longest, reading, COUNT(reading)}};
    static const crux_app_access_t product = {.roles = roles, .role_count = 1u};

    CHECK(strlen(longest) == CRUX_ACCESS_NAME_SIZE - 1u);
    (void)accepted(&product);

    name_refused(too_long, "role name not valid");
    name_refused("", "role name not valid");
    name_refused(NULL, "role name not valid");
    name_refused("view er", "role name not valid");
    name_refused("viewer\n", "role name not valid");
    name_refused("viewer/", "role name not valid");
    name_refused("vi\xc3\xa9wer", "role name not valid");
}

static void the_administrator_cannot_be_named_in_any_case(void)
{
    name_refused("administrator", "role name administrator is reserved");
    name_refused("Administrator", "role name administrator is reserved");
    name_refused("ADMINISTRATOR", "role name administrator is reserved");
}

static void two_role_names_that_differ_only_in_case_are_refused(void)
{
    static const crux_access_role_t same[] = {{"viewer", reading, 1u}, {"viewer", reading, 1u}};
    static const crux_access_role_t other_case[] = {
        {"viewer", reading, 1u}, {"guest", reading, 1u}, {"Viewer", reading, 1u}};
    static const crux_access_role_t prefix[] = {{"viewer", reading, 1u}, {"viewers", reading, 1u}};
    const crux_app_access_t twice = {.roles = same, .role_count = 2u};
    const crux_app_access_t mixed = {.roles = other_case, .role_count = 3u};
    const crux_app_access_t distinct = {.roles = prefix, .role_count = 2u};

    refused(&twice, "role name used twice", 2u, 0u);
    refused(&mixed, "role name used twice", 3u, 0u);
    (void)accepted(&distinct);
}

static void a_product_role_never_manages_accounts(void)
{
    permission_refused(CRUX_ACCESS_PERMISSION_MANAGE,
                       "access.manage is for the administrator only");
}

static void a_permission_that_nobody_published_or_declared_is_refused(void)
{
    permission_refused("status.write", "permission not known");
    permission_refused("Status.read", "permission not known");
    permission_refused("", "permission not known");
    permission_refused(NULL, "permission not known");
    /* A product's permission that the table does not declare. */
    permission_refused("product.recipe", "permission not known");
    /* The private ones, and the one that every role holds without naming it. */
    permission_refused("network.private", "permission not known");
    permission_refused("log.private", "permission not known");
    permission_refused("access.self", "permission not known");
    /* One byte more than Crux Access takes. */
    permission_refused("product.01234567890123456789012345678901234567890123456789012345",
                       "permission not known");
}

static void a_permission_listed_twice_in_a_role_is_refused(void)
{
    static const char *const list[] = {"status.read", "app.read", "status.read"};
    static const crux_access_role_t roles[] = {{"guest", reading, 1u}, {"viewer", list, 3u}};
    static const crux_app_access_t product = {.roles = roles, .role_count = 2u};

    refused(&product, "permission listed twice", 2u, 3u);
}

static void a_declared_permission_outside_the_rule_is_refused(void)
{
    static const char longest[] = "product.0123456789012345678901234567890123456789012345678901234";
    static const char too_long[] =
        "product.01234567890123456789012345678901234567890123456789012345";
    static const char *const list[] = {longest};
    static const crux_app_access_t product = {.permissions = list, .permission_count = 1u};

    CHECK(strlen(longest) == CRUX_ACCESS_PERMISSION_MAX);
    CHECK(crux_framework_mgmt_role_holds(&accepted(&product)->roles[0], longest));

    declared_refused(too_long, "declared permission not valid");
    declared_refused("recipe.write", "declared permission not valid");
    declared_refused("Product.write", "declared permission not valid");
    declared_refused("status.read", "declared permission not valid");
    declared_refused("product.", "declared permission not valid");
    declared_refused("product", "declared permission not valid");
    declared_refused("", "declared permission not valid");
    declared_refused(NULL, "declared permission not valid");
    declared_refused("product.recipe", "declared permission listed twice");
}

static void a_count_without_an_array_is_refused(void)
{
    static const crux_access_role_t no_list[] = {{"viewer", NULL, 1u}};
    const crux_app_access_t no_roles = {.role_count = 1u};
    const crux_app_access_t no_permissions = {.permission_count = 1u};
    const crux_app_access_t role_without_list = {.roles = no_list, .role_count = 1u};

    refused(NULL, "list missing", 0u, 0u);
    refused(&no_roles, "list missing", 0u, 0u);
    refused(&no_permissions, "list missing", 0u, 0u);
    refused(&role_without_list, "list missing", 1u, 0u);
}

/* The largest table, and one entry more of each kind. The count is checked before an entry is read:
 * the arrays below hold only the allowed number, so that the sanitizer build sees a read beyond. */
static void the_largest_table_is_accepted_and_one_more_entry_is_not(void)
{
    static char names[CRUX_APP_ROLES_MAX][CRUX_ACCESS_NAME_SIZE];
    static char texts[CRUX_APP_PERMISSIONS_MAX][CRUX_ACCESS_PERMISSION_MAX + 1u];
    static const char *declared[CRUX_APP_PERMISSIONS_MAX];
    static const char *list[14u + CRUX_APP_PERMISSIONS_MAX];
    static crux_access_role_t roles[CRUX_APP_ROLES_MAX];
    const management_role_t *administrator = &crux_framework_mgmt_policy_get()->roles[0];
    crux_app_access_t product = {roles, COUNT(roles), declared, COUNT(declared)};
    size_t count = 0u;

    CHECK(CRUX_APP_ROLES_MAX == 16u && CRUX_APP_PERMISSIONS_MAX == 16u);
    for (size_t index = 0u; index < administrator->permission_count; index++) {
        if (strcmp(administrator->permissions[index], CRUX_ACCESS_PERMISSION_MANAGE) != 0) {
            list[count] = administrator->permissions[index];
            count++;
        }
    }
    CHECK(count == 14u);
    for (size_t index = 0u; index < COUNT(declared); index++) {
        (void)snprintf(texts[index], sizeof texts[index], "product.p%u", (unsigned)index);
        declared[index] = texts[index];
        list[count + index] = texts[index];
    }
    for (size_t index = 0u; index < COUNT(roles); index++) {
        (void)snprintf(names[index], sizeof names[index], "role-%u", (unsigned)index);
        roles[index] = (crux_access_role_t){names[index], list, COUNT(list)};
    }

    const management_policy_t *policy = accepted(&product);

    CHECK(policy->role_count == 17u);
    CHECK(policy->roles[0].permission_count == 31u);
    CHECK(policy->roles[policy->role_count - 1u].permission_count == 30u);

    product.role_count = COUNT(roles) + 1u;
    refused(&product, "too many roles", 0u, 0u);
    product.role_count = COUNT(roles);
    product.permission_count = COUNT(declared) + 1u;
    refused(&product, "too many declared permissions", 0u, 0u);
    product.permission_count = COUNT(declared);
    roles[1].permission_count = COUNT(list) + 1u;
    refused(&product, "too many permissions in a role", 2u, 0u);

    /* A refusal keeps nothing of the table that came before it. */
    roles[1].permission_count = COUNT(list);
    CHECK(accepted(&product)->role_count == 17u);
}

int main(void)
{
    a_role_gets_exactly_the_permissions_that_it_names();
    an_empty_table_leaves_the_administrator();
    every_published_permission_except_access_manage_is_accepted();
    a_role_name_outside_the_rule_is_refused();
    the_administrator_cannot_be_named_in_any_case();
    two_role_names_that_differ_only_in_case_are_refused();
    a_product_role_never_manages_accounts();
    a_permission_that_nobody_published_or_declared_is_refused();
    a_permission_listed_twice_in_a_role_is_refused();
    a_declared_permission_outside_the_rule_is_refused();
    a_count_without_an_array_is_refused();
    the_largest_table_is_accepted_and_one_more_entry_is_not();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
