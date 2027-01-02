/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_APP_MANAGEMENT_H
#define CRUX_APP_MANAGEMENT_H

/*
 * Status: Experimental, for the roles of a product and the permissions of the file areas.
 *
 * The registrations of the application interface that device management shows (specification
 * section 3.2): status items, which the framework adds to the Crux status service, and one
 * parameter table, which it adds to the Crux configuration service. They take the Crux types as
 * they are; the framework wraps neither service. Both are made inside init, which runs before the
 * two services start (startup steps 5 to 7), and only in a build with the framework's Access
 * service (CONFIG_CRUX_FRAMEWORK_ACCESS), with or without web management.
 *
 * After a fault or a failed start the registrations are released: each status item then answers
 * CRUX_ERR_NOT_READY, and the framework withdraws each parameter with
 * crux_config_service_disable(), so that a read answers it as missing
 * (CRUX_CONFIG_SERVICE_ERR_NOT_FOUND). The withdrawal follows the release on the application
 * thread. While the configuration service is busy, for example with a save, the supervisor retries
 * it once per period until it succeeds. It cannot be undone in that boot. The table stays borrowed
 * for the program's life, because the service keeps pointing at it. After a failed init no
 * parameter reaches the service.
 */

#include <stddef.h>

#include <crux/access.h>
#include <crux/app.h>
#include <crux/config_service.h>
#include <crux/management_status.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The permissions of the commands that an application module adds to the command line: app.read for
 * a command that only shows something, app.write for one that changes something. The
 * administrator has both, and a role of the product has those that it names (crux_app_access_t).
 * Without a successful init in this boot, in safe mode,
 * once a fault is latched and recorded and once the registrations are released, every such command
 * answers "service unavailable". An app.write command also needs a running application and is
 * refused from the moment a stop begins.
 *
 * A handler runs on the thread of its session, so it never drives an output itself. It stores a
 * request for an application thread that stop ends, and start clears waiting requests before that
 * thread runs. The framework checks once, before the handler: a command that passed the check
 * before a stop began still runs to its end, during the stop or after it. So store the request
 * before anything that waits, such as a prompt or output.
 */
#define CRUX_APP_PERMISSION_READ "app.read"
#define CRUX_APP_PERMISSION_WRITE "app.write"

/** @brief Permission to read the file area "update", with CONFIG_CRUX_FRAMEWORK_FILE_AREA. */
#define CRUX_APP_PERMISSION_FILE_READ "file.read"
/** @brief Permission to write the file area "update", with CONFIG_CRUX_FRAMEWORK_FILE_AREA. */
#define CRUX_APP_PERMISSION_FILE_WRITE "file.write"
/** @brief Permission to read the log files, which hold the names of users and what they did. */
#define CRUX_APP_PERMISSION_LOG_READ "log.read"

/** @brief The most roles of a product, without the administrator. */
#define CRUX_APP_ROLES_MAX 16u
/** @brief The most permissions that a product defines itself. */
#define CRUX_APP_PERMISSIONS_MAX 16u

/**
 * @brief The roles of a product, with CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES.
 *
 * The framework itself has one role, "administrator", which holds every published permission
 * (docs/framework/capabilities.md, "Published permissions") and those that the product declares
 * here. A role of the product holds exactly the permissions that it names.
 *
 * The start refuses the whole table, and runs with the administrator only, when
 *   - a role name is not 1 to 31 characters of A-Z, a-z, 0-9, "_", "." and "-", is "administrator"
 *     in any case, or equals another one without regard to case;
 *   - a role names access.manage, a permission that is neither published nor declared here, or the
 *     same permission twice;
 *   - a declared permission does not start with "product.", has nothing after it, is longer than 63
 *     characters, or is declared twice;
 *   - an array has more entries than the limits above, or is missing while its count is not zero.
 * A published permission of a feature that the image does not have is accepted, so one table serves
 * every image of a product. After a refusal the log gives the reason. With health supervision,
 * Access is then degraded, and the health check does not confirm an update.
 *
 * Everything is borrowed for the program's life.
 */
typedef struct {
    const crux_access_role_t *roles; /**< Without the administrator. */
    size_t role_count;               /**< Entries in roles, at most CRUX_APP_ROLES_MAX. */
    const char *const *permissions;  /**< Those that the product itself defines. */
    size_t permission_count; /**< Entries in permissions, at most CRUX_APP_PERMISSIONS_MAX. */
} crux_app_access_t;

/**
 * @brief The table of the product, which defines it in an image with
 * CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES. Without a definition, that image does not link.
 */
extern const crux_app_access_t crux_app_access;

/*
 * Register the application's status items, once, inside init. The array and its strings are
 * borrowed for the program's life, and each item follows the rules of <crux/management_status.h>
 * (name, required permission, a source that neither blocks nor touches storage). At most
 * CONFIG_CRUX_FRAMEWORK_APP_STATUS_ITEMS items.
 */
crux_app_result_t crux_app_status_register(crux_app_context_t *context,
                                           const crux_mgmt_status_item_t *items, size_t count);

/*
 * Register the application's parameter table, once, inside init. The entries follow the rules of
 * <crux/config_service.h>, and the application loads each parameter before init returns. At most
 * CRUX_CONFIG_SERVICE_MAX entries, five fewer with CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS, one more
 * fewer with its second interface (CONFIG_CRUX_NETWORK_SETTINGS_SECOND) and two fewer with
 * CONFIG_CRUX_FRAMEWORK_LOG_FILE, whose own entries share the table.
 */
crux_app_result_t crux_app_parameters_register(crux_app_context_t *context,
                                               const crux_config_service_entry_t *entries,
                                               size_t count);

#ifdef __cplusplus
}
#endif

#endif
