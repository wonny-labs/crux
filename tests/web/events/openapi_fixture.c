/* Prints what GET /api/v1/events answers, one record on each line, for check_openapi_events.py to
 * hold to the management API specification. The route is the real one, on the real event core, and
 * a record is a real answer. The 409 is the server's own and no route produces it.
 *
 * A record is: METHOD TEMPLATE STATUS RETRY-AFTER SECURITY-HEADERS CONTENT-TYPE BODY, with a dash
 * for a header that is absent, and 1 for SECURITY-HEADERS when all four of them are present. */
#include "events_web.h"

static const fake_reply_t *show(const fake_reply_t *reply)
{
    const char *retry = fake_reply_header(reply, "Retry-After");
    const char *type = fake_reply_header(reply, "Content-Type");
    bool security = fake_reply_header(reply, "Content-Security-Policy") != NULL &&
                    fake_reply_header(reply, "X-Content-Type-Options") != NULL &&
                    fake_reply_header(reply, "Referrer-Policy") != NULL &&
                    fake_reply_header(reply, "Cache-Control") != NULL;

    printf("RECORD GET %s %d %s %d %s %s\n", EVENTS_URL, reply->status, retry != NULL ? retry : "-",
           security ? 1 : 0, type != NULL ? type : "-", reply->body);
    return reply;
}

static void pages(void)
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
    const session_jar_t *jar;
    char subject[61];

    memset(subject, 'a', sizeof(subject) - 1u);
    subject[sizeof(subject) - 1u] = '\0';
    web_events_setup();
    jar = web_events_jar("auditor");
    (void)show(web_events_get(jar, NULL));
    web_events_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, CRUX_SECURITY_EVENT_DENIED, NULL,
                    NULL);
    web_events_emit_event(&ssh);
    web_events_emit_event(&serial);
    event_test_clock_fail(CRUX_ERR_IO);
    web_events_emit(CRUX_SECURITY_EVENT_ID_CONFIG_REJECTED, CRUX_SECURITY_EVENT_INVALID, NULL,
                    subject);
    event_test_clock_fail(CRUX_OK);
    (void)show(web_events_get(jar, NULL));
    event_test_wall_set(1793750400, 0, CRUX_REALTIME_SOURCE_RTC, true, false);
    (void)show(web_events_get(jar, "cursor=2"));
    for (unsigned index = 0; index < 32u; ++index) {
        web_events_emit(CRUX_SECURITY_EVENT_ID_ACCESS_PERMISSION_DENIED, CRUX_SECURITY_EVENT_DENIED,
                        "a.user-name_of_31_characters_xx",
                        "a.subject/of:48-characters_xxxxxxxxxxxxxxxxxxxxx");
    }
    (void)show(web_events_get(jar, "cursor=4294967295"));
}

static void refusals(void)
{
    web_events_setup();
    (void)show(web_events_anonymous());
    (void)show(web_events_get(web_events_jar("viewer"), NULL));
    (void)show(web_events_get(web_events_jar("forced"), NULL));
    (void)show(web_events_get(web_events_jar("auditor"), "cursor=-1"));
    (void)show(web_events_with_body(web_events_jar("auditor")));
}

static void not_ready(void)
{
    web_events_setup_no_ring();
    (void)show(web_events_get(web_events_jar("admin"), NULL));
}

int main(void)
{
    web_events_run_case("pages", pages);
    web_events_run_case("refusals", refusals);
    web_events_run_case("not ready", not_ready);
    return web_events_finish("web_events_openapi_fixture");
}
