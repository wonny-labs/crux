/* SPDX-License-Identifier: Apache-2.0 */

/* The application scenario of the framework on native_sim (specification sections 3 and
 * 4, delivery stage 3). One run, thirteen boots of the fixture application (../fixture): the
 * simulated watchdog of Crux System restarts the simulated process after a missed feed, Crux Reboot
 * restarts it on the reboot command, and the retained region over the test-only retained memory of
 * ../common survives both. Each boot picks the fixture's behaviour, starts the framework with the
 * fixture's descriptor and prints what the console harness of testcase.yaml matches, in order:
 *
 *   1. The contract (criteria 4, 5, 6, 21, 23, 8 and 34): a descriptor without an entry and a
 *      second start are refused; init, the start prerequisites, then start, last in startup; the
 *      status item and the parameter in device management; every route answers 401 without a
 *      session except the public ones; an account of the read-only role cannot stop or start the
 *      application or update the parameter; an operator stop and start; a runtime dependency that
 * fails and recovers, with its health item; a reported fault; then the reboot command.
 *   2. stop returns an error: the supervisor stops feeding, calls safe_state, and the image
 * restarts (criterion 8).
 *   3. The worker stops feeding its channel: the expiry is recorded and the image restarts
 *      (criterion 9).
 *   4. start passes its deadline: the record names the step and the image restarts (criterion 20).
 *   5. stop passes its deadline: the image restarts (criterion 21).
 *   6. init fails after its registrations: fault, safe_state, the registrations released, the
 *      device operational, device management answers (criterion 8).
 *   7. The activation of the second channel is refused, and
 *   8. start returns an error: the activated channels are deleted, fault, safe_state, the
 * device operational, device management answers (criterion 22).
 *   9. A start prerequisite fails at boot: the application is held and the device degraded;
 * an operator start while it is down stays held; after the service recovers, an operator start runs
 * it (criterion 23); then the reboot command,
 * which stops the running application with the reason planned reset before the reset (section 3.3).
 *  10. A normal boot after the planned reset, then the reboot command.
 *  11. The TLS certificate start is refused (section 4.1): web management stays off and reports
 *      failed, and the configuration and status services, the command line, the reboot thread and
 *      the start prerequisites behave as after a successful start. The start is wrapped at link
 *      time (CMakeLists.txt), because no public Crux interface can store a certificate of another
 *      key; the wrapper returns before Crux's module runs, so the module's own state and event are
 *      not those of a real refusal. Then the reboot command.
 *  12. The monitor's channel is report only. The monitor stops feeding it for longer than the
 *      watchdog allows: the device runs on, with a warning and a status item, until the monitor
 *      feeds again. The alarm of a second hang ends with an operator stop. In a third one the
 *      worker stops feeding too, and the image restarts (criterion 9).
 *  13. The record names the worker and not the monitor.
 *
 * The safe-mode threshold is above the five fault resets of the run, so no boot enters safe mode.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/access.h>
#include <crux/app.h>
#include <crux/config_service.h>
#include <crux/framework_test.h>
#include <crux/tls_certificate_start.h>
#include <crux/web.h>
/* Test-only: Crux's session creation for channel adapters, which no product includes, so that this
 * test can make an account of the read-only role (CMakeLists.txt). */
#include <crux_access_adapter.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "fixture.h"
#include "https.h"
#include "scenario.h"

#define USER "operator"
#define PASSWORD "application scenario password"
/* An account of the product's read-only role, which holds status.read and not system.reboot. */
#define READER "reader"
#define READER_PASSWORD "application scenario reader"
#define READER_ROLE "read-only"
#define APPLICATION_IS(state)                                                                      \
    "{\"name\":\"device.application\",\"status\":\"ok\",\"type\":\"text\","                        \
    "\"value\":\"" state "\"}"
#define WAIT_STEP_MS 100
#define WAIT_STEPS 100

/* The route table that Crux generates for the image (crux_web_routes() of
 * framework/management/management.cmake). */
extern const crux_web_route_t *const crux_web_route_table[];
extern const size_t crux_web_route_count;

static char response[8192];

/* Boot 11: the TLS certificate start is refused, as Crux refuses a stored certificate of another
 * key. The other boots run Crux's start. */
static bool tls_refused;
static unsigned tls_refusals;

// NOLINTBEGIN(bugprone-reserved-identifier): the names that GNU ld's --wrap gives.
crux_tls_certificate_result_t
__real_crux_tls_certificate_start(const crux_tls_certificate_options_t *options,
                                  crux_tls_certificate_start_t *how);
crux_tls_certificate_result_t
__wrap_crux_tls_certificate_start(const crux_tls_certificate_options_t *options,
                                  crux_tls_certificate_start_t *how);

crux_tls_certificate_result_t
__wrap_crux_tls_certificate_start(const crux_tls_certificate_options_t *options,
                                  crux_tls_certificate_start_t *how)
{
    if (!tls_refused) {
        return __real_crux_tls_certificate_start(options, how);
    }
    tls_refusals++;
    return CRUX_TLS_CERTIFICATE_ERR_KEY_MISMATCH;
}
// NOLINTEND(bugprone-reserved-identifier)

static void fail(const char *what)
{
    char text[160];

    (void)snprintf(text, sizeof text, "application scenario FAILED: %s", what);
    scenario_say(text);
}

static void say(const char *what)
{
    char text[160];

    (void)snprintf(text, sizeof text, "application scenario: %s", what);
    scenario_say(text);
}

static bool expect(const char *text)
{
    if (!scenario_console_expect(text)) {
        fail(text);
        return false;
    }
    return true;
}

/* Make the first account on the serial command line and log in with it. */
static bool account_and_login(void)
{
    if (!expect("login: ")) {
        return false;
    }
    scenario_console_type("!setup");
    if (!expect("new user: ")) {
        return false;
    }
    scenario_console_type(USER);
    if (!expect("password: ")) {
        return false;
    }
    scenario_console_type(PASSWORD);
    if (!expect("repeat: ")) {
        return false;
    }
    scenario_console_type(PASSWORD);
    if (!expect("account created") || !expect("login: ")) {
        return false;
    }
    scenario_console_type(USER);
    if (!expect("password: ")) {
        return false;
    }
    scenario_console_type(PASSWORD);
    return expect("> ");
}

/* Log in on the serial command line with an existing account. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
static bool login(const char *user, const char *password)
{
    if (!expect("login: ")) {
        return false;
    }
    scenario_console_type(user);
    if (!expect("password: ")) {
        return false;
    }
    scenario_console_type(password);
    return expect("> ");
}

/* End the console session and log in with another account. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
static bool relogin(const char *user, const char *password)
{
    scenario_console_type("logout");
    return login(user, password);
}

/* Make the read-only account in the administrator's name. The test makes it through
 * Crux Access itself and not with the `account create` command. */
static bool reader_created(void)
{
    const crux_access_origin_t origin = {CRUX_ACCESS_CHANNEL_SERIAL, {0}, 0u};
    crux_access_session_t session = {0u};
    uint32_t retry_after_ms = 0u;

    if (crux_access_login_password(USER, PASSWORD, strlen(PASSWORD), &origin, &session,
                                   &retry_after_ms) != CRUX_ACCESS_OK) {
        fail("the administrator's login for the read-only account");
        return false;
    }
    const crux_access_result_t created = crux_access_account_create(
        session, READER, READER_ROLE, READER_PASSWORD, strlen(READER_PASSWORD));

    crux_access_logout(&session);
    if (created != CRUX_ACCESS_OK) {
        fail("the read-only account");
        return false;
    }
    return true;
}

/* A command whose output holds reply, and the prompt after it. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
static bool command(const char *line, const char *reply)
{
    scenario_console_type(line);
    return expect(reply) && expect("> ");
}

static bool device_is(crux_framework_state_t state)
{
    for (int step = 0; step < WAIT_STEPS; step++) {
        if (fixture_device_state() == state) {
            return true;
        }
        k_msleep(WAIT_STEP_MS);
    }
    return false;
}

static bool count_reaches(unsigned (*count)(void), unsigned value)
{
    for (int step = 0; step < WAIT_STEPS; step++) {
        if (count() >= value) {
            return true;
        }
        k_msleep(WAIT_STEP_MS);
    }
    return false;
}

static bool worker_counts(void)
{
    const uint32_t before = fixture_counter();

    k_msleep(500);
    return fixture_counter() > before;
}

/* A public route is the login, its attempt result or a static sign-in asset (a fixed GET path
 * outside /api), and nothing else (section 6.2). */
static bool public_route_allowed(const crux_web_route_t *route)
{
    if (strcmp(route->path, "/api/v1/session") == 0) {
        return route->methods == CRUX_WEB_POST;
    }
    if (strcmp(route->path, "/api/v1/session/attempt/{id}") == 0) {
        return route->methods == CRUX_WEB_GET;
    }
    return strncmp(route->path, "/api", 4) != 0 && strchr(route->path, '{') == NULL &&
           route->methods == CRUX_WEB_GET;
}

/* The route's path with each parameter segment replaced by a word. */
static void concrete_path(const char *pattern, char *path, size_t capacity)
{
    size_t used = 0u;

    for (const char *at = pattern; *at != '\0' && used + 1u < capacity; at++) {
        if (*at == '{') {
            const char *end = strchr(at, '}');

            if (end == NULL) {
                break;
            }
            for (const char *word = "x0"; *word != '\0' && used + 1u < capacity; word++) {
                path[used++] = *word;
            }
            at = end;
        } else {
            path[used++] = *at;
        }
    }
    path[used] = '\0';
}

static const char *const method_names[] = {"GET", "POST", "PUT", "DELETE", "PATCH"};

/* Criterion 34, delivery stage 3: a request without a session to every route of the generated
 * table. Each route whose access class is not @public answers 401; the @public ones are only the
 * login, its attempt result and static sign-in assets, and they are not sent, so no login attempt
 * starts. */
static bool route_sweep(void)
{
    unsigned refused = 0u;
    unsigned publics = 0u;
    char path[128];
    char text[160];

    for (size_t index = 0; index < crux_web_route_count; index++) {
        const crux_web_route_t *route = crux_web_route_table[index];

        if (strcmp(route->access, CRUX_WEB_PUBLIC) == 0) {
            publics++;
            if (!public_route_allowed(route)) {
                (void)snprintf(text, sizeof text, "a public route that is not allowed: %s",
                               route->path);
                fail(text);
                return false;
            }
            continue;
        }
        concrete_path(route->path, path, sizeof path);
        for (unsigned bit = 0; bit < 5u; bit++) {
            if ((route->methods & (1u << bit)) == 0u) {
                continue;
            }
            const int status = https_request(method_names[bit], path, "X-Crux-Request: 1\r\n", NULL,
                                             response, sizeof response);

            if (status != 401) {
                (void)snprintf(text, sizeof text, "%s %s without a session answered %d",
                               method_names[bit], path, status);
                fail(text);
                return false;
            }
            refused++;
        }
    }
    (void)snprintf(text, sizeof text, "route sweep routes=%u refused=%u public=%u",
                   (unsigned)crux_web_route_count, refused, publics);
    say(text);
    return refused > 0u && publics > 0u;
}

/* The parameter of the fixture in device management, through the configuration route. */
static bool parameter_shown(void)
{
    char cookie[512];
    char headers[600];

    if (https_login(USER, PASSWORD, cookie, sizeof cookie) != 0) {
        fail("the web login");
        return false;
    }
    (void)snprintf(headers, sizeof headers, "%sX-Crux-Request: 1\r\n", cookie);
    const int status = https_request("GET", "/api/v1/config/fixture.period", headers, NULL,
                                     response, sizeof response);

    if (status != 200 || strstr(response, "fixture.period") == NULL) {
        fail("the parameter route");
        return false;
    }
    return true;
}

/* Gap C20: once the framework has released the application's registrations, the configuration
 * service answers its parameter as missing, to the application's own read and to the configuration
 * route (404 not_found, Crux web_management_routes.c). The withdrawal may wait for the service's
 * lock, so the read is repeated for up to five seconds. */
#define WITHDRAWAL_ATTEMPTS 50
#define WITHDRAWAL_POLL_MS 100

static bool parameter_withdrawn(void)
{
    crux_config_value_t value;
    crux_config_service_result_t result = CRUX_CONFIG_SERVICE_OK;

    for (int attempt = 0; attempt < WITHDRAWAL_ATTEMPTS; attempt++) {
        result = crux_config_service_try_read("fixture.period", &value, NULL, 0u);
        if (result == CRUX_CONFIG_SERVICE_ERR_NOT_FOUND) {
            break;
        }
        k_msleep(WITHDRAWAL_POLL_MS);
    }
    if (result != CRUX_CONFIG_SERVICE_ERR_NOT_FOUND) {
        printk("try_read result=%d\n", (int)result);
        fail("the withdrawn parameter's read");
        return false;
    }
    char cookie[512];
    char headers[600];

    if (https_login(USER, PASSWORD, cookie, sizeof cookie) != 0) {
        fail("the web login after the fault");
        return false;
    }
    (void)snprintf(headers, sizeof headers, "%sX-Crux-Request: 1\r\n", cookie);
    const int status = https_request("GET", "/api/v1/config/fixture.period", headers, NULL,
                                     response, sizeof response);

    if (status != 404 || strstr(response, "\"not_found\"") == NULL) {
        printk("route status=%d\n", status);
        fail("the withdrawn parameter's route");
        return false;
    }
    return true;
}

/* Criterion 34, a permission checked inside a session-class route: PUT /api/v1/config/{name} needs
 * only a session in the route table, and the configuration service then checks the parameter's
 * write permission. The fixture's parameter is read with status.read, which the read-only role
 * holds, and written with config.save, which it does not hold, so the reader's update answers 403
 * permission_denied (Crux web_management_routes.c, on_config_put, at the pin) and the value read
 * back is still the fixture's default. Origin and the XSRF token are those of the session, so the
 * refusal is the permission's and not the CSRF check's (that one answers csrf_rejected). */
static bool reader_update_refused(void)
{
    char cookie[512];
    char headers[900];
    char token[96];

    if (https_login(READER, READER_PASSWORD, cookie, sizeof cookie) != 0) {
        fail("the reader's web login");
        return false;
    }
    const char *start = strstr(cookie, "XSRF-TOKEN=");

    if (start == NULL) {
        fail("the reader's XSRF-TOKEN cookie");
        return false;
    }
    start += strlen("XSRF-TOKEN=");
    const size_t length = strcspn(start, ";\r\n");

    if (length == 0u || length >= sizeof token) {
        fail("the reader's XSRF token");
        return false;
    }
    memcpy(token, start, length);
    token[length] = '\0';
    (void)snprintf(headers, sizeof headers,
                   "%sOrigin: https://" HTTPS_HOST "\r\nX-XSRF-TOKEN: %s\r\n"
                   "X-Crux-Request: 1\r\nContent-Type: application/json\r\n",
                   cookie, token);
    int status = https_request("PUT", "/api/v1/config/fixture.period", headers, "{\"value\":200}",
                               response, sizeof response);

    if (status != 403 || strstr(response, "\"permission_denied\"") == NULL) {
        fail("the reader's parameter update");
        return false;
    }
    (void)snprintf(headers, sizeof headers, "%sX-Crux-Request: 1\r\n", cookie);
    status = https_request("GET", "/api/v1/config/fixture.period", headers, NULL, response,
                           sizeof response);
    if (status != 200 || strstr(response, "\"value\":100}") == NULL) {
        fail("the parameter after the reader's update");
        return false;
    }
    return true;
}

static void boot_contract(void)
{
    if (crux_framework_start(fixture_incomplete_descriptor()) ==
        CRUX_FRAMEWORK_ERR_INVALID_DESCRIPTOR) {
        say("a descriptor without safe_state is refused");
    }
    if (crux_framework_start(fixture_descriptor(FIXTURE_NORMAL)) != CRUX_FRAMEWORK_OK) {
        fail("the start function");
        return;
    }
    if (crux_framework_start(fixture_descriptor(FIXTURE_NORMAL)) ==
        CRUX_FRAMEWORK_ERR_ALREADY_STARTED) {
        say("a second start is refused");
    }
    if (!device_is(CRUX_FRAMEWORK_STATE_OPERATIONAL) || !worker_counts()) {
        fail("an operational device with a running application");
        return;
    }
    say("device operational, application running");
    if (!account_and_login() ||
        !command("status", "{\"name\":\"fixture.counter\",\"status\":\"ok\",\"type\":\"u32\"")) {
        return;
    }
    say("the status service shows fixture.counter");
    if (!parameter_shown()) {
        return;
    }
    say("the configuration service shows fixture.period");
    if (!route_sweep()) {
        return;
    }

    /* Criterion 34: the read-only role holds no system.reboot, so its stop is refused as an unknown
     * command and the application keeps running. */
    if (!reader_created() || !relogin(READER, READER_PASSWORD) ||
        !command("application stop", "unknown command")) {
        return;
    }
    k_msleep(1000);
    if (fixture_stops() != 0u || !worker_counts() ||
        !command("status", APPLICATION_IS("running"))) {
        fail("the application after the read-only stop");
        return;
    }
    say("read-only account: application stop refused, application running");
    if (!reader_update_refused()) {
        return;
    }
    say("read-only account: parameter update refused, value unchanged");
    if (!relogin(USER, PASSWORD)) {
        return;
    }

    /* Criterion 21: an operator stop, then an operator start without init. */
    if (!command("application stop", "application stop requested") ||
        !count_reaches(fixture_stops, 1u) || !count_reaches(fixture_safe_states, 1u)) {
        return;
    }
    k_msleep(1500);
    if (fixture_device_state() != CRUX_FRAMEWORK_STATE_OPERATIONAL) {
        fail("the device after the operator stop");
        return;
    }
    say("operator stop: stop, then safe state, device operational");

    /* Criterion 34: the read-only role cannot start the stopped application either. */
    if (!relogin(READER, READER_PASSWORD) || !command("application start", "unknown command")) {
        return;
    }
    k_msleep(1000);
    if (fixture_starts() != 1u || !command("status", APPLICATION_IS("stopped"))) {
        fail("the application after the read-only start");
        return;
    }
    say("read-only account: application start refused, application stopped");
    if (!relogin(USER, PASSWORD)) {
        return;
    }
    if (!command("application start", "application start requested") ||
        !count_reaches(fixture_starts, 2u) || fixture_inits() != 1u || !worker_counts()) {
        fail("the operator start");
        return;
    }
    say("operator start: started again without init");

    /* Criterion 23: a runtime dependency fails while the application runs. */
    (void)crux_framework_inject(CRUX_FRAMEWORK_FAULT_SERVICE_DOWN, "configuration");
    if (!device_is(CRUX_FRAMEWORK_STATE_DEGRADED) || !worker_counts() ||
        fixture_health(CRUX_FRAMEWORK_SERVICE_CONFIGURATION) != CRUX_FRAMEWORK_HEALTH_FAILED) {
        fail("the runtime dependency");
        return;
    }
    say("runtime dependency failed: device degraded, application running");
    if (!command("status", "{\"name\":\"device.health.configuration\",\"status\":\"ok\","
                           "\"type\":\"text\",\"value\":\"failed\"}")) {
        return;
    }
    say("the status service shows device.health.configuration failed");
    (void)crux_framework_inject(CRUX_FRAMEWORK_FAULT_SERVICE_UP, "configuration");
    if (!device_is(CRUX_FRAMEWORK_STATE_OPERATIONAL)) {
        fail("the recovered dependency");
        return;
    }
    say("runtime dependency recovered: device operational");

    /* Criterion 8: the running application reports a fault. */
    fixture_report_fault();
    if (!count_reaches(fixture_stops, 2u) || !count_reaches(fixture_safe_states, 2u)) {
        fail("the reported fault");
        return;
    }
    k_msleep(1500);
    if (fixture_device_state() != CRUX_FRAMEWORK_STATE_OPERATIONAL) {
        fail("the device after the reported fault");
        return;
    }
    say("reported fault: stop, then safe state, device operational");
    if (!command("status", APPLICATION_IS("fault")) ||
        !command("status", "{\"name\":\"fixture.counter\",\"status\":\"not_ready\"")) {
        return;
    }
    say("the status service shows the application in fault and its item released");
    if (!parameter_withdrawn()) {
        return;
    }
    say("the configuration service answers the released parameter as missing");
    if (command("reboot", "restart requested")) {
        say("restart requested");
    }
}

/* Boot 9: the reboot command stops the running application with the reason planned reset, then
 * calls safe_state, before Crux Reboot resets (section 3.3). The log lines of that stop would come
 * too late before the reset, so this thread, of the application thread's priority and above the
 * reboot thread's, checks the fixture's counts right after that stop and prints. */
static void planned_reset(void)
{
    const unsigned safe_before = fixture_safe_states();

    fixture_expect_stop();
    if (!command("reboot", "restart requested")) {
        return;
    }
    /* No scenario_say() until the check is done: its log flush can sleep, and the reboot thread
     * would then reset first. printk() writes at once. */
    if (!fixture_wait_for_stop(10000) ||
        fixture_last_stop_reason() != (int)CRUX_APP_STOP_PLANNED_RESET) {
        fail("the stop before the planned reset");
        return;
    }
    if (fixture_safe_states() != safe_before + 1u) {
        fail("the safe state before the planned reset");
        return;
    }
    printk("\napplication scenario: planned reset: stop with the reason planned reset, then safe "
           "state\n");
}

/* Boots that end in a fault of the application and keep the device: device management
 * answers, and the reboot command leads to the next boot. */
static void fault_kept(const char *what, unsigned starts)
{
    char text[160];

    if (!count_reaches(fixture_safe_states, 1u) || fixture_starts() != starts ||
        !device_is(CRUX_FRAMEWORK_STATE_OPERATIONAL)) {
        fail(what);
        return;
    }
    (void)snprintf(text, sizeof text, "%s: safe state %u, device operational", what,
                   fixture_safe_states());
    say(text);
    if (!account_and_login() ||
        !command("status", "{\"name\":\"device.application\",\"status\":\"ok\",\"type\":"
                           "\"text\",\"value\":\"fault\"}")) {
        return;
    }
    say("device management answers");
    if (command("reboot", "restart requested")) {
        say("restart requested");
    }
}

static bool reboot_thread_found;

static void find_reboot_thread(const struct k_thread *thread, void *unused)
{
    (void)unused;
    const char *name = k_thread_name_get((k_tid_t)thread);

    if (name != NULL && strcmp(name, "reboot") == 0) {
        reboot_thread_found = true;
    }
}

static bool healthy(crux_framework_service_t service)
{
    return fixture_health(service) == CRUX_FRAMEWORK_HEALTH_HEALTHY;
}

#define HEALTH_IS(service, value)                                                                  \
    "{\"name\":\"device.health." service "\",\"status\":\"ok\",\"type\":\"text\","                 \
    "\"value\":\"" value "\"}"

/* Boot 11: only web management is off after the refused TLS certificate start. */
static void tls_certificate_refused(void)
{
    if (tls_refusals != 1u) {
        fail("the wrapped TLS certificate start");
        return;
    }
    if (!device_is(CRUX_FRAMEWORK_STATE_OPERATIONAL) || !count_reaches(fixture_starts, 1u) ||
        !worker_counts()) {
        fail("the start with the TLS certificate refused");
        return;
    }
    say("TLS certificate refused: device operational, application running");
    const bool services = healthy(CRUX_FRAMEWORK_SERVICE_CONFIGURATION) &&
                          healthy(CRUX_FRAMEWORK_SERVICE_STATUS) &&
                          healthy(CRUX_FRAMEWORK_SERVICE_CLI);

    if (!services || fixture_health(CRUX_FRAMEWORK_SERVICE_WEB) != CRUX_FRAMEWORK_HEALTH_FAILED) {
        fail("the health with the TLS certificate refused");
        return;
    }
    say("TLS certificate refused: configuration, status and command line healthy, web failed");
    k_thread_foreach(find_reboot_thread, NULL);
    if (!reboot_thread_found) {
        fail("the reboot thread with the TLS certificate refused");
        return;
    }
    say("TLS certificate refused: the reboot thread runs");
    if (https_request("GET", "/", NULL, NULL, response, sizeof response) != -1) {
        fail("an answer on the web port with the TLS certificate refused");
        return;
    }
    say("TLS certificate refused: no answer on the web port");
    /* The status items come in a fixed order: each service's health in the order of
     * crux_framework_service_t. */
    if (!account_and_login()) {
        return;
    }
    scenario_console_type("status");
    if (!expect(HEALTH_IS("configuration", "healthy")) || !expect(HEALTH_IS("status", "healthy")) ||
        !expect(HEALTH_IS("web", "failed")) || !expect(HEALTH_IS("command-line", "healthy")) ||
        !expect("{\"name\":\"device.certificate\",\"status\":\"ok\",\"type\":\"text\","
                "\"value\":\"refused\"}") ||
        !expect("> ")) {
        return;
    }
    say("TLS certificate refused: the status service shows web failed and the others healthy");
    say("TLS certificate refused: the status service shows the certificate refused");
}

#define LATE_CHANNEL_IS(name)                                                                      \
    "{\"name\":\"device.late_channel\",\"status\":\"ok\",\"type\":\"text\","                       \
    "\"value\":\"" name "\"}"

/* Let the monitor stop feeding, and wait for its reload period (3 s), the watchdog's timeout (2 s)
 * and two periods of the supervisor (500 ms), with a margin. */
static bool monitor_hangs(void)
{
    const unsigned safe_before = fixture_safe_states();

    fixture_feed(true, false);
    k_msleep(8000);
    if (fixture_safe_states() != safe_before || !worker_counts() ||
        fixture_device_state() != CRUX_FRAMEWORK_STATE_OPERATIONAL) {
        fail("the device while the report-only channel is late");
        return false;
    }
    return command("status", LATE_CHANNEL_IS("monitor"));
}

/* Boot 12: a hang of the thread with the report-only channel. */
static void report_only_channel(void)
{
    if (!device_is(CRUX_FRAMEWORK_STATE_OPERATIONAL) || !worker_counts() || !account_and_login() ||
        !command("status", LATE_CHANNEL_IS("none")) || !monitor_hangs()) {
        return;
    }
    say("report-only channel late: device operational, the status service names it");
    fixture_feed(true, true);
    k_msleep(1500);
    if (!command("status", LATE_CHANNEL_IS("none"))) {
        return;
    }
    say("report-only channel fed again: the alarm ended");

    /* An operator stop ends the alarm, and a new start is not late. */
    if (!monitor_hangs() || !command("application stop", "application stop requested") ||
        !count_reaches(fixture_stops, 1u)) {
        fail("the operator stop with a late channel");
        return;
    }
    k_msleep(1500);
    if (!command("status", LATE_CHANNEL_IS("none"))) {
        return;
    }
    fixture_feed(true, true);
    if (!command("application start", "application start requested") ||
        !count_reaches(fixture_starts, 2u) || !worker_counts() ||
        !command("status", LATE_CHANNEL_IS("none"))) {
        fail("the operator start after a late channel");
        return;
    }
    say("report-only channel after an operator stop and start: no alarm");

    /* The alarm of one thread hides no hang of another. */
    if (!monitor_hangs()) {
        return;
    }
    say("report-only channel late: the worker hangs too");
    fixture_feed(false, false);
}

static void start_or_fail(fixture_behaviour_t behaviour)
{
    if (crux_framework_start(fixture_descriptor(behaviour)) != CRUX_FRAMEWORK_OK) {
        fail("the start function");
    }
}

/* Boots 2 and 5: log in and ask for an operator stop, whose stop fails or hangs. */
static void stop_by_operator(fixture_behaviour_t behaviour)
{
    start_or_fail(behaviour);
    if (!device_is(CRUX_FRAMEWORK_STATE_OPERATIONAL) || !account_and_login()) {
        return;
    }
    if (command("application stop", "application stop requested")) {
        say("operator stop requested");
    }
}

int main(void)
{
    char text[64];
    const int boot = scenario_boot_number();

    scenario_forward_log();
    (void)snprintf(text, sizeof text, "application scenario boot %d", boot);
    scenario_say(text);
    switch (boot) {
    case 1:
        boot_contract();
        break;
    case 2:
        stop_by_operator(FIXTURE_STOP_FAILS);
        break;
    case 3:
        start_or_fail(FIXTURE_THREAD_STALLS);
        say("waiting for the stalled worker");
        break;
    case 4:
        say("start will pass its deadline");
        start_or_fail(FIXTURE_START_HANGS);
        break;
    case 5:
        stop_by_operator(FIXTURE_STOP_HANGS);
        break;
    case 6:
        start_or_fail(FIXTURE_INIT_FAILS);
        fault_kept("init failed", 0u);
        break;
    case 7:
        (void)crux_framework_inject(CRUX_FRAMEWORK_FAULT_CHANNEL_REFUSED, "monitor");
        start_or_fail(FIXTURE_NORMAL);
        fault_kept("activation refused", 0u);
        break;
    case 8:
        start_or_fail(FIXTURE_START_FAILS);
        fault_kept("start failed", 1u);
        break;
    case 9:
        (void)crux_framework_inject(CRUX_FRAMEWORK_FAULT_SERVICE_DOWN, "configuration");
        start_or_fail(FIXTURE_NORMAL);
        if (!device_is(CRUX_FRAMEWORK_STATE_DEGRADED) || fixture_starts() != 0u) {
            fail("the hold");
            break;
        }
        say("held by a start prerequisite, device degraded");
        /* An operator start while the prerequisite is still down is held for it. */
        if (!account_and_login() || !command("application start", "application start requested")) {
            break;
        }
        k_msleep(1000);
        if (fixture_starts() != 0u || !command("status", APPLICATION_IS("held"))) {
            fail("the operator start with the prerequisite down");
            break;
        }
        say("operator start with the prerequisite down: held");
        (void)crux_framework_inject(CRUX_FRAMEWORK_FAULT_SERVICE_UP, "configuration");
        if (!device_is(CRUX_FRAMEWORK_STATE_OPERATIONAL) ||
            !command("application start", "application start requested") ||
            !count_reaches(fixture_starts, 1u) || !worker_counts()) {
            fail("the operator start after the recovery");
            break;
        }
        say("operator start ran the held application");
        planned_reset();
        break;
    case 10:
        start_or_fail(FIXTURE_NORMAL);
        if (!device_is(CRUX_FRAMEWORK_STATE_OPERATIONAL) || !worker_counts()) {
            fail("the boot after the planned reset");
            break;
        }
        say("a normal boot after the planned reset");
        if (account_and_login() && command("reboot", "restart requested")) {
            say("restart requested");
        }
        break;
    case 11:
        tls_refused = true;
        start_or_fail(FIXTURE_NORMAL);
        tls_certificate_refused();
        if (command("reboot", "restart requested")) {
            say("restart requested");
        }
        break;
    case 12:
        start_or_fail(FIXTURE_REPORT_ONLY);
        report_only_channel();
        break;
    case 13:
        start_or_fail(FIXTURE_NORMAL);
        if (!device_is(CRUX_FRAMEWORK_STATE_OPERATIONAL) || !worker_counts()) {
            fail("the boot after the hang of the worker");
            break;
        }
        scenario_say("application scenario done");
        break;
    default:
        fail("more boots than planned");
        break;
    }
    for (;;) {
        k_sleep(K_FOREVER);
    }
    return 0;
}
