/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SUPERVISOR_PORT_H
#define SUPERVISOR_PORT_H

/*
 * The port of the supervisor (specification sections 4.1 to 4.4), implemented in the adapter zone
 * (framework/ports/zephyr/supervisor_zephyr.c): one thread in the supervisor band that holds the
 * single crux_watchdog_t token, the Zephyr task watchdog with one channel per supervised framework
 * thread and no hardware fallback, and the step deadlines of startup. The decisions are those of
 * supervision.h.
 *
 * Once per period the thread asks crux_framework_supervision_poll(). It feeds the Crux watchdog
 * only on SUPERVISION_FEED. On SUPERVISION_LATCH it stops feeding first, then writes the fault
 * record (crux_framework_recovery_fault()), and, when the watchdog is not armed, requests a
 * software reset with crux_system_reset(); with an armed watchdog the unfed watchdog resets the
 * device within T. While nothing is latched it calls the tick function of the configuration, on its
 * own thread.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "boot_record.h"

/* Called once per period on the supervisor thread while no fault is latched. */
typedef void (*supervisor_port_tick_t)(uint64_t now_ms);

typedef struct {
    uint32_t timeout_ms; /* T: the one watchdog timeout of the boot */
    uint32_t period_ms;  /* the supervisor's period; T is at least twice as long */
    supervisor_port_tick_t tick;
    /* Called once on the supervisor thread after a latched fault's record is written and before a
     * software reset: the application's safe_state (section 4.3). NULL for none. */
    void (*latched)(void);
} supervisor_port_config_t;

typedef enum {
    SUPERVISOR_PORT_ARMED = 0,     /* the thread runs and the hardware watchdog is armed */
    SUPERVISOR_PORT_NOT_ARMED = 1, /* the thread runs; Crux System did not arm the watchdog */
    SUPERVISOR_PORT_ERR = -1,      /* nothing started: a second start or an invalid configuration */
} supervisor_port_status_t;

/* Start the supervisor thread and arm the watchdog with T. *watchdog_status, when not NULL,
 * receives the crux_status_t of crux_watchdog_start(). */
supervisor_port_status_t crux_framework_supv_port_start(const supervisor_port_config_t *config,
                                                        int *watchdog_status);

/* A startup step begins and ends; the deadline counts from the begin. Zero: no deadline. */
void crux_framework_supv_port_step_begin(const char *name, uint32_t deadline_ms);
void crux_framework_supv_port_step_end(void);

/*
 * Activate a task watchdog channel, fed now. The name is borrowed for the program's life. Returns a
 * handle of zero or more, or a negative value when the table or the task watchdog is full. A handle
 * whose channel was deleted can be given again; a handle whose channel expired is never given
 * again.
 */
int crux_framework_supv_port_add_channel(const char *name, uint32_t reload_ms);

/* Feed the channel of a handle. */
void crux_framework_supv_port_feed_channel(int handle);

/* Delete the channel of a handle (an application channel after a successful stop, section 4.4). */
void crux_framework_supv_port_delete_channel(int handle);

/*
 * Latch a fault that the supervisor did not find itself (an application stop that returned an
 * error): feeding stops at once, and the supervisor's next pass writes the record, calls the
 * latched function and resets as for its own findings. A second latch changes nothing.
 */
void crux_framework_supv_port_latch(boot_fault_reason_t reason, const char *name);

/*
 * Whether a fault has been latched, or is due now and only waits for the supervisor's next pass: it
 * is then latched, so that the reset follows also when the caller's own is refused. True with its
 * reason and its name; false leaves both as they are. Any thread or interrupt; it never waits.
 */
bool crux_framework_supv_port_fault(boot_fault_reason_t *reason, char name[BOOT_NAME_SIZE]);

/*
 * The thread with the least unused stack, as the supervisor last measured it (about every ten
 * periods). False before the first measurement, or in an image without stack information.
 */
bool crux_framework_supv_port_stack_min(char *name, size_t size, uint32_t *unused_bytes);

/* Milliseconds since boot. */
uint64_t crux_framework_supv_port_uptime_ms(void);

/* Sleep for good: a stalled thread for a fault injection of the scenarios. */
void crux_framework_supv_port_stall(void);

/* Raise a fatal error on the calling thread, for a fault injection of the scenarios. */
void crux_framework_supv_port_fatal(void);

#endif
