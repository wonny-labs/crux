/* What the security event route suites share: the real Web core, session module and Access core,
 * and the instrumented security event core of tests/security_event with its controlled clocks, on
 * the fake transport of tests/web. Access reports its own events to its fake port, so the ring
 * holds only what a case emits. Each case runs in a forked child (web_events_run_case). */
#ifndef CRUX_WEB_EVENTS_TEST_H
#define CRUX_WEB_EVENTS_TEST_H

/* First, so that CHECK counts in the Access helpers' totals. */
#include "session_test.h"

#include "event_test.h"

#define EVENTS_URL "/api/v1/events"

/* Access with the accounts admin (access.manage and events.read), auditor (events.read), viewer
 * (status.read) and forced (events.read, forced password change), the web half, and the event core
 * initialised with the monotonic clock at 1000 ms and the wall clock unset. */
void web_events_setup(void);
/* The same, with the event core never initialised. */
void web_events_setup_no_ring(void);

/* A web login of the account, made once for the case. */
const session_jar_t *web_events_jar(const char *user);

/* GET with the jar's cookie. A NULL query sends no '?'; an empty one sends a bare '?'. */
const fake_reply_t *web_events_get(const session_jar_t *jar, const char *query);
/* A GET with no session, as a script would send it. */
const fake_reply_t *web_events_anonymous(void);
/* A GET with the jar's cookie and a body, which the core refuses. */
const fake_reply_t *web_events_with_body(const session_jar_t *jar);

/* Emits a record as event_test_emit does, then drains it: a read sees drained records only. */
void web_events_emit(crux_security_event_id_t id, crux_security_event_result_t result,
                     const char *user, const char *subject);
/* Emits an event of the caller's own, then drains it. */
void web_events_emit_event(const crux_security_event_t *event);

/* The number of denials that Access reported to its fake port since the setup. */
size_t web_events_denials(void);

void web_events_expect_body(const fake_reply_t *reply, int status, const char *body);
void web_events_expect_error(const fake_reply_t *reply, int status, const char *code);
void web_events_expect_headers(const fake_reply_t *reply);

void web_events_run_case(const char *name, void (*body)(void));
int web_events_finish(const char *suite);

#endif
