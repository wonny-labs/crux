/* SPDX-License-Identifier: Apache-2.0 */
#ifndef WEB_START_H
#define WEB_START_H

/*
 * The web part of the management start, inside the composition zone: access_start.c calls it, and
 * management_start.c implements it. management_start.c is built only with
 * CONFIG_CRUX_FRAMEWORK_MANAGEMENT (framework/compose/CMakeLists.txt), and access_start.c calls
 * these functions only under that symbol, so an image without web management has no TLS
 * certificate, web server or listener.
 *
 * The order is the one of management_port.h: the check before anything starts, the TLS certificate
 * right after Access (step 3), and the listener after the services part (steps 5 to 7).
 */

#include <stdbool.h>

#include "../src/management_port.h"

/* Check what web management needs before any step begins: the bind address. False refuses the
 * whole start, as before the split. */
bool crux_framework_web_check(void);

/* Start the TLS certificate module once Access has started (step 3), with Crux's
 * require_existing_identity as given. A refusal is kept and turns only web management off; a
 * refused missing identity is also reported by crux_framework_mgmt_port_identity_missing(). */
void crux_framework_web_certificate_start(bool require_existing_identity);

/* Register the TLS material and start sessions, web management and the listener (steps 5 to 7),
 * once the services part has started configuration, status and the event thread. Returns
 * MANAGEMENT_PORT_ERR_TLS_CERTIFICATE when the certificate start had refused. */
management_port_status_t crux_framework_web_start(const management_port_config_t *config);

#endif
