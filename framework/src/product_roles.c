/* SPDX-License-Identifier: Apache-2.0 */

#include "product_roles.h"

#include <stdbool.h>
#include <string.h>

#define DECLARED_PREFIX "product."
#define DECLARED_PREFIX_LENGTH (sizeof DECLARED_PREFIX - 1u)
/* The most permissions of one role: every published one except access.manage, and the product's. */
#define ROLE_PERMISSIONS_MAX (MANAGEMENT_PUBLISHED_PERMISSIONS - 1u + CRUX_APP_PERMISSIONS_MAX)

static const char
    *administrator_permissions[MANAGEMENT_PUBLISHED_PERMISSIONS + CRUX_APP_PERMISSIONS_MAX];
static management_role_t roles[1u + CRUX_APP_ROLES_MAX];
static management_policy_t policy;

/* The length of text, or maximum + 1 when it is longer, without a read beyond that. */
static size_t bounded_length(const char *text, size_t maximum)
{
    size_t length = 0u;

    while (length <= maximum && text[length] != '\0') {
        length++;
    }
    return length;
}

/* ASCII only, whatever the locale. */
static char lower(char character)
{
    if (character < 'A' || character > 'Z') {
        return character;
    }
    return (char)(character + ('a' - 'A'));
}

static bool same_name(const char *left, const char *right)
{
    size_t index = 0u;

    while (left[index] != '\0' && lower(left[index]) == lower(right[index])) {
        index++;
    }
    return lower(left[index]) == lower(right[index]);
}

static bool name_valid(const char *name)
{
    if (name == NULL) {
        return false;
    }
    const size_t length = bounded_length(name, CRUX_ACCESS_NAME_SIZE - 1u);

    if (length < 1u || length >= CRUX_ACCESS_NAME_SIZE) {
        return false;
    }
    for (size_t index = 0u; index < length; index++) {
        const char character = lower(name[index]);
        const bool letter_or_digit =
            (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9');

        if (!letter_or_digit && character != '_' && character != '.' && character != '-') {
            return false;
        }
    }
    return true;
}

static bool listed(const char *const *list, size_t count, const char *permission)
{
    for (size_t index = 0u; index < count; index++) {
        if (strcmp(list[index], permission) == 0) {
            return true;
        }
    }
    return false;
}

static const char *declared_refused(const crux_app_access_t *product, size_t index)
{
    const char *const permission = product->permissions[index];

    if (permission == NULL || strncmp(permission, DECLARED_PREFIX, DECLARED_PREFIX_LENGTH) != 0 ||
        permission[DECLARED_PREFIX_LENGTH] == '\0' ||
        bounded_length(permission, CRUX_ACCESS_PERMISSION_MAX) > CRUX_ACCESS_PERMISSION_MAX) {
        return "declared permission not valid";
    }
    return listed(product->permissions, index, permission) ? "declared permission listed twice"
                                                           : NULL;
}

static const char *name_refused(const crux_app_access_t *product, size_t index)
{
    const char *const name = product->roles[index].name;

    if (!name_valid(name)) {
        return "role name not valid";
    }
    if (same_name(name, MANAGEMENT_ROLE_ADMINISTRATOR)) {
        return "role name administrator is reserved";
    }
    for (size_t earlier = 0u; earlier < index; earlier++) {
        if (same_name(product->roles[earlier].name, name)) {
            return "role name used twice";
        }
    }
    return NULL;
}

/* The declared permissions of the product have passed their own check. */
static const char *permission_refused(const crux_app_access_t *product,
                                      const crux_access_role_t *role, size_t index)
{
    const management_role_t *const administrator = &crux_framework_mgmt_policy_get()->roles[0];
    const char *const permission = role->permissions[index];

    if (permission == NULL ||
        (!crux_framework_mgmt_role_holds(administrator, permission) &&
         !listed(product->permissions, product->permission_count, permission))) {
        return "permission not known";
    }
    if (strcmp(permission, MANAGEMENT_PERMISSION_ACCESS_MANAGE) == 0) {
        return "access.manage is for the administrator only";
    }
    return listed(role->permissions, index, permission) ? "permission listed twice" : NULL;
}

static product_roles_refusal_t check_role(const crux_app_access_t *product, size_t index)
{
    const crux_access_role_t *const role = &product->roles[index];
    product_roles_refusal_t refusal = {name_refused(product, index), index + 1u, 0u};

    if (refusal.reason != NULL) {
        return refusal;
    }
    if (role->permission_count > ROLE_PERMISSIONS_MAX) {
        refusal.reason = "too many permissions in a role";
        return refusal;
    }
    if (role->permissions == NULL && role->permission_count > 0u) {
        refusal.reason = "list missing";
        return refusal;
    }
    for (size_t at = 0u; refusal.reason == NULL && at < role->permission_count; at++) {
        refusal.reason = permission_refused(product, role, at);
        refusal.permission = at + 1u;
    }
    return refusal;
}

/* The counts first, so that nothing reads beyond a limit. */
static product_roles_refusal_t check(const crux_app_access_t *product)
{
    product_roles_refusal_t refusal = {0};

    if (product == NULL || (product->roles == NULL && product->role_count > 0u) ||
        (product->permissions == NULL && product->permission_count > 0u)) {
        refusal.reason = "list missing";
        return refusal;
    }
    if (product->role_count > CRUX_APP_ROLES_MAX) {
        refusal.reason = "too many roles";
        return refusal;
    }
    if (product->permission_count > CRUX_APP_PERMISSIONS_MAX) {
        refusal.reason = "too many declared permissions";
        return refusal;
    }
    for (size_t index = 0u; index < product->permission_count; index++) {
        refusal.reason = declared_refused(product, index);
        if (refusal.reason != NULL) {
            refusal.permission = index + 1u;
            return refusal;
        }
    }
    for (size_t index = 0u; index < product->role_count; index++) {
        refusal = check_role(product, index);
        if (refusal.reason != NULL) {
            return refusal;
        }
    }
    return (product_roles_refusal_t){0};
}

const management_policy_t *crux_framework_product_roles_policy(const crux_app_access_t *product,
                                                               product_roles_refusal_t *refusal)
{
    const management_policy_t *const own = crux_framework_mgmt_policy_get();
    const management_role_t *const administrator = &own->roles[0];
    size_t count = 0u;

    *refusal = check(product);
    if (refusal->reason != NULL) {
        return own;
    }
    for (size_t index = 0u; index < administrator->permission_count; index++) {
        administrator_permissions[count++] = administrator->permissions[index];
    }
    for (size_t index = 0u; index < product->permission_count; index++) {
        administrator_permissions[count++] = product->permissions[index];
    }
    roles[0] = (management_role_t){administrator->name, administrator_permissions, count};
    for (size_t index = 0u; index < product->role_count; index++) {
        const crux_access_role_t *const role = &product->roles[index];

        roles[index + 1u] =
            (management_role_t){role->name, role->permissions, role->permission_count};
    }
    policy = *own;
    policy.roles = roles;
    policy.role_count = product->role_count + 1u;
    return &policy;
}
