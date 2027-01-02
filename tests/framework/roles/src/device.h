/* SPDX-License-Identifier: Apache-2.0 */
#ifndef DEVICE_H
#define DEVICE_H

/* What the scenarios of the roles share: an application with a status item behind a permission of
 * the product, the start of the framework with it, and the accounts. */

#include <stdbool.h>

#include <crux/access.h>

#define ADMINISTRATOR "administrator"
#define ADMINISTRATOR_PASSWORD "quokka vexillum zymurgy"

#define SERVICE_ROLE "Service"
#define OBSERVER_ROLE "Observer"
#define CALIBRATION_PERMISSION "product.calibration"
#define CALIBRATION_ITEM "calibration.offset"

/* Start the framework with the application, once per program, and return all that the log says. */
const char *device_start(void);

/* How often the framework called the start entry of the application. */
unsigned device_application_starts(void);

/* Make the first account on the serial command line. */
void device_setup(void);

crux_access_result_t device_login(const char *user, const char *password,
                                  crux_access_session_t *session);

/* A session of the first account. */
crux_access_session_t device_administrator(void);

/* True when the session may use the permission. */
bool device_permitted(crux_access_session_t session, const char *permission);

/* Look for a status item among those that the session sees. With text, a text item also has to have
 * this value. */
bool device_shows(crux_access_session_t session, const char *name, const char *text);

/* What the next three functions check is the same for each start with the administrator only.
 * refused says whether the image has a table that was refused, which degrades Access and holds the
 * application. */

/* Start, and find every text in the log. */
void administrator_only_start(bool refused, const char *reason, const char *roles);

/* The administrator sets up the device, logs in and has the published permissions; those that the
 * table declares are gone. */
void administrator_only_login(bool refused);

/* No account gets a role of the table, and a second administrator does get its role. */
void administrator_only_accounts(void);

#endif
