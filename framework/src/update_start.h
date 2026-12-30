/* SPDX-License-Identifier: Apache-2.0 */
#ifndef UPDATE_START_H
#define UPDATE_START_H

/*
 * Crux's update agent in the framework (CONFIG_CRUX_FRAMEWORK_UPDATE): its start, the permissions
 * of its commands, the security event that says what became of the last update, and the interlock
 * between an update and a restart. ISO C and the public Crux headers only, so host tests run it
 * over the agent's own core (tests/framework/host/test_update_interlock.c). The commands join the
 * command line through their own module record.
 *
 * The interlock. A restart must not cut an update that writes the staging slot or a confirmation.
 * The agent has one lock for both, and crux_update_reset_prepare() takes it for a restart
 * (<crux/update_agent.h>). This module is the only code of an image that calls it, so whoever holds
 * the lock is either an operation of the agent or the restart below. Crux Reboot asks the
 * framework's policy twice (reboot_policy.h):
 *
 *   - at the request, on any thread: the lock is taken and given back at once, because the reset
 *     is still up to 16 s away;
 *   - just before the reset, on the reboot thread: the lock is kept through the stop of the
 *     application and the reset, so no update begins in between. When no reset follows, the reboot
 *     thread gives it back.
 *
 * An operation of the agent that hangs in storage would refuse every restart for ever. So a restart
 * is allowed over an operation that has reported no progress for the stall limit; the reset then
 * acts on the slots as a power loss does. The agent reports progress only while it holds its lock,
 * so a second update that was refused does not renew an old report. Both checks look: an operation
 * that began between the two, and has not reported yet, still shows the old report of the one
 * before it, so the last check accepts only the stall that the first one saw.
 *
 * Label: project-specific, on two documented Crux facilities, the reset reservation of the update
 * agent and the policy callback of Crux Reboot.
 */

#include "management_policy.h"

#include <crux/update_agent.h>

#include <stdbool.h>
#include <stdint.h>

/* The permissions of the update commands. The commands' own header is for the composition of an
 * image, so the texts are repeated here, and a host test compares them. */
#define UPDATE_PERMISSION_INSTALL "update.install"
#define UPDATE_PERMISSION_READ "update.read"

/* What the image adds to the roles, by what a role holds already: a role that reads the status
 * reads the update status, and one that manages accounts also installs, confirms, acknowledges and
 * cancels. */
#define UPDATE_GRANTS 3u
extern const management_grant_t crux_framework_update_grants[UPDATE_GRANTS];

/* Start the agent, log it, and record what became of the last update as the security event
 * update.outcome, which repeats at every boot until the image is confirmed, by an operator or by
 * the health check (update_trial.h), or an operator acknowledges. Once, on the start function's
 * thread, after the security events run and before a command can run. A failure refuses nothing:
 * the device runs on, and the commands answer that the agent is not ready. stall_ms is the stall
 * limit; 0 never allows a restart over an operation that runs. */
void crux_framework_update_start(const crux_update_config_t *config, uint32_t stall_ms);

/* A progress report of the agent, on the thread that called the agent. It takes no lock and never
 * waits. */
void crux_framework_update_progress(void);

/* The rule of a restart: NULL when it may go on, or the reason of a refusal, of at most 63 bytes.
 * last is true only just before the reset, on the reboot thread. */
const char *crux_framework_update_reset_reserve(bool last);

/* On the reboot thread, when no reset followed: give the agent back if the restart holds it. */
void crux_framework_update_reset_release(void);

/* Why a restart that nobody asked for must wait, or NULL: the running image is on trial, and any
 * reset would end the trial, or an installed image waits for the restart that starts it. Both are
 * the operator's or the health check's to decide. Also when the agent cannot say whether the image
 * is on trial: its status cannot be read, or it did not start, which lasts until a restart. An
 * operation that runs is not reported here, because crux_framework_update_reset_reserve() decides
 * about it. It takes no lock. */
const char *crux_framework_update_holds_reset(void);

/* On the reboot thread, in the planned reset of a factory reset: true when the restart goes on over
 * an operation of the agent that has stalled. The factory reset must then erase nothing, because
 * the stop of SSH would wait for the session of that operation. The log says so. */
bool crux_framework_update_refuses_erase(void);

#endif
