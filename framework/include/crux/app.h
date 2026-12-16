/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_APP_H
#define CRUX_APP_H

/*
 * The application interface of the framework: the descriptor that a product passes to the
 * framework's start function and the calls an application makes. The rules for the entries, threads
 * and deadlines are in <crux/framework.h>; status items and the parameter table are registered
 * through <crux/app_management.h>.
 */

#include <stddef.h>
#include <stdint.h>

#include <crux/framework.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What the framework gives an entry: the handle of every call below. Owned by the framework. */
typedef struct crux_app_context crux_app_context_t;

typedef enum {
    CRUX_APP_STOP_OPERATOR = 0,      /* an operator stop through device management */
    CRUX_APP_STOP_PLANNED_RESET = 1, /* a reset that software requested */
    CRUX_APP_STOP_FAULT = 2,         /* the application reported a fault */
} crux_app_stop_reason_t;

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
typedef struct crux_app {
    int (*init)(crux_app_context_t *context);
    int (*start)(crux_app_context_t *context);
    int (*stop)(crux_app_context_t *context, crux_app_stop_reason_t reason);
    void (*safe_state)(crux_app_context_t *context);
    void *user_data; /* returned by crux_app_user_data() */
} crux_app_t;

typedef enum {
    CRUX_APP_OK = 0,
    CRUX_APP_ERR_INVALID = -1,   /* a missing argument, a reload period of zero, a bad name */
    CRUX_APP_ERR_CLOSED = -2,    /* outside init */
    CRUX_APP_ERR_DUPLICATE = -3, /* the name or the table is registered already */
    CRUX_APP_ERR_FULL = -4,      /* beyond the free capacity */
} crux_app_result_t;

/* The user data of the descriptor. */
void *crux_app_user_data(const crux_app_context_t *context);

/* The handle that feeds one channel; its value stays the same across operator stops and starts. */
typedef struct {
    size_t index;
} crux_app_channel_t;

/*
 * Register a task watchdog channel requirement, inside init (section 4.4): a name of 1 to 31 bytes,
 * borrowed for the program's life, and a reload period above zero. No channel exists yet; the
 * framework activates it immediately before start, which feeds it once, and deletes it after a
 * successful stop. The capacity is CONFIG_TASK_WDT_CHANNELS less the framework's own channels.
 */
crux_app_result_t crux_app_channel_register(crux_app_context_t *context, const char *name,
                                            uint32_t reload_ms, crux_app_channel_t *channel);

/* Feed a channel from the thread that it supervises. Does nothing while it is not active. */
void crux_app_channel_feed(crux_app_context_t *context, crux_app_channel_t channel);

/*
 * The Crux File root (a crux_file_root_t value, for crux_file_open_at() and the other calls of
 * <crux/file.h> that take a root) that holds the application's data, or -1 when the build has no
 * storage or the volume did not mount. Valid from init on.
 */
int crux_app_data_root(const crux_app_context_t *context);

/* Read-only views (sections 4.6 and 4.7), from any thread. A runtime dependency that changes its
 * health is reported here and through the status service; the application decides its response. */
crux_framework_state_t crux_app_framework_state(const crux_app_context_t *context);
crux_framework_health_t crux_app_service_health(const crux_app_context_t *context,
                                                crux_framework_service_t service);

/*
 * Report a fault of the running application, from any of its threads. The framework handles it on
 * its own thread (section 4.8): stop with the reason CRUX_APP_STOP_FAULT, then safe_state,
 * then the channels and registrations are released, and the application stays in fault until a
 * reset. A report while the application is not running is dropped.
 */
void crux_app_report_fault(crux_app_context_t *context);

#ifdef __cplusplus
}
#endif

#endif
