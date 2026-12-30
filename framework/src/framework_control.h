/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FRAMEWORK_CONTROL_H
#define FRAMEWORK_CONTROL_H

/*
 * The operator stop and operator start of the application (specification sections 4.4 and 4.8),
 * which device management requests. The start function implements them (framework/src/framework.c)
 * and carries each out on the application thread, so the calling thread of device management does
 * not wait for the application. The composition zone offers them as the serial commands
 * "application stop" and "application start" (framework/compose/supervision_start.c).
 */

#include <stdbool.h>

#include "app_commands.h"
#include "image_trial.h"

typedef enum {
    FRAMEWORK_CONTROL_REQUESTED = 0,  /* posted to the application thread */
    FRAMEWORK_CONTROL_NO_APPLICATION, /* the image has no application */
    FRAMEWORK_CONTROL_STARTING,       /* startup supervision has not ended yet */
    FRAMEWORK_CONTROL_RESETTING,      /* a planned reset is under way */
} framework_control_t;

framework_control_t crux_framework_control_app_stop(void);
framework_control_t crux_framework_control_app_start(void);

/* Whether a command of an application module may run now (app_commands.h), for the guard of the
 * command line, on the thread of any session. It reads atomics, takes no lock and never waits. */
bool crux_framework_control_app_command(app_command_access_t access);

/*
 * The rules of a stop and a start that an operator requests and of a planned reset are in
 * app_requests.h: the newest operator request wins, and a planned reset refuses later starts and
 * drops a waiting one.
 */

/* True while the application is stopped, by an operator or by a planned reset that did not happen,
 * and while a stop runs or an operator's stop waits. An application in fault is not stopped. Any
 * thread; it never waits. */
bool crux_framework_control_stopped_app(void);

/*
 * The framework's judgement of a restart through Crux Reboot, on any thread: false while the step
 * table of an image with an application runs, because step 12 may be about to call start or may be
 * inside it, and a reset then would skip stop and safe_state. True for an image without an
 * application.
 */
bool crux_framework_control_may_restart(void);

/*
 * Before a planned reset (specification section 3.3), on the framework's reboot thread just before
 * Crux Reboot resets the device, after crux_framework_control_may_restart() returned true: refuse
 * later operator requests, then stop a running application with the reason planned reset on the
 * application thread and wait until that stop and its safe_state have run. The wait is bounded by
 * the stop's deadline, which the supervisor enforces. When the restart is a factory reset
 * (factory_reset.h, specification section 5.3), then run the data part
 * (crux_framework_mgmt_port_factory_reset()), before the operator reset marker is written.
 */
void crux_framework_control_planned_reset(void);

/* After a pass of the reboot thread: no reset happened, so operator requests are accepted again. */
void crux_framework_control_reset_abandoned(void);

/*
 * On the reboot thread, after crux_reboot_work_once() carried out a request that ended without a
 * reset (reboot_policy.h): withdraw a factory reset mark, so that a later restart that someone
 * without access.manage requests erases nothing (specification sections 5.3 and 6.2).
 */
void crux_framework_control_restart_ended(void);

/*
 * On the reboot thread, in an image with the update commands: Crux Reboot's last check before the
 * reset refused the restart. The command that asked for it has answered long before, so the reason
 * goes to the log.
 */
void crux_framework_control_refused_late(const char *reason);

/* The application's safe_state when init has succeeded, on the calling thread, before the reset of
 * crux_app_restart(). */
void crux_framework_control_safe_state(void);

/* The name of the stop call in the log and in the record of a fault. */
#define CALL_STOP "app stop"

/* Whether a stop of the application has failed in this boot. It is so before the supervisor learns
 * of it. */
bool crux_framework_control_stop_failed(void);

/*
 * What the health verdict of a new image reads, now, for the reboot thread (update_trial.h). It
 * reads atomics and the state of the application and never waits. The configuration counts as
 * compatible once its service has started: Crux replaces a stored value of an incompatible schema
 * with the default (specification section 5.4) and reports nothing more.
 */
void crux_framework_control_image_health(image_health_inputs_t *inputs);

#endif
