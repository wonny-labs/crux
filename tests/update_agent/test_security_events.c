/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The update agent's security event provider (update_agent_security_events.c) against the recording
 * fake of the security event contract: the corrupt-store report of the counter check becomes one
 * update.counter_corrupt record, FAILED, with the subject "recovered" or "refused". The agent acts
 * for no session, so the record names no user and no channel.
 */
#include "harness.h"
#include "update_agent_port.h"

#include <crux/security_event.h>
#include <security_event_fake.h>

#include <string.h>

static void expect_record(bool recovered, uint32_t value, const char *subject)
{
    security_event_fake_reset();
    security_event_fake_boot();
    crux_update_port_counter_corrupt(recovered, value);
    CHECK_INT(1, security_event_fake_count());
    CHECK_INT(1, security_event_fake_count_of(CRUX_SECURITY_EVENT_ID_UPDATE_COUNTER_CORRUPT));
    const crux_security_event_record_t *record =
        security_event_fake_last(CRUX_SECURITY_EVENT_ID_UPDATE_COUNTER_CORRUPT);
    CHECK(record != NULL);
    if (record != NULL) {
        CHECK_INT(CRUX_SECURITY_EVENT_FAILED, record->result);
        CHECK(strcmp(record->subject, subject) == 0);
        CHECK(record->user[0] == '\0');
        CHECK_INT(0, record->channel);
        CHECK_INT(0, record->source_length);
    }
}

int main(void)
{
    CASE("the identifier has its stable value and name");
    CHECK_INT(0x0A00, CRUX_SECURITY_EVENT_ID_UPDATE_COUNTER_CORRUPT);
    CHECK(strcmp(crux_security_event_name(CRUX_SECURITY_EVENT_ID_UPDATE_COUNTER_CORRUPT),
                 "update.counter_corrupt") == 0);

    CASE("a corrupt store that fell back to the running counter: recovered");
    expect_record(true, 5, "recovered");

    CASE("a corrupt store with no verified running counter: refused");
    expect_record(false, 0, "refused");

    return harness_finish("update_agent_security_events");
}
