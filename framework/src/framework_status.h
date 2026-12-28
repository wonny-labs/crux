/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FRAMEWORK_STATUS_H
#define FRAMEWORK_STATUS_H

/*
 * What the framework shows through the status service (specification section 4.3, "Reporting"):
 * the device state, the application state, safe mode, the boot counter and how the boot was
 * classified, the watchdog state, the last-fault record, the thread with the least unused stack,
 * the application's report-only channel that is late and the health of each service. The start
 * function implements these (framework/src/framework.c); the composition zone adds them to the
 * status service as project items (framework/compose/supervision_start.c). Each call copies a value
 * that the framework keeps, does not block and touches no storage, as a status item source must.
 * The texts use lower-case words, digits, spaces and hyphens only.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void crux_framework_status_device(char *text, size_t size);
void crux_framework_status_app(char *text, size_t size);
bool crux_framework_status_safe_mode(void);
uint32_t crux_framework_status_boot_counter(void);
void crux_framework_status_boot(char *text, size_t size);
void crux_framework_status_watchdog(char *text, size_t size);
void crux_framework_status_last_fault(char *text, size_t size);
void crux_framework_status_stack(char *text, size_t size);

/* The name of the application's first report-only channel, in the order of registration, that is
 * not fed within its reload period (service_alarm.h), or none. */
void crux_framework_status_late_channel(char *text, size_t size);

/* The health of one service (service_id_t of device_state.h) as the status service shows it:
 * absent, healthy, degraded or failed. */
void crux_framework_status_health(int service, char *text, size_t size);

/* The health of SSH, SFTP included, in the same words, in an image with SSH: absent before its
 * start and after its stop, degraded while its threads make no progress (service_alarm.h). SSH is
 * not one of the services above, so no application can require it and no device state follows it.
 */
void crux_framework_status_ssh(char *text, size_t size);

/* False once the application's registrations have been released, and with no application. */
bool crux_framework_status_app_items(void);

#endif
