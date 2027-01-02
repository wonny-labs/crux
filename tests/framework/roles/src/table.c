/* SPDX-License-Identifier: Apache-2.0 */

/* The table of the product in the scenarios of the roles. With ROLES_INVALID its second role also
 * names access.manage, which the framework refuses. */

#include <crux/app_management.h>

#include "device.h"

#define COUNT(list) (sizeof(list) / sizeof((list)[0]))

static const char *const service[] = {
    CRUX_MGMT_STATUS_PERMISSION_READ,
    CRUX_APP_PERMISSION_WRITE,
    CALIBRATION_PERMISSION,
};
static const char *const observer[] = {
    CRUX_MGMT_STATUS_PERMISSION_READ,
#ifdef ROLES_INVALID
    CRUX_ACCESS_PERMISSION_MANAGE,
#endif
};
static const crux_access_role_t roles[] = {
    {.name = SERVICE_ROLE, .permissions = service, .permission_count = COUNT(service)},
    {.name = OBSERVER_ROLE, .permissions = observer, .permission_count = COUNT(observer)},
};
static const char *const own[] = {CALIBRATION_PERMISSION};

const crux_app_access_t crux_app_access = {
    .roles = roles,
    .role_count = COUNT(roles),
    .permissions = own,
    .permission_count = COUNT(own),
};
