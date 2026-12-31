/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The update agent's security event provider (update_agent_security_events.c) against the recording
 * fake of the security event contract: the corrupt-store report of the counter check becomes one
 * update.counter_corrupt record, FAILED, with the subject "recovered" or "refused". The agent acts
 * for no session, so the record names no user and no channel. The report of a store that cannot be
 * read becomes one update.counter_io_error record, FAILED, without a subject. The boot protection
 * report (update_agent_boot_protection_event.c) becomes one update.boot_protection record, FAILED,
 * with the subject "off" or "unreadable".
 */
#include "harness.h"
#include "update_agent_port.h"

#include <crux/security_event.h>
#include <security_event_fake.h>

#include <string.h>

static void fresh_log(void)
{
    security_event_fake_reset();
    security_event_fake_boot();
}

/* One record in the log: this event, FAILED, with this subject and nobody named. */
static void expect_one(crux_security_event_id_t id, const char *subject)
{
    CHECK_INT(1, security_event_fake_count());
    CHECK_INT(1, security_event_fake_count_of(id));
    const crux_security_event_record_t *record = security_event_fake_last(id);
    CHECK(record != NULL);
    if (record != NULL) {
        CHECK_INT(CRUX_SECURITY_EVENT_FAILED, record->result);
        CHECK(strcmp(record->subject, subject) == 0);
        CHECK(record->user[0] == '\0');
        CHECK_INT(0, record->channel);
        CHECK_INT(0, record->source_length);
    }
}

static void expect_record(bool recovered, uint32_t value, const char *subject)
{
    fresh_log();
    crux_update_port_counter_corrupt(recovered, value);
    expect_one(CRUX_SECURITY_EVENT_ID_UPDATE_COUNTER_CORRUPT, subject);
}

int main(void)
{
    CASE("the identifier has its stable value and name");
    CHECK_INT(0x0A00, CRUX_SECURITY_EVENT_ID_UPDATE_COUNTER_CORRUPT);
    CHECK(strcmp(crux_security_event_name(CRUX_SECURITY_EVENT_ID_UPDATE_COUNTER_CORRUPT),
                 "update.counter_corrupt") == 0);
    CHECK_INT(0x0A0A, CRUX_SECURITY_EVENT_ID_UPDATE_COUNTER_IO_ERROR);
    CHECK(strcmp(crux_security_event_name(CRUX_SECURITY_EVENT_ID_UPDATE_COUNTER_IO_ERROR),
                 "update.counter_io_error") == 0);
    CHECK_INT(0x0A0B, CRUX_SECURITY_EVENT_ID_UPDATE_BOOT_PROTECTION);
    CHECK(strcmp(crux_security_event_name(CRUX_SECURITY_EVENT_ID_UPDATE_BOOT_PROTECTION),
                 "update.boot_protection") == 0);

    CASE("a corrupt store that fell back to the running counter: recovered");
    expect_record(true, 5, "recovered");

    CASE("a corrupt store with no verified running counter: refused");
    expect_record(false, 0, "refused");

    CASE("a store that cannot be read");
    fresh_log();
    crux_update_port_counter_unreadable();
    expect_one(CRUX_SECURITY_EVENT_ID_UPDATE_COUNTER_IO_ERROR, "");

    CASE("boot partitions without write protection: off");
    fresh_log();
    crux_update_port_boot_protection_missing(true);
    expect_one(CRUX_SECURITY_EVENT_ID_UPDATE_BOOT_PROTECTION, "off");

    CASE("a protection state that cannot be read: unreadable");
    fresh_log();
    crux_update_port_boot_protection_missing(false);
    expect_one(CRUX_SECURITY_EVENT_ID_UPDATE_BOOT_PROTECTION, "unreadable");

    return harness_finish("update_agent_security_events");
}
