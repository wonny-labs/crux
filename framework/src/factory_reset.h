/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FACTORY_RESET_H
#define FACTORY_RESET_H

/*
 * The mark that makes a planned reset a factory reset, and how an operator's request sets it
 * (specification section 5.3). ISO C and <crux/reboot.h> only, so that a host test runs it with
 * Crux's own reboot service (tests/framework/host/test_factory_reset.c).
 *
 * The reboot thread asks Crux Reboot for the restart itself, between two of its passes, on behalf
 * of the thread that serves the command. No restart is being carried out then, because only that
 * thread carries one out. So a request that Crux Reboot accepts, whether it starts a restart or
 * joins one that waits, belongs to the next restart that the thread carries out, and the mark is
 * set, used and withdrawn on one thread, in that order. A request that Crux Reboot refuses never
 * sets the mark, and one that cannot be asked in time, because a restart is being carried out, is
 * taken back: when in doubt this request erases nothing, and the operator is told. A factory reset
 * that was accepted before it goes on.
 *
 * Label: project-specific, on the documented rule of Crux Reboot that a composition can call
 * crux_reboot_work_once() on a thread of its own.
 */

#include <crux/reboot.h>

#include <stdbool.h>
#include <stdint.h>

/* How long the asking thread waits, longer than the pause of the reboot thread between two passes
 * and shorter than a restart that it carries out. It waits a second time at most, when an answer
 * to an earlier request came late. */
#define FACTORY_RESET_ANSWER_MS 3000u

typedef struct {
    /* crux_reboot_request(), on the reboot thread. */
    crux_reboot_result_t (*request)(crux_access_session_t session,
                                    char reason[CRUX_REBOOT_REASON_SIZE]);
    /* On the asking thread: wait for answered(). False when the time is over. */
    bool (*wait)(uint32_t timeout_ms);
    /* On the reboot thread: end the wait. */
    void (*answered)(void);
} factory_reset_port_t;

/*
 * Ask for a restart that is a factory reset, on the thread of the session, never on the reboot
 * thread. True when Crux Reboot was asked: result then holds its answer, and reason the text of a
 * refusal. CRUX_REBOOT_OK is the only answer after which something is erased. False when the
 * request was not taken in time, or another one waits: this request erases nothing.
 */
bool crux_framework_factory_reset_ask(const factory_reset_port_t *port,
                                      crux_access_session_t session, crux_reboot_result_t *result,
                                      char reason[CRUX_REBOOT_REASON_SIZE]);

/* On the reboot thread, between two passes (reboot_policy.h): ask Crux Reboot for a request that
 * waits, and set the mark when it accepts. */
void crux_framework_factory_reset_serve(const factory_reset_port_t *port);

/* On the reboot thread: whether the mark was set, and clear it. The planned reset takes it before
 * it erases, and a restart that ended without a reset takes it to withdraw it. */
bool crux_framework_factory_reset_take(void);

#endif
