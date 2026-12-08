/* See events_web.h. */
#include "events_web.h"
#include "../../support/child_exit/child_exit.h"
#include "fake_ports.h"

#include <crux/web.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static const char *const admin_permissions[] = {CRUX_ACCESS_PERMISSION_MANAGE,
                                                CRUX_SECURITY_EVENT_PERMISSION_READ};
static const char *const auditor_permissions[] = {CRUX_SECURITY_EVENT_PERMISSION_READ};
static const char *const viewer_permissions[] = {"status.read"};
static const crux_access_role_t roles[] = {
    {"administrator", admin_permissions, 2},
    {"auditor", auditor_permissions, 1},
    {"viewer", viewer_permissions, 1},
};
static const crux_access_policy_t policy = {roles, 3, 15u * 60u, 8u * 3600u, NULL};

static session_jar_t jars[4];
static char jar_names[4][16];
static size_t jar_count;
static unsigned cases_run, cases_failed;

static void create(crux_access_session_t admin, const char *user, const char *role)
{
    CHECK(crux_access_account_create(admin, user, role, ACCESS_TEST_PASSWORD,
                                     strlen(ACCESS_TEST_PASSWORD)) == CRUX_ACCESS_OK);
}

static void boot_access(void)
{
    crux_access_session_t admin;

    jar_count = 0u;
    access_test_boot(&policy);
    CHECK(crux_access_provision_first_account(ACCESS_TEST_ADMIN, ACCESS_TEST_PASSWORD,
                                              strlen(ACCESS_TEST_PASSWORD), "administrator",
                                              &access_test_serial) == CRUX_ACCESS_OK);
    admin = access_test_session(ACCESS_TEST_ADMIN, ACCESS_TEST_PASSWORD, &access_test_serial);
    create(admin, "auditor", "auditor");
    create(admin, "viewer", "viewer");
    create(admin, "forced", "auditor");
    CHECK(crux_access_account_reset_password(admin, "forced", ACCESS_TEST_PASSWORD,
                                             strlen(ACCESS_TEST_PASSWORD)) == CRUX_ACCESS_OK);
    crux_access_logout(&admin);
    session_test_setup_web();
}

void web_events_setup(void)
{
    event_test_boot();
    boot_access();
    access_fake_events_clear();
}

void web_events_setup_no_ring(void)
{
    event_test_reset();
    boot_access();
    access_fake_events_clear();
}

const session_jar_t *web_events_jar(const char *user)
{
    for (size_t index = 0; index < jar_count; ++index) {
        if (strcmp(jar_names[index], user) == 0) {
            return &jars[index];
        }
    }
    CHECK(jar_count < 4u);
    snprintf(jar_names[jar_count], sizeof(jar_names[jar_count]), "%s", user);
    CHECK(session_login(user, SESSION_TEST_PASSWORD, &jars[jar_count])->status == 200);
    CHECK(jars[jar_count].session[0] != '\0');
    access_fake_events_clear();
    return &jars[jar_count++];
}

const fake_reply_t *web_events_get(const session_jar_t *jar, const char *query)
{
    static char url[160];

    if (query == NULL) {
        snprintf(url, sizeof(url), "%s", EVENTS_URL);
    } else {
        snprintf(url, sizeof(url), "%s?%s", EVENTS_URL, query);
    }
    return session_with(jar, CRUX_WEB_GET, url, NULL);
}

const fake_reply_t *web_events_anonymous(void)
{
    session_request_t request = {
        .method = CRUX_WEB_GET, .url = EVENTS_URL, .host = SESSION_TEST_HOST};

    return session_send(&request);
}

const fake_reply_t *web_events_with_body(const session_jar_t *jar)
{
    session_request_t request = {.method = CRUX_WEB_GET,
                                 .url = EVENTS_URL,
                                 .cookie = jar->header,
                                 .host = SESSION_TEST_HOST,
                                 .content_type = "application/json",
                                 .body = "{}"};

    return session_send(&request);
}

void web_events_emit(crux_security_event_id_t id, crux_security_event_result_t result,
                     const char *user, const char *subject)
{
    event_test_emit(id, result, user, subject);
    (void)event_test_drain_all();
    event_test_lines_clear();
}

void web_events_emit_event(const crux_security_event_t *event)
{
    crux_security_event_emit(event);
    (void)event_test_drain_all();
    event_test_lines_clear();
}

size_t web_events_denials(void)
{
    return access_fake_event_count_of(CRUX_ACCESS_EVENT_PERMISSION_DENIED);
}

void web_events_expect_body(const fake_reply_t *reply, int status, const char *body)
{
    CHECK(reply->origin == FAKE_FROM_CORE);
    if (strcmp(reply->body, body) != 0 || reply->status != status) {
        printf("  expected %d %s\n  got      %d %s\n", status, body, reply->status, reply->body);
    }
    CHECK(reply->status == status);
    CHECK(strcmp(reply->body, body) == 0);
}

void web_events_expect_error(const fake_reply_t *reply, int status, const char *code)
{
    char expected[64];

    snprintf(expected, sizeof(expected), "{\"code\":\"%s\"}", code);
    web_events_expect_body(reply, status, expected);
}

void web_events_expect_headers(const fake_reply_t *reply)
{
    const char *value = fake_reply_header(reply, "Content-Type");

    CHECK(value != NULL && strcmp(value, "application/json") == 0);
    value = fake_reply_header(reply, "Cache-Control");
    CHECK(value != NULL && strcmp(value, "no-store") == 0);
    value = fake_reply_header(reply, "X-Content-Type-Options");
    CHECK(value != NULL && strcmp(value, "nosniff") == 0);
    value = fake_reply_header(reply, "Referrer-Policy");
    CHECK(value != NULL && strcmp(value, "no-referrer") == 0);
    CHECK(fake_reply_header(reply, "Access-Control-Allow-Origin") == NULL);
}

void web_events_run_case(const char *name, void (*body)(void))
{
    pid_t child;
    int status = 0;

    fflush(NULL);
    child = fork();
    if (child < 0) {
        perror("fork");
        exit(2);
    }
    if (child == 0) {
        body();
        fflush(NULL);
        crux_test_child_exit(access_test_failures == 0 && event_test_failures == 0 ? 0 : 1);
    }
    waitpid(child, &status, 0);
    ++cases_run;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        printf("CASE FAILED: %s (status %d)\n", name, status);
        ++cases_failed;
    }
}

int web_events_finish(const char *suite)
{
    printf("%s: %u cases, %u failed\n", suite, cases_run, cases_failed);
    return cases_failed == 0 ? 0 : 1;
}
