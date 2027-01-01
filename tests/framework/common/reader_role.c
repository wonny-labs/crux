/* SPDX-License-Identifier: Apache-2.0 */

/* The role "reader" of the scenarios on native_sim, as a product defines its roles
 * (CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES). It reads what the framework shows and changes nothing. */

#include <stddef.h>

#include <crux/app_management.h>

static const char *const reader_permissions[] = {
    "status.read", "file.read", "app.read", "network.read", "update.read",
};

static const crux_access_role_t roles[] = {
    {
        .name = "reader",
        .permissions = reader_permissions,
        .permission_count = sizeof reader_permissions / sizeof reader_permissions[0],
    },
};

const crux_app_access_t crux_app_access = {
    .roles = roles,
    .role_count = sizeof roles / sizeof roles[0],
    .permissions = NULL,
    .permission_count = 0u,
};
