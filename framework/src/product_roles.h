/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PRODUCT_ROLES_H
#define PRODUCT_ROLES_H

/*
 * The roles of a product (crux_app_access_t of <crux/app_management.h>, which has the rules): the
 * check of the table, and the policy that it makes together with the administrator of
 * management_policy.h. ISO C and the public Crux headers only, so a host test runs it.
 */

#include "management_policy.h"

#include <crux/app_management.h>

#include <stddef.h>

/* Why a table was refused. Roles and permissions count from 1, and 0 means that the reason is about
 * none; a permission without a role is a declared one. */
typedef struct {
    const char *reason; /* NULL: accepted */
    size_t role;
    size_t permission;
} product_roles_refusal_t;

/*
 * The policy of an image with this table: the administrator first, then the roles of the product in
 * their order. After a refusal it is crux_framework_mgmt_policy_get(), the administrator without
 * the permissions of the product. The policy is static and borrows the texts of the table; the next
 * call changes it. One thread, before Access starts.
 */
const management_policy_t *crux_framework_product_roles_policy(const crux_app_access_t *product,
                                                               product_roles_refusal_t *refusal);

#endif
