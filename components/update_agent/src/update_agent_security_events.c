/* SPDX-License-Identifier: Apache-2.0 */
/* The store reports of the security counter check, as a thin translation onto the public emit. It
 * holds no state and takes no lock of its own. The agent acts for no session, so the record names
 * no user and no channel, and the counter value stays out of it: a subject is a word of the
 * contract's character set, and the value adds nothing an operator can act on. */
#include "update_agent_port.h"

#include <crux/security_event.h>

void crux_update_port_counter_corrupt(bool recovered, uint32_t value)
{
    (void)value;
    crux_security_event_t record = {
        .id = CRUX_SECURITY_EVENT_ID_UPDATE_COUNTER_CORRUPT,
        .result = CRUX_SECURITY_EVENT_FAILED,
        .subject = recovered ? "recovered" : "refused",
    };
    crux_security_event_emit(&record);
}

void crux_update_port_counter_unreadable(void)
{
    crux_security_event_t record = {
        .id = CRUX_SECURITY_EVENT_ID_UPDATE_COUNTER_IO_ERROR,
        .result = CRUX_SECURITY_EVENT_FAILED,
    };
    crux_security_event_emit(&record);
}
