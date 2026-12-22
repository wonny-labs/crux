/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The private event port of the update commands. A composition links one provider:
 * update_agent_management_events.c over the security events, or a test's recording fake.
 *
 * The port is called on the command's session thread, after the agent's call has returned, and
 * never with the agent's lock held. It must not call the agent or the File service.
 */
#ifndef CRUX_UPDATE_AGENT_MANAGEMENT_PORT_H
#define CRUX_UPDATE_AGENT_MANAGEMENT_PORT_H

#include <crux/access.h>
#include <crux/update_agent.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    /** Every check passed, the image is staged and the test boot is requested. */
    CRUX_UPDATE_MANAGEMENT_EVENT_REQUESTED = 1,
    /** Refused before any write: the slot and the attempt record are unchanged. */
    CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED = 2,
    /** An attempt failed after its checks, or a confirm could not be written (reason IO). */
    CRUX_UPDATE_MANAGEMENT_EVENT_FAILED = 3,
    /** The agent accepted a cancel of the running attempt. */
    CRUX_UPDATE_MANAGEMENT_EVENT_CANCELLED = 4,
    /** The running image was confirmed. */
    CRUX_UPDATE_MANAGEMENT_EVENT_CONFIRMED = 5
} crux_update_management_event_t;

/**
 * Records one event.
 *
 * @param session The session of the command. Zero for a caller with none.
 * @param reason The agent's result: CRUX_UPDATE_OK for REQUESTED, CANCELLED and CONFIRMED, the
 *        refusal or failure otherwise. CRUX_UPDATE_ERR_SOURCE also stands for a file that the File
 *        service could not open for a reason other than access.
 * @param source Where the image came from (the File service area), for REQUESTED; NULL otherwise.
 *        Never client text that a rule refused, never a file name.
 */
void crux_update_management_port_event(crux_update_management_event_t event,
                                       crux_access_session_t session, crux_update_result_t reason,
                                       const char *source);

#ifdef __cplusplus
}
#endif

#endif /* CRUX_UPDATE_AGENT_MANAGEMENT_PORT_H */
