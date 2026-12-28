/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The event provider of the update commands (update_agent_management_events.c) against the
 * recording fake of the security event contract and a real Access session: each port event becomes
 * one update.* record with its result and subject, naming the user and origin that the commands
 * copied from the session. A record without that copy names nobody, so a caller other than the
 * commands can use the same identifiers.
 */
#include "update_agent_management_port.h"

#include "access_test.h"

#include <crux/security_event.h>
#include <crux_access_adapter.h>
#include <security_event_fake.h>

#include <string.h>

static crux_access_session_t ssh_session(void)
{
    crux_access_session_t session = {0};
    uint32_t retry_after_ms = 0;
    access_fake_reset();
    crux_access_test_reset();
    CHECK(crux_access_init(&access_test_profile_reference.policy) == CRUX_ACCESS_OK);
    CHECK(crux_access_provision_first_account(ACCESS_TEST_ADMIN, ACCESS_TEST_PASSWORD,
                                              strlen(ACCESS_TEST_PASSWORD),
                                              access_test_profile_reference.administrator_role,
                                              &access_test_serial) == CRUX_ACCESS_OK);
    CHECK(crux_access_login_password(ACCESS_TEST_ADMIN, ACCESS_TEST_PASSWORD,
                                     strlen(ACCESS_TEST_PASSWORD), &access_test_ssh, &session,
                                     &retry_after_ms) == CRUX_ACCESS_OK);
    return session;
}

typedef struct {
    crux_update_management_event_t event;
    crux_update_result_t reason;
    const char *source;
    crux_security_event_id_t id;
    crux_security_event_result_t result;
    const char *subject; /* "" for none. */
} row_t;

static const row_t rows[] = {
    {CRUX_UPDATE_MANAGEMENT_EVENT_REQUESTED, CRUX_UPDATE_OK, "images",
     CRUX_SECURITY_EVENT_ID_UPDATE_REQUESTED, CRUX_SECURITY_EVENT_OK, "images"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_FORMAT, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_INVALID, "format"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_LOAD_ADDRESS, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_INVALID, "load_address"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_LENGTH, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_INVALID, "length"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_TOO_LARGE, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_INVALID, "too_large"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_NOT_NEWER, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_INVALID, "not_newer"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_HASH, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_INVALID, "hash"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_SIGNATURE, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_INVALID, "signature"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_COUNTER, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_INVALID, "counter"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_COUNTER_IO, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_FAILED, "counter_io"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, CRUX_UPDATE_ERR_COUNTER_IO, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "counter_io"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_SOURCE, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_FAILED, "source"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_NOT_READY, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_FAILED, "not_ready"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_BUSY, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_BUSY, "busy"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_NOT_CONFIRMED, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_BUSY, "not_confirmed"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_STATE, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, CRUX_SECURITY_EVENT_BUSY, "state"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, CRUX_UPDATE_ERR_RECORD, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "record"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, CRUX_UPDATE_ERR_ERASE, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "erase"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, CRUX_UPDATE_ERR_WRITE, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "write"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, CRUX_UPDATE_ERR_VERIFY, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "verify"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, CRUX_UPDATE_ERR_REQUEST, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "request"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, CRUX_UPDATE_ERR_CANCELLED, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "cancelled"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, CRUX_UPDATE_ERR_SOURCE, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "source"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, CRUX_UPDATE_ERR_IO, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, CRUX_SECURITY_EVENT_FAILED, "confirm"},
    {CRUX_UPDATE_MANAGEMENT_EVENT_CANCELLED, CRUX_UPDATE_OK, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_CANCELLED, CRUX_SECURITY_EVENT_OK, ""},
    {CRUX_UPDATE_MANAGEMENT_EVENT_CONFIRMED, CRUX_UPDATE_OK, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_CONFIRMED, CRUX_SECURITY_EVENT_OK, ""},
    {CRUX_UPDATE_MANAGEMENT_EVENT_ACKNOWLEDGED, CRUX_UPDATE_OK, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_ACKNOWLEDGED, CRUX_SECURITY_EVENT_OK, ""},
    {CRUX_UPDATE_MANAGEMENT_EVENT_RECOVERY_REQUESTED, CRUX_UPDATE_OK, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_RECOVERY_REQUEST, CRUX_SECURITY_EVENT_OK, ""},
    {CRUX_UPDATE_MANAGEMENT_EVENT_RECOVERY_REQUESTED, CRUX_UPDATE_ERR_IO, NULL,
     CRUX_SECURITY_EVENT_ID_UPDATE_RECOVERY_REQUEST, CRUX_SECURITY_EVENT_FAILED, ""},
};

/* The actor as the commands copy it from a session at their start. */
static crux_update_management_actor_t actor_of(crux_access_session_t session)
{
    crux_update_management_actor_t actor;
    memset(&actor, 0, sizeof(actor));
    CHECK(crux_access_session_origin(session, &actor.channel, actor.address,
                                     &actor.address_length) == CRUX_ACCESS_OK);
    CHECK(crux_access_session_user(session, actor.user, sizeof(actor.user)) == CRUX_ACCESS_OK);
    return actor;
}

static const crux_security_event_record_t *emit_one(const row_t *row,
                                                    const crux_update_management_actor_t *actor)
{
    security_event_fake_reset();
    security_event_fake_boot();
    crux_update_management_port_event(row->event, actor, row->reason, row->source);
    CHECK(security_event_fake_count() == 1u);
    CHECK(security_event_fake_count_of(row->id) == 1u);
    const crux_security_event_record_t *record = security_event_fake_last(row->id);
    CHECK(record != NULL);
    if (record != NULL) {
        CHECK(record->result == row->result);
        CHECK(strcmp(record->subject, row->subject) == 0);
    }
    return record;
}

static void expect_named(const crux_security_event_record_t *record)
{
    if (record != NULL) {
        CHECK(strcmp(record->user, ACCESS_TEST_ADMIN) == 0);
        CHECK(record->channel == access_test_ssh.channel);
        CHECK(record->source_length == access_test_ssh.source_length);
        CHECK(memcmp(record->source, access_test_ssh.source, access_test_ssh.source_length) == 0);
    }
}

static void each_event_names_the_actor(void)
{
    crux_update_management_actor_t actor = actor_of(ssh_session());
    for (size_t index = 0; index < sizeof(rows) / sizeof(rows[0]); ++index) {
        expect_named(emit_one(&rows[index], &actor));
    }
}

/* The record comes from the copy, so a session that ended after the copy still names its user. */
static void an_ended_session_still_names_its_actor(void)
{
    crux_access_session_t session = ssh_session();
    crux_update_management_actor_t actor = actor_of(session);
    crux_access_logout(&session);
    for (size_t index = 0; index < sizeof(rows) / sizeof(rows[0]); ++index) {
        expect_named(emit_one(&rows[index], &actor));
    }
}

/* With no actor, as for a product's own confirm after its self-test, the record names nobody. */
static void an_event_without_an_actor_names_nobody(void)
{
    (void)ssh_session();
    for (size_t index = 0; index < sizeof(rows) / sizeof(rows[0]); ++index) {
        const crux_security_event_record_t *record = emit_one(&rows[index], NULL);
        if (record != NULL) {
            CHECK(record->user[0] == '\0');
            CHECK(record->channel == 0u);
            CHECK(record->source_length == 0u);
        }
    }
}

static void the_identifiers_have_their_values_and_names(void)
{
    static const struct {
        crux_security_event_id_t id;
        unsigned value;
        const char *name;
    } ids[] = {
        {CRUX_SECURITY_EVENT_ID_UPDATE_REQUESTED, 0x0A01u, "update.requested"},
        {CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED, 0x0A02u, "update.refused"},
        {CRUX_SECURITY_EVENT_ID_UPDATE_FAILED, 0x0A03u, "update.failed"},
        {CRUX_SECURITY_EVENT_ID_UPDATE_CANCELLED, 0x0A04u, "update.cancelled"},
        {CRUX_SECURITY_EVENT_ID_UPDATE_CONFIRMED, 0x0A05u, "update.confirmed"},
        {CRUX_SECURITY_EVENT_ID_UPDATE_OUTCOME, 0x0A07u, "update.outcome"},
        {CRUX_SECURITY_EVENT_ID_UPDATE_ACKNOWLEDGED, 0x0A08u, "update.acknowledged"},
        {CRUX_SECURITY_EVENT_ID_UPDATE_RECOVERY_REQUEST, 0x0A09u, "update.recovery_request"},
    };
    for (size_t index = 0; index < sizeof(ids) / sizeof(ids[0]); ++index) {
        CHECK(ids[index].id == ids[index].value);
        CHECK(strcmp(crux_security_event_name(ids[index].id), ids[index].name) == 0);
    }
}

int main(void)
{
    the_identifiers_have_their_values_and_names();
    each_event_names_the_actor();
    an_ended_session_still_names_its_actor();
    an_event_without_an_actor_names_nobody();
    return access_test_finish("update management event provider");
}
