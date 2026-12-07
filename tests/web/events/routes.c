/* GET /api/v1/events: pages of the security event ring by cursor, for a session holding
 * events.read, on the real Web core, session module, Access core and security event core. */
#include "events_web.h"

#include <crux/web.h>

#include <stdlib.h>

#define ONE_FAILED_LOGIN(seq)                                                                      \
    "{\"seq\":" #seq ",\"event\":\"access.login_failed\",\"result\":\"denied\","                   \
    "\"uptime_ms\":\"1000\",\"clock\":\"none\",\"channel\":\"web\",\"source\":\"192.0.2.7\"}"

static void emit_failed_logins(unsigned count)
{
    for (unsigned index = 0; index < count; ++index) {
        web_events_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, CRUX_SECURITY_EVENT_DENIED,
                        NULL, NULL);
    }
}

static unsigned count_of(const char *body, const char *needle)
{
    unsigned count = 0;

    for (const char *at = strstr(body, needle); at != NULL; at = strstr(at + 1, needle)) {
        ++count;
    }
    return count;
}

static unsigned long number_after(const char *body, const char *name)
{
    const char *at = strstr(body, name);

    CHECK(at != NULL);
    return at == NULL ? 0ul : strtoul(at + strlen(name), NULL, 10);
}

static void an_empty_ring(void)
{
    const fake_reply_t *reply;

    web_events_setup();
    reply = web_events_get(web_events_jar("admin"), NULL);
    web_events_expect_body(reply, 200, "{\"events\":[],\"next\":0,\"more\":false}");
    web_events_expect_headers(reply);
}

static void one_record(void)
{
    web_events_setup();
    emit_failed_logins(1u);
    web_events_expect_body(web_events_get(web_events_jar("auditor"), NULL), 200,
                           "{\"events\":[" ONE_FAILED_LOGIN(1) "],\"next\":2,\"more\":false}");
}

static void every_field(void)
{
    web_events_setup();
    event_test_wall_set(1793750400, 0, CRUX_REALTIME_SOURCE_RTC, true, false);
    web_events_emit(CRUX_SECURITY_EVENT_ID_ACCESS_PERMISSION_DENIED, CRUX_SECURITY_EVENT_DENIED,
                    "alice", "config.save");
    web_events_expect_body(
        web_events_get(web_events_jar("auditor"), NULL), 200,
        "{\"events\":[{\"seq\":1,\"event\":\"access.permission_denied\",\"result\":\"denied\","
        "\"uptime_ms\":\"1000\",\"clock\":\"rtc\",\"wall_s\":\"1793750400\",\"channel\":\"web\","
        "\"source\":\"192.0.2.7\",\"user\":\"alice\",\"subject\":\"config.save\"}],"
        "\"next\":2,\"more\":false}");
}

static void each_clock_source(void)
{
    static const struct {
        crux_realtime_source_t source;
        const char *text;
    } sources[] = {{CRUX_REALTIME_SOURCE_UNKNOWN, "\"clock\":\"unknown\""},
                   {CRUX_REALTIME_SOURCE_MANUAL, "\"clock\":\"manual\""},
                   {CRUX_REALTIME_SOURCE_EXTERNAL, "\"clock\":\"external\""}};

    web_events_setup();
    emit_failed_logins(1u);
    for (size_t index = 0; index < sizeof(sources) / sizeof(sources[0]); ++index) {
        const fake_reply_t *reply;

        event_test_wall_set(1793750400, 0, sources[index].source, true, false);
        reply = web_events_get(web_events_jar("auditor"), NULL);
        CHECK(reply->status == 200);
        CHECK(strstr(reply->body, sources[index].text) != NULL);
        CHECK(strstr(reply->body, "\"wall_s\":\"1793750400\"") != NULL);
    }
}

static void other_origins_and_results(void)
{
    const crux_security_event_t ssh = {.id = CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_OK,
                                       .result = CRUX_SECURITY_EVENT_OK,
                                       .channel = 3,
                                       .source_length = 8,
                                       .source = {0x20, 0x01, 0x0d, 0xb8, 0x00, 0x00, 0xab, 0x01},
                                       .user = "bob"};
    const crux_security_event_t serial = {.id = CRUX_SECURITY_EVENT_ID_CONFIG_SAVE_FAILED,
                                          .result = CRUX_SECURITY_EVENT_FAILED,
                                          .channel = 1};
    const crux_security_event_t none = {.id = CRUX_SECURITY_EVENT_ID_ACCESS_DELAYED,
                                        .result = CRUX_SECURITY_EVENT_DELAYED};

    web_events_setup();
    web_events_emit_event(&ssh);
    web_events_emit_event(&serial);
    web_events_emit_event(&none);
    web_events_expect_body(
        web_events_get(web_events_jar("auditor"), NULL), 200,
        "{\"events\":["
        "{\"seq\":1,\"event\":\"access.login_ok\",\"result\":\"ok\",\"uptime_ms\":\"1000\","
        "\"clock\":\"none\",\"channel\":\"ssh\",\"source\":\"2001:db8:0:ab01::/"
        "64\",\"user\":\"bob\"},"
        "{\"seq\":2,\"event\":\"config.save_failed\",\"result\":\"failed\",\"uptime_ms\":\"1000\","
        "\"clock\":\"none\",\"channel\":\"serial\"},"
        "{\"seq\":3,\"event\":\"access.delayed\",\"result\":\"delayed\",\"uptime_ms\":\"1000\","
        "\"clock\":\"none\"}],\"next\":4,\"more\":false}");
}

static void a_truncated_subject_and_no_uptime(void)
{
    char subject[61];
    char expected[160];
    const fake_reply_t *reply;

    memset(subject, 'a', sizeof(subject) - 1u);
    subject[sizeof(subject) - 1u] = '\0';
    web_events_setup();
    event_test_clock_fail(CRUX_ERR_IO);
    web_events_emit(CRUX_SECURITY_EVENT_ID_CONFIG_REJECTED, CRUX_SECURITY_EVENT_INVALID, NULL,
                    subject);
    event_test_clock_fail(CRUX_OK);
    reply = web_events_get(web_events_jar("auditor"), NULL);
    snprintf(expected, sizeof(expected),
             "{\"seq\":1,\"event\":\"config.rejected\",\"result\":\"invalid\",\"clock\":\"none\","
             "\"channel\":\"web\",\"source\":\"192.0.2.7\",\"subject\":\"%.47s~\","
             "\"subject_truncated\":true}",
             subject);
    CHECK(reply->status == 200);
    CHECK(strstr(reply->body, expected) != NULL);
    CHECK(strstr(reply->body, "uptime_ms") == NULL);
}

static void a_cursor_reads_from_that_record(void)
{
    const session_jar_t *jar;

    web_events_setup();
    emit_failed_logins(3u);
    jar = web_events_jar("auditor");
    web_events_expect_body(
        web_events_get(jar, "cursor=2"), 200,
        "{\"events\":[" ONE_FAILED_LOGIN(2) "," ONE_FAILED_LOGIN(3) "],\"next\":4,\"more\":false}");
    web_events_expect_body(web_events_get(jar, "cursor=4"), 200,
                           "{\"events\":[],\"next\":4,\"more\":false}");
    web_events_expect_body(web_events_get(jar, "cursor=0"), 200,
                           "{\"events\":[" ONE_FAILED_LOGIN(1) "," ONE_FAILED_LOGIN(
                               2) "," ONE_FAILED_LOGIN(3) "],\"next\":4,\"more\":false}");
    /* A cursor with leading zeros is the same number. */
    web_events_expect_body(web_events_get(jar, "cursor=0000000003"), 200,
                           "{\"events\":[" ONE_FAILED_LOGIN(3) "],\"next\":4,\"more\":false}");
}

static void a_cursor_ahead_restarts_at_the_oldest(void)
{
    web_events_setup();
    emit_failed_logins(2u);
    /* As a cursor kept across a reset can be: the client sees the sequence fall. */
    web_events_expect_body(
        web_events_get(web_events_jar("auditor"), "cursor=4294967295"), 200,
        "{\"events\":[" ONE_FAILED_LOGIN(1) "," ONE_FAILED_LOGIN(2) "],\"next\":3,\"more\":false}");
}

/* 32 of these records take about 4.2 KB, more than one response, so the read follows `next`. */
static void an_overwritten_record_shows_as_a_gap(void)
{
    const session_jar_t *jar;
    unsigned long cursor = 1ul, expected_seq = 3ul;
    unsigned pages = 0;
    bool more = true;

    web_events_setup();
    /* The ring holds 32 records, so the first two are gone. */
    emit_failed_logins(34u);
    jar = web_events_jar("auditor");
    while (more && pages < 4u) {
        char query[32];
        const fake_reply_t *reply;
        unsigned records;

        snprintf(query, sizeof(query), "cursor=%lu", cursor);
        reply = web_events_get(jar, query);
        CHECK(reply->status == 200);
        records = count_of(reply->body, "\"seq\":");
        CHECK(records > 0u);
        CHECK(number_after(reply->body, "{\"events\":[{\"seq\":") == expected_seq);
        expected_seq += records;
        cursor = number_after(reply->body, "\"next\":");
        CHECK(cursor == expected_seq);
        more = strstr(reply->body, "\"more\":true}") != NULL;
        CHECK(more || strstr(reply->body, "\"more\":false}") != NULL);
        ++pages;
    }
    CHECK(!more);
    CHECK(expected_seq == 35ul);
}

static void the_sequence_wraps_past_zero(void)
{
    web_events_setup();
    crux_security_event_test_set_next_sequence(UINT32_MAX);
    emit_failed_logins(2u);
    web_events_expect_body(web_events_get(web_events_jar("auditor"), NULL), 200,
                           "{\"events\":[" ONE_FAILED_LOGIN(4294967295) "," ONE_FAILED_LOGIN(
                               1) "],\"next\":2,\"more\":false}");
}

/* Records with the longest fields do not all fit one response. Each page stops before the record
 * that does not fit, and the next page starts with it, so nothing is lost or repeated. */
static void a_full_ring_takes_more_than_one_page(void)
{
    const char *user = "a.user-name_of_31_characters_xx";
    const char *subject = "a.subject/of:48-characters_xxxxxxxxxxxxxxxxxxxxx";
    const session_jar_t *jar;
    unsigned long cursor = 0ul, expected_seq = 1ul;
    unsigned pages = 0;
    bool more = true;

    CHECK(strlen(user) == 31u && strlen(subject) == 48u);
    web_events_setup();
    event_test_wall_set(1793750400, 0, CRUX_REALTIME_SOURCE_EXTERNAL, true, false);
    for (unsigned index = 0; index < 32u; ++index) {
        web_events_emit(CRUX_SECURITY_EVENT_ID_ACCESS_PERMISSION_DENIED, CRUX_SECURITY_EVENT_DENIED,
                        user, subject);
    }
    jar = web_events_jar("auditor");
    while (more && pages < 8u) {
        char query[32];
        const fake_reply_t *reply;
        unsigned records;

        snprintf(query, sizeof(query), "cursor=%lu", cursor);
        reply = web_events_get(jar, query);
        CHECK(reply->status == 200);
        CHECK(strlen(reply->body) <= 4096u);
        records = count_of(reply->body, "\"seq\":");
        CHECK(records > 0u);
        CHECK(number_after(reply->body, "{\"events\":[{\"seq\":") == expected_seq);
        expected_seq += records;
        cursor = number_after(reply->body, "\"next\":");
        CHECK(cursor == expected_seq);
        more = strstr(reply->body, "\"more\":true}") != NULL;
        CHECK(more || strstr(reply->body, "\"more\":false}") != NULL);
        ++pages;
    }
    CHECK(pages >= 2u);
    CHECK(expected_seq == 33ul);
}

static void a_malformed_query_is_refused(void)
{
    static const char *const queries[] = {
        "cursor=",
        "cursor=-1",
        "cursor=+1",
        "cursor=4294967296",
        "cursor=99999999999",
        "cursor=12345678901",
        "cursor=1&cursor=2",
        "cursor=1&x=2",
        "x=1",
        "cursor",
        "Cursor=1",
        "cursor=0x10",
        "cursor=%31",
        "cursor=1;",
        "&cursor=1",
        "cursor=1&",
    };
    const session_jar_t *jar;

    web_events_setup();
    emit_failed_logins(1u);
    jar = web_events_jar("auditor");
    for (size_t index = 0; index < sizeof(queries) / sizeof(queries[0]); ++index) {
        const fake_reply_t *reply = web_events_get(jar, queries[index]);

        if (reply->status != 400) {
            printf("  query %s answered %d\n", queries[index], reply->status);
        }
        web_events_expect_error(reply, 400, "bad_request");
    }
    /* The largest cursor is a cursor. */
    CHECK(web_events_get(jar, "cursor=4294967295")->status == 200);
}

static void no_session_is_unauthorized(void)
{
    web_events_setup();
    emit_failed_logins(1u);
    web_events_expect_error(web_events_anonymous(), 401, "unauthorized");
}

static void a_logged_out_cookie_is_unauthorized(void)
{
    const session_jar_t *jar;

    web_events_setup();
    emit_failed_logins(1u);
    jar = web_events_jar("auditor");
    CHECK(session_with(jar, CRUX_WEB_DELETE, "/api/v1/session", NULL)->status == 200);
    web_events_expect_error(web_events_get(jar, NULL), 401, "unauthorized");
}

static void a_session_without_the_permission_is_refused(void)
{
    const session_jar_t *jar;

    web_events_setup();
    emit_failed_logins(1u);
    jar = web_events_jar("viewer");
    web_events_expect_error(web_events_get(jar, NULL), 403, "permission_denied");
    /* Access records the denial, before any read. */
    CHECK(web_events_denials() == 1u);
}

static void a_forced_password_change_is_refused(void)
{
    web_events_setup();
    emit_failed_logins(1u);
    web_events_expect_error(web_events_get(web_events_jar("forced"), NULL), 403,
                            "permission_denied");
}

static void a_body_is_refused(void)
{
    web_events_setup();
    emit_failed_logins(1u);
    web_events_expect_error(web_events_with_body(web_events_jar("auditor")), 400, "bad_request");
}

static void a_ring_never_initialised_is_not_ready(void)
{
    const fake_reply_t *reply;

    web_events_setup_no_ring();
    reply = web_events_get(web_events_jar("admin"), NULL);
    web_events_expect_error(reply, 503, "not_ready");
    CHECK(fake_reply_header(reply, "Retry-After") != NULL);
}

static void a_held_ring_lock_is_not_ready(void)
{
    const fake_reply_t *reply;
    const session_jar_t *jar;

    web_events_setup();
    emit_failed_logins(1u);
    jar = web_events_jar("auditor");
    event_test_hold_ring_lock();
    reply = web_events_get(jar, NULL);
    event_test_release_ring_lock();
    web_events_expect_error(reply, 503, "not_ready");
    /* And the page is whole again once the lock is free. */
    web_events_expect_body(web_events_get(jar, NULL), 200,
                           "{\"events\":[" ONE_FAILED_LOGIN(1) "],\"next\":2,\"more\":false}");
}

int main(void)
{
    web_events_run_case("an empty ring", an_empty_ring);
    web_events_run_case("one record", one_record);
    web_events_run_case("every field", every_field);
    web_events_run_case("each clock source", each_clock_source);
    web_events_run_case("other origins and results", other_origins_and_results);
    web_events_run_case("a truncated subject and no uptime", a_truncated_subject_and_no_uptime);
    web_events_run_case("a cursor reads from that record", a_cursor_reads_from_that_record);
    web_events_run_case("a cursor ahead restarts at the oldest",
                        a_cursor_ahead_restarts_at_the_oldest);
    web_events_run_case("an overwritten record shows as a gap",
                        an_overwritten_record_shows_as_a_gap);
    web_events_run_case("the sequence wraps past zero", the_sequence_wraps_past_zero);
    web_events_run_case("a full ring takes more than one page",
                        a_full_ring_takes_more_than_one_page);
    web_events_run_case("a malformed query is refused", a_malformed_query_is_refused);
    web_events_run_case("no session is unauthorized", no_session_is_unauthorized);
    web_events_run_case("a logged-out cookie is unauthorized", a_logged_out_cookie_is_unauthorized);
    web_events_run_case("a session without the permission is refused",
                        a_session_without_the_permission_is_refused);
    web_events_run_case("a forced password change is refused", a_forced_password_change_is_refused);
    web_events_run_case("a body is refused", a_body_is_refused);
    web_events_run_case("a ring never initialised is not ready",
                        a_ring_never_initialised_is_not_ready);
    web_events_run_case("a held ring lock is not ready", a_held_ring_lock_is_not_ready);
    return web_events_finish("web_events_routes");
}
