/* SPDX-License-Identifier: Apache-2.0 */
/* The report of boot partitions without write protection, as a thin translation onto the public
 * emit. The agent acts for no session, so the record names no user and no channel. The subject
 * keeps a state that was read apart from one that could not be read. */
#include "update_agent_port.h"

#include <crux/security_event.h>

void crux_update_port_boot_protection_missing(bool readable)
{
    crux_security_event_t record = {
        .id = CRUX_SECURITY_EVENT_ID_UPDATE_BOOT_PROTECTION,
        .result = CRUX_SECURITY_EVENT_FAILED,
        .subject = readable ? "off" : "unreadable",
    };
    crux_security_event_emit(&record);
}
