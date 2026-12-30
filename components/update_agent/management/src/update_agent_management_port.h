/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The private event port of the update commands. A composition links one provider:
 * update_agent_management_events.c over the security events, or a test's recording fake.
 *
 * It also declares what the commands tell the progress port (update_agent_management_progress.c).
 *
 * The event port is called on the command's session thread, after the agent's call has returned,
 * and never with the agent's lock held. It must not call the agent, Access or the File service.
 */
#ifndef CRUX_UPDATE_AGENT_MANAGEMENT_PORT_H
#define CRUX_UPDATE_AGENT_MANAGEMENT_PORT_H

#include <crux/access.h>
#include <crux/update_agent.h>

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    /** Every check passed, the image is staged and the test boot is requested. */
    CRUX_UPDATE_MANAGEMENT_EVENT_REQUESTED = 1,
    /** Refused before any write: the slot and the attempt record are unchanged. Also a refused
     *  confirm, acknowledge or cancel. */
    CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED = 2,
    /** An attempt failed after its checks, a confirm could not be written (reason IO), or an
     *  acknowledge could not clear the attempt record (reason RECORD). */
    CRUX_UPDATE_MANAGEMENT_EVENT_FAILED = 3,
    /** The agent accepted a cancel of the running attempt. */
    CRUX_UPDATE_MANAGEMENT_EVENT_CANCELLED = 4,
    /** The running image was confirmed. */
    CRUX_UPDATE_MANAGEMENT_EVENT_CONFIRMED = 5,
    /** An outcome or a failure was acknowledged, which cleared the attempt record. */
    CRUX_UPDATE_MANAGEMENT_EVENT_ACKNOWLEDGED = 6,
    /** Serial recovery was asked for at the next restart; with a reason other than CRUX_UPDATE_OK,
     *  the request could not be stored. */
    CRUX_UPDATE_MANAGEMENT_EVENT_RECOVERY_REQUESTED = 7
} crux_update_management_event_t;

/**
 * Who ran a command: copied from the session when the command starts, so that a session that
 * ends while the command runs still leaves a named record. All zero names nobody.
 */
typedef struct {
    char user[CRUX_ACCESS_NAME_SIZE]; /**< Empty when unknown. */
    uint8_t channel;                  /**< As crux_access_session_origin(); 0 when unknown. */
    uint8_t address_length;           /**< Bytes used in @c address; 0 when unknown. */
    uint8_t address[16];
} crux_update_management_actor_t;

/**
 * Records one event.
 *
 * @param actor Who ran the command. NULL names nobody, as for a caller other than the commands.
 * @param reason The agent's result: CRUX_UPDATE_OK for REQUESTED, CANCELLED, CONFIRMED and
 *        ACKNOWLEDGED, the refusal or failure otherwise. CRUX_UPDATE_ERR_SOURCE also stands for a
 *        file that the File service would not open. For RECOVERY_REQUESTED, which does not call the
 *        agent, CRUX_UPDATE_OK or CRUX_UPDATE_ERR_IO.
 * @param area The image's source, for REQUESTED: for `update apply`, the File service area; NULL
 *        otherwise. Never client text that a rule refused, never a file name.
 */
void crux_update_management_port_event(crux_update_management_event_t event,
                                       const crux_update_management_actor_t *actor,
                                       crux_update_result_t reason, const char *area);

/**
 * Whether a command of a serial session is inside a call of the agent that can take long, so that
 * the console thread is blocked in it. Implemented by the commands and read by the progress port,
 * from any thread. The agent refuses a second call at once, so a progress call that sees true
 * belongs to the serial command, or to an attempt that has just refused one.
 */
bool crux_update_management_on_console(void);

#ifdef __cplusplus
}
#endif

#endif /* CRUX_UPDATE_AGENT_MANAGEMENT_PORT_H */
