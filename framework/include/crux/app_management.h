/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_APP_MANAGEMENT_H
#define CRUX_APP_MANAGEMENT_H

/*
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

#include <crux/app.h>
#include <crux/config_service.h>
#include <crux/management_status.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The permissions of the commands that an application module adds to the command line: app.read for
 * a command that only shows something, app.write for one that changes something. The framework
 * gives app.read to both of its roles and app.write to the administrator, only in an image that has
 * a command record of an application module. Without a successful init in this boot, in safe mode,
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
