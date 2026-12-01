/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_FWK_H
#define CRUX_FWK_H

/*
 * The controller framework: the start function that composes the Crux services of a device, and the
 * application interface of specification section 3. A product's main() calls the start function
 * once, from the main thread, after the Zephyr network configuration has brought the interface up;
 * the base image of this repository does the same with no application.
 *
 * The start function starts the services that the build turns on
 * (CONFIG_CRUX_FWK_*) in the order of framework/src/framework.c, logs the name and
 * result of each step through Crux Logging under the tag "framework", and returns. A service that
 * fails is reported and the controller runs without it; only a clock that does not answer stops
 * startup. With health supervision (CONFIG_CRUX_FWK_SUPERVISION) the function also
 * decides normal boot or safe mode, arms the watchdog and supervises its steps, and the framework
 * owns k_sys_fatal_error_handler(). Call it from a thread below the supervisor's priority (7), for
 * example the main thread with CONFIG_MAIN_THREAD_PRIORITY=8.
 *
 * The application interface needs health supervision. The framework runs no execution thread for
 * the application: init, start and stop are called from one framework thread ("application"), in
 * that order and never at the same time, and each returns within its deadline (Kconfig
 * CONFIG_CRUX_FWK_DEADLINE_*); a deadline that passes resets the device. The application
 * creates its own threads with Zephyr and calls Crux's public interfaces directly for logging,
 * time, sockets, files under its data root and configuration reads; the framework wraps none of
 * them. The application may not block a framework thread, take a framework lock or call device
 * management. Status items and the parameter table are registered through
 * <crux/fwk/framework_management.h>.
 *
 * Stability: the lowest tier (specification section 3.4). The interface changes until a first real
 * runtime consumer has validated it.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    CRUX_FWK_OK = 0,                   /* Startup ran; failed services were reported. */
    CRUX_FWK_ERR_ALREADY_STARTED = -1, /* A second call; nothing ran. */
    CRUX_FWK_ERR_STARTUP = -2,         /* A required phase failed and startup stopped. */
    /* A descriptor without a mandatory entry, or an application in a build without health
     * supervision; nothing ran. */
    CRUX_FWK_ERR_INVALID_DESCRIPTOR = -3,
} crux_fwk_status_t;

/* What the framework gives an entry: the handle of every call below. Owned by the framework. */
typedef struct crux_fwk_app_context crux_fwk_app_context_t;

typedef enum {
    CRUX_FWK_APP_STOP_OPERATOR = 0,      /* an operator stop through device management */
    CRUX_FWK_APP_STOP_PLANNED_RESET = 1, /* a reset that software requested */
    CRUX_FWK_APP_STOP_FAULT = 2,         /* the application reported a fault */
} crux_fwk_app_stop_reason_t;

/*
 * The descriptor (section 3.1). Every entry is mandatory. Each is specified by the results it
 * guarantees and the time it may take:
 *   init        registers every channel requirement, status item and parameter table that the
 *               application needs; nothing is registered later. It may read its data root, and does
 *               not depend on configuration, time, web management or the command line, which start
 *               after it. On failure nothing that it started still runs.
 *   start       on success, the threads that feed the activated channels run and feed within
 *               their reload periods; on failure every thread that it created has ended before it
 *               returns.
 *   stop        on success every thread of the application has ended. An error return or a
 *               missed deadline is a hang: the device resets. A thread's last feed must come less
 *               than its reload period before stop returns, because the channel is deleted only
 *               then.
 *   safe_state  puts the outputs into the product's safe state and never blocks. It can run at
 *               the same time as the application's threads (from the supervisor before a reset),
 *               so it is idempotent, takes no lock, allocates nothing and logs nothing.
 * An entry returns 0 for success. The descriptor is borrowed for the program's life.
 */
typedef struct {
    int (*init)(crux_fwk_app_context_t *context);
    int (*start)(crux_fwk_app_context_t *context);
    int (*stop)(crux_fwk_app_context_t *context, crux_fwk_app_stop_reason_t reason);
    void (*safe_state)(crux_fwk_app_context_t *context);
    void *user_data; /* returned by crux_fwk_app_user_data() */
} crux_fwk_app_t;

/*
 * Start the framework once. app is the product's descriptor, or NULL for no application (the base
 * image). A second call, and a descriptor without a mandatory entry, are refused.
 */
crux_fwk_status_t crux_fwk_start(const crux_fwk_app_t *app);

typedef enum {
    CRUX_FWK_APP_OK = 0,
    CRUX_FWK_APP_ERR_INVALID = -1,   /* a missing argument, a reload period of zero, a bad name */
    CRUX_FWK_APP_ERR_CLOSED = -2,    /* outside init */
    CRUX_FWK_APP_ERR_DUPLICATE = -3, /* the name or the table is registered already */
    CRUX_FWK_APP_ERR_FULL = -4,      /* beyond the free capacity */
} crux_fwk_app_result_t;

/* The user data of the descriptor. */
void *crux_fwk_app_user_data(const crux_fwk_app_context_t *context);

/* The handle that feeds one channel; its value stays the same across operator stops and starts. */
typedef struct {
    size_t index;
} crux_fwk_app_channel_t;

/*
 * Register a task watchdog channel requirement, inside init (section 4.4): a name of 1 to 31 bytes,
 * borrowed for the program's life, and a reload period above zero. No channel exists yet; the
 * framework activates it immediately before start, which feeds it once, and deletes it after a
 * successful stop. The capacity is CONFIG_TASK_WDT_CHANNELS less the framework's own channels.
 */
crux_fwk_app_result_t crux_fwk_app_channel_register(crux_fwk_app_context_t *context,
                                                    const char *name, uint32_t reload_ms,
                                                    crux_fwk_app_channel_t *channel);

/* Feed a channel from the thread that it supervises. Does nothing while it is not active. */
void crux_fwk_app_channel_feed(crux_fwk_app_context_t *context, crux_fwk_app_channel_t channel);

/*
 * The Crux File root (a crux_file_root_t value, for crux_file_open_at() and the other calls of
 * <crux/file.h> that take a root) that holds the application's data, or -1 when the build has no
 * storage or the volume did not mount. Valid from init on.
 */
int crux_fwk_app_data_root(const crux_fwk_app_context_t *context);

typedef enum {
    CRUX_FWK_STATE_STARTING = 0,
    CRUX_FWK_STATE_OPERATIONAL,
    CRUX_FWK_STATE_DEGRADED,
    CRUX_FWK_STATE_RECOVERY,
} crux_fwk_state_t;

typedef enum {
    CRUX_FWK_SERVICE_NETWORK = 0,
    CRUX_FWK_SERVICE_STORAGE,
    CRUX_FWK_SERVICE_ACCESS,
    CRUX_FWK_SERVICE_CONFIGURATION,
    CRUX_FWK_SERVICE_STATUS,
    CRUX_FWK_SERVICE_TIME,
    CRUX_FWK_SERVICE_WEB,
    CRUX_FWK_SERVICE_COMMAND_LINE,
    CRUX_FWK_SERVICE_COUNT,
} crux_fwk_service_t;

typedef enum {
    CRUX_FWK_HEALTH_ABSENT = 0, /* left out at build time */
    CRUX_FWK_HEALTH_HEALTHY,
    CRUX_FWK_HEALTH_DEGRADED, /* running with a reported failure */
    CRUX_FWK_HEALTH_FAILED,   /* start failed or stopped */
} crux_fwk_health_t;

/* Read-only views (sections 4.6 and 4.7), from any thread. A runtime dependency that changes its
 * health is reported here and through the status service; the application decides its response. */
crux_fwk_state_t crux_fwk_app_controller_state(const crux_fwk_app_context_t *context);
crux_fwk_health_t crux_fwk_app_service_health(const crux_fwk_app_context_t *context,
                                              crux_fwk_service_t service);

/*
 * Report a fault of the running application, from any of its threads. The framework handles it on
 * its own thread (section 4.8): stop with the reason CRUX_FWK_APP_STOP_FAULT, then safe_state,
 * then the channels and registrations are released, and the application stays in fault until a
 * reset. A report while the application is not running is dropped.
 */
void crux_fwk_app_report_fault(crux_fwk_app_context_t *context);

#endif
