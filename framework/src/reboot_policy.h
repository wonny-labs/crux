/* SPDX-License-Identifier: Apache-2.0 */
#ifndef REBOOT_POLICY_H
#define REBOOT_POLICY_H

/*
 * The framework's policy for Crux Reboot, the operator reset marker and the order of one pass of
 * the reboot thread (specification section 5.1, gap C14). Plain C with ISO C includes only
 * (tests/framework/host/test_reboot_policy.c).
 *
 * The framework starts no Crux reboot worker. Its own reboot thread calls crux_reboot_work_once(),
 * which carries out an accepted request on the calling thread and asks the policy a second time
 * just before the reset. So a policy call that allows the restart on the reboot thread during
 * crux_reboot_work_once() is the last step before the reset, and only that call plans the reset and
 * writes the marker. When crux_reboot_work_once() returns, no reset happened, and the reboot thread
 * clears a marker that the call left.
 *
 * When crux_reboot_work_once() returns true, it carried out a request and the request ended
 * without a reset (a refusal at the second check or a failure). The pass then withdraws what was
 * marked for that reset (request_ended). A factory reset is asked for on the reboot thread itself,
 * before crux_reboot_work_once() and never during it (serve_requests, factory_reset.h), so what is
 * marked at that point belongs to the request that ended and to no later one. A pass that carried
 * out nothing withdraws nothing.
 *
 * The port is implemented in the adapter zone (framework/ports/zephyr/reboot_zephyr.c), which knows
 * the reboot thread and writes the retained region; the composition zone registers
 * crux_framework_reboot_policy_allow() as the Crux Reboot policy callback
 * (framework/compose/supervision_start.c). Documented but optional: <crux/reboot.h> says that a
 * composition with no worker thread calls crux_reboot_work_once() itself.
 */

#include <stdbool.h>

typedef struct {
    /* True when the caller is the framework's reboot thread. */
    bool (*on_reboot_thread)(void);
    /* The framework's judgement of the restart: true allows it. Any thread. */
    bool (*restart_allowed)(void);
    /* The reset is next: stop the application and run a factory reset that was asked for. */
    void (*planned_reset)(void);
    /* Set or clear the operator reset marker in the retained region. */
    void (*marker_write)(bool set);
    /* Ask Crux Reboot for a factory reset that an operator's thread posted. */
    void (*serve_requests)(void);
    /* One crux_reboot_work_once(): true when a request ended in a refusal or a failure. */
    bool (*work_once)(void);
    /* A carried-out request ended without a reset: withdraw what was marked for the reset. */
    void (*request_ended)(void);

    /* The three below belong together: all of them, or NULL in an image without an update agent. */

    /* The rule of an update that runs, asked once restart_allowed() has allowed the restart: NULL
     * when the restart may go on, or the reason of the refusal. last is true just before the reset;
     * what the call then reserved stays reserved until reset_release(). Any thread when last is
     * false, and the reboot thread otherwise (update_start.h). */
    const char *(*reset_reserve)(bool last);
    /* After the pass, when no reset followed. It does nothing when nothing is reserved. */
    void (*reset_release)(void);
    /* A refusal just before the reset, which no command answers any more. */
    void (*refused_late)(const char *reason);
} reboot_policy_port_t;

/*
 * The body of the Crux Reboot policy callback: the framework's judgement, and the planned reset
 * with its marker when the restart is allowed on the reboot thread as the last step before the
 * reset. The first check of a request that this thread asks for is not that step. False for a NULL
 * or incomplete port. reason, which may be NULL, gets the text of a refusal, of at most 63 bytes.
 */
bool crux_framework_reboot_policy_allow(const reboot_policy_port_t *port, const char **reason);

/* One pass of the reboot thread: ask for a factory reset that waits, then crux_reboot_work_once(),
 * then clear a marker that it left, and call request_ended when the call carried out a request that
 * ended without a reset. */
void crux_framework_reboot_policy_pass(const reboot_policy_port_t *port);

/* What the reset at the end of an update's trial needs besides the port. All four are set. */
typedef struct {
    /* A bounded wait for the security events and the saves that are under way. */
    void (*settle)(void);
    /* True while the running image is still on trial. Asked before the application stops, and
     * again after it, because an operation that hung in the agent can go on meanwhile. */
    bool (*wanted)(void);
    /* The image was confirmed after that answer: say that the restart keeps it. */
    void (*kept)(void);
    /* Reset the device. It returns only when that failed. */
    void (*reset)(void);
} reboot_trial_reset_t;

/*
 * On the reboot thread, outside a pass: the planned reset that ends the trial of an image that did
 * not become healthy (update_trial.h). It has the checks and the steps of an operator's restart,
 * but no operator reset marker, so the next boot counts a fault reset. Crux Reboot does not carry
 * it out, because its request needs the session of a user (<crux/reboot.h>). It returns only when
 * no reset happened, with the reason, and the update agent is then free. The port must have the
 * members of an update.
 */
const char *crux_framework_reboot_policy_trial_reset(const reboot_policy_port_t *port,
                                                     const reboot_trial_reset_t *trial);

/* What the reset after an alarm that lasts needs besides the port. All four are set. */
typedef struct {
    /* Why the reset must wait, or NULL. Asked first, and again just before the application stops.
     */
    const char *(*hold)(void);
    /* A bounded wait for the security events and the saves that are under way. */
    void (*settle)(void);
    /* The reset is certain now: say so, while the log files still take lines. */
    void (*begin)(void);
    /* Leave the record of the cause and reset the device. It returns only when that failed. */
    void (*reset)(void);
} reboot_alarm_reset_t;

/*
 * On the reboot thread, outside a pass: the planned reset after an alarm that lasts
 * (alarm_reset.h), in an image with or without the members of an update. It has the checks and the
 * steps of an operator's restart, and its marker too, so the next boot counts no fault reset. It
 * returns only when no reset happened, with the reason, and the update agent is then free.
 */
const char *crux_framework_reboot_alarm_reset(const reboot_policy_port_t *port,
                                              const reboot_alarm_reset_t *alarm);

/* The port of this image (framework/ports/zephyr/reboot_zephyr.c). */
const reboot_policy_port_t *crux_framework_reboot_policy_port(void);

#endif
