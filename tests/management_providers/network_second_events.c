/* SPDX-License-Identifier: Apache-2.0 */
/* The network events of an image with a second interface: the same identifiers and results for
 * both, and the subject `port2` for the second. events.c holds what both images share. */
#include "access_test.h"
#include "network_settings_port.h"

#include <crux/security_event.h>
#include <security_event_fake.h>

#include <stdio.h>
#include <string.h>

int main(void)
{
    static const struct {
        crux_network_settings_event_t event;
        crux_security_event_id_t id;
        crux_security_event_result_t result;
        const char *subject;
    } rows[] = {
        {CRUX_NETWORK_SETTINGS_EVENT_CHANGED, CRUX_SECURITY_EVENT_ID_NETWORK_CHANGED,
         CRUX_SECURITY_EVENT_OK, ""},
        {CRUX_NETWORK_SETTINGS_EVENT_SAVE_FAILED, CRUX_SECURITY_EVENT_ID_NETWORK_SAVE_FAILED,
         CRUX_SECURITY_EVENT_FAILED, ""},
        {CRUX_NETWORK_SETTINGS_EVENT_SAVED_IGNORED, CRUX_SECURITY_EVENT_ID_NETWORK_SAVED_IGNORED,
         CRUX_SECURITY_EVENT_OK, ""},
        {CRUX_NETWORK_SETTINGS_EVENT_SECOND_CHANGED, CRUX_SECURITY_EVENT_ID_NETWORK_CHANGED,
         CRUX_SECURITY_EVENT_OK, "port2"},
        {CRUX_NETWORK_SETTINGS_EVENT_SECOND_SAVE_FAILED,
         CRUX_SECURITY_EVENT_ID_NETWORK_SAVE_FAILED, CRUX_SECURITY_EVENT_FAILED, "port2"},
        {CRUX_NETWORK_SETTINGS_EVENT_SECOND_SAVED_IGNORED,
         CRUX_SECURITY_EVENT_ID_NETWORK_SAVED_IGNORED, CRUX_SECURITY_EVENT_OK, "port2"},
    };
    const crux_access_session_t ended = {0};

    for (size_t index = 0; index < sizeof(rows) / sizeof(rows[0]); ++index) {
        const crux_security_event_record_t *record;

        security_event_fake_reset();
        security_event_fake_boot();
        crux_network_settings_port_event(rows[index].event, ended);
        CHECK(security_event_fake_count() == 1u);
        record = security_event_fake_last(rows[index].id);
        CHECK(record != NULL);
        if (record != NULL) {
            CHECK(record->result == rows[index].result);
            CHECK(strcmp(record->subject, rows[index].subject) == 0);
        }
    }
    return access_test_finish("network events of two interfaces");
}
