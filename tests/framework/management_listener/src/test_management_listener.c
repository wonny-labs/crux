/* SPDX-License-Identifier: Apache-2.0 */

/* The listener of web management in the base composition, built as a product builds it: the
 * framework comes from the Zephyr module of this repository and the Kconfig symbol
 * CONFIG_CRUX_FRAMEWORK, the test calls the start function of <crux/framework.h>,
 * and the CMake file of this scenario names no source or include directory of this repository. A
 * TLS client of this test, in the same process, connects to the listener over Zephyr's loopback
 * interface and verifies the server with the certificate that the framework registered.
 *
 * One image runs the cases in order (ztest runs them in alphanumerical order), because the start
 * function runs once per program. The cases are those of the listener that no other scenario of
 * tests/framework shows: the generated certificate is in Zephyr's credential store with its key and
 * is the one the server presents over the TLS 1.3 suite of the profile, a client that offers only a
 * TLS 1.2 suite is refused, plain HTTP on the TLS port gets no HTTP answer, each file of the
 * packaged page is served with its type and the content policy, the poll of a login attempt
 * without the custom request header is refused as a cross-site request, and the server keeps no
 * network context of a client whose time is up, although that client does not close its side.
 *
 * What this scenario cannot show: a successful login (the base scenario shows it), anything on a
 * board, the strength of a key (the entropy is the simulator's test source), handshake time, heap
 * peaks, or the page in a browser. */

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/app.h>
#include <zephyr/device.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/net/net_context.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_pkt.h>
#include <zephyr/net/net_pkt_filter.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>
#include <zephyr/ztest.h>

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))

/* The trust anchor of the client: the framework's certificate, added as a CA under another tag. */
#define CLIENT_CA_TAG 2
/* A name in the framework's certificate, so that the hostname check passes. */
#define SERVER_NAME "crux"
/* The listener opens on Zephyr's own thread, so the first connects can be refused. */
#define CONNECT_ATTEMPTS 40
#define CONNECT_RETRY_MS 100
#define READ_WAIT_MS 3000
#define POLLS 50
#define POLL_MS 100
/* IANA numbers of the cipher suites: the TLS 1.3 suite of the profile, and a TLS 1.2 one. */
#define SUITE_TLS13_AES_128_GCM_SHA256 0x1301
#define SUITE_TLS12_ECDHE_ECDSA_AES_128_GCM_SHA256 0xC02B

#define RESPONSE_CAPACITY 8192u

/* Longer than Zephyr's TCP keeps a connection whose other end does not close. */
#define TCP_GIVES_UP_MS 60000
/* The server's thread and the stack need a moment for the close. */
#define CLOSE_MARGIN_MS 2000
#define TCP_FLAG_FIN 0x01u
#define TCP_FLAG_RST 0x04u

static char log_text[16384];
static size_t log_length;
static uint8_t trust_anchor[4096];
static char response[RESPONSE_CAPACITY];
static char attempt_id[80];
/* The errno of the last connect that failed, saved before the socket is closed or the thread
 * sleeps, and the cipher suite of the last verified exchange (0 when the socket could not say). */
static int last_connect_errno;
static int last_suite;

/* Everything that Crux Logging wrote since the last call, appended to what was read before.
 * log_flush() wakes the log thread and returns when every message is written. */
static const char *drain_log(void)
{
    log_flush();
    log_length += uart_emul_get_tx_data(LOG_UART, (uint8_t *)log_text + log_length,
                                        sizeof log_text - 1u - log_length);
    log_text[log_length] = '\0';
    return log_text;
}

/* A search that does not stop at a NUL, because a packaged file can be compressed. */
static bool contains(const char *haystack, size_t length, const char *needle)
{
    const size_t size = strlen(needle);

    for (size_t at = 0; at + size <= length; at++) {
        if (memcmp(haystack + at, needle, size) == 0) {
            return true;
        }
    }
    return false;
}

static bool starts_with(const char *text, size_t length, const char *prefix)
{
    const size_t size = strlen(prefix);

    return length >= size && memcmp(text, prefix, size) == 0;
}

static struct net_sockaddr_in loopback_address(void)
{
    struct net_sockaddr_in address = {
        .sin_family = NET_AF_INET,
        .sin_port = net_htons(CONFIG_CRUX_WEB_PORT),
    };

    zassert_equal(zsock_inet_pton(NET_AF_INET, "127.0.0.1", &address.sin_addr), 1);
    return address;
}

/* A TLS socket of the given protocol, optionally restricted to one cipher suite, that requires the
 * peer to present a certificate that chains to the trust anchor and names SERVER_NAME, connected to
 * the listener, retrying while the listener is not open yet. The connect of a TLS socket runs the
 * handshake. Returns the socket, or -1 when no attempt connected, with the errno of the last failed
 * connect in last_connect_errno. */
static int connect_tls(int protocol, int only_suite, int attempts)
{
    const struct net_sockaddr_in address = loopback_address();
    sec_tag_t tags[] = {CLIENT_CA_TAG};
    const int required = ZSOCK_TLS_PEER_VERIFY_REQUIRED;

    for (int attempt = 0; attempt < attempts; attempt++) {
        const int sock = zsock_socket(NET_AF_INET, NET_SOCK_STREAM, protocol);

        zassert_true(sock >= 0, "no socket (errno %d)", errno);
        zassert_equal(
            zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_SEC_TAG_LIST, tags, sizeof tags), 0);
        zassert_equal(zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_PEER_VERIFY, &required,
                                       sizeof required),
                      0);
        zassert_equal(zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_HOSTNAME, SERVER_NAME,
                                       sizeof SERVER_NAME),
                      0);
        if (only_suite != 0) {
            const int suites[] = {only_suite};

            zassert_equal(zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_CIPHERSUITE_LIST, suites,
                                           sizeof suites),
                          0);
        }
        if (zsock_connect(sock, (const struct net_sockaddr *)&address, sizeof address) == 0) {
            return sock;
        }
        last_connect_errno = errno;
        (void)zsock_close(sock);
        k_msleep(CONNECT_RETRY_MS);
    }
    return -1;
}

static int connect_verified(void)
{
    return connect_tls(NET_IPPROTO_TLS_1_3, 0, CONNECT_ATTEMPTS);
}

/* What the peer sent, up to the capacity, until it closes or nothing arrives for a while. */
static size_t read_until_quiet(int sock, char *buffer, size_t capacity)
{
    size_t used = 0;

    while (used + 1u < capacity) {
        struct zsock_pollfd wait = {.fd = sock, .events = ZSOCK_POLLIN};

        if (zsock_poll(&wait, 1, READ_WAIT_MS) <= 0) {
            break;
        }
        const ssize_t got = zsock_recv(sock, buffer + used, capacity - 1u - used, 0);

        if (got <= 0) {
            break;
        }
        used += (size_t)got;
    }
    buffer[used] = '\0';
    return used;
}

/* One request over a new verified TLS 1.3 connection. The answer is in `response`. Returns its
 * length, or -1 when there was no connection. */
static int https_exchange(const char *request)
{
    const int sock = connect_verified();
    const size_t length = strlen(request);

    if (sock < 0) {
        return -1;
    }
    int chosen = 0;
    net_socklen_t size = sizeof chosen;

    last_suite =
        zsock_getsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_CIPHERSUITE_USED, &chosen, &size) == 0
            ? chosen
            : 0;
    for (size_t sent = 0; sent < length;) {
        const ssize_t wrote = zsock_send(sock, request + sent, length - sent, 0);

        zassert_true(wrote > 0, "send failed (errno %d)", errno);
        sent += (size_t)wrote;
    }
    const size_t got = read_until_quiet(sock, response, sizeof response);

    (void)zsock_close(sock);
    return (int)got;
}

static int https_get(const char *path, const char *extra_headers)
{
    char request[512];

    (void)snprintf(request, sizeof request,
                   "GET %s HTTP/1.1\r\nHost: " SERVER_NAME "\r\n%sConnection: close\r\n\r\n", path,
                   extra_headers);
    return https_exchange(request);
}

/* The server answers a verified request for the page over the TLS 1.3 suite of the profile, when
 * the socket can say which suite: the positive control of the cases below. */
static void the_server_answers(void)
{
    const int got = https_get("/", "");

    zassert_true(got > 0, "no verified TLS connection to the listener; log: %s", drain_log());
    zassert_true(starts_with(response, (size_t)got, "HTTP/1.1 200"), "answered: %.60s", response);
    if (last_suite != 0) {
        zassert_equal(last_suite, SUITE_TLS13_AES_128_GCM_SHA256, "suite 0x%x", last_suite);
    } else {
        TC_PRINT("the socket did not report the cipher suite\n");
    }
}

/* Zephyr's TCP answers the server's FIN with a FIN of its own, although the client's socket is
 * still open. While this is set, a packet filter drops that answer, so the client is one that does
 * not close its side, as most clients on other systems do. */
static atomic_t client_keeps_open;

static bool is_client_close(struct npf_test *test, struct net_pkt *pkt)
{
    const struct net_ipv4_hdr *ip = NET_IPV4_HDR(pkt);
    const struct net_tcp_hdr *tcp = (const struct net_tcp_hdr *)(ip + 1);

    ARG_UNUSED(test);
    return atomic_get(&client_keeps_open) != 0 && pkt->buffer->len >= sizeof *ip + sizeof *tcp &&
           ip->proto == NET_IPPROTO_TCP && tcp->dst_port == net_htons(CONFIG_CRUX_WEB_PORT) &&
           (tcp->flags & (TCP_FLAG_FIN | TCP_FLAG_RST)) != 0u;
}

static struct npf_test client_close = {.fn = is_client_close};
static struct npf_rule drop_client_close = {
    .result = NET_DROP, .nb_tests = 1, .tests = {&client_close}};

static void count_connection(struct net_context *context, void *user_data)
{
    if (net_context_is_used(context) && net_context_get_state(context) != NET_CONTEXT_LISTENING &&
        net_sin(&context->local)->sin_port == net_htons(CONFIG_CRUX_WEB_PORT)) {
        ++*(int *)user_data;
    }
}

/* The network contexts of the server's connections, closed ones that the stack still keeps
 * included. */
static int server_connections(void)
{
    int count = 0;

    net_context_foreach(count_connection, &count);
    return count;
}

/* Whether the server's connections are gone within the limit. */
static bool no_connection_within(int limit_ms)
{
    const int64_t end = k_uptime_get() + limit_ms;

    while (server_connections() > 0) {
        if (k_uptime_get() >= end) {
            return false;
        }
        k_msleep(POLL_MS);
    }
    return true;
}

/* A client sends `request`, gets an answer of 200 or none, and then neither sends nor closes. After
 * `period_ms` the server closes it, and must keep nothing of the connection. */
static void expect_released(const char *request, bool answered, int period_ms)
{
    zassert_true(no_connection_within(TCP_GIVES_UP_MS), "connections of an earlier case are left");
    const int sock = connect_verified();

    zassert_true(sock >= 0, "no verified TLS connection to the listener");
    zassert_equal(zsock_send(sock, request, strlen(request), 0), (ssize_t)strlen(request));
    const int64_t from = k_uptime_get();

    if (answered) {
        const size_t got = read_until_quiet(sock, response, sizeof response);

        zassert_true(starts_with(response, got, "HTTP/1.1 200"), "answered: %.60s", response);
    }
    atomic_set(&client_keeps_open, 1);
    zassert_equal(server_connections(), 1);
    const bool released = no_connection_within(period_ms + CLOSE_MARGIN_MS);
    const int took = (int)(k_uptime_get() - from);

    atomic_clear(&client_keeps_open);
    (void)zsock_close(sock);
    TC_PRINT("the server's connection was %s after %d ms\n", released ? "gone" : "still there",
             took);
    zassert_true(released, "the server still keeps the closed connection after %d ms", took);
    zassert_true(took >= period_ms / 2, "closed after %d ms, before its time was up", took);
}

static void *add_filter(void)
{
    npf_append_send_rule(&drop_client_close);
    npf_append_send_rule(&npf_default_ok);
    return NULL;
}

static void clear_filter(void *fixture)
{
    ARG_UNUSED(fixture);
    atomic_clear(&client_keeps_open);
}

ZTEST_SUITE(management_listener, NULL, add_filter, NULL, clear_filter, NULL);

ZTEST(management_listener, test_01_the_framework_starts_the_listener)
{
    zassert_true(device_is_ready(LOG_UART));
    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    const char *log = drain_log();

    zassert_not_null(strstr(log, "phase web management ok"), "%s", log);
    zassert_not_null(strstr(log, "https management started on 127.0.0.1 port 443"), "%s", log);
}

/* The generated certificate is in Zephyr's credential store under the web tag, the private key is
 * there too (only its length is asked for, its bytes are never read), and the boot log carries the
 * fingerprint line. Added as the client's only trust anchor, the certificate verifies the server
 * with the host name check on, so it is the certificate that the listener presents. */
ZTEST(management_listener, test_02_the_registered_certificate_is_the_one_served)
{
    size_t length = sizeof trust_anchor;
    size_t key_length = 0;
    uint8_t probe = 0;

    zassert_equal(tls_credential_get(CONFIG_CRUX_WEB_TLS_SEC_TAG, TLS_CREDENTIAL_PUBLIC_CERTIFICATE,
                                     trust_anchor, &length),
                  0);
    zassert_true(length > 64u && length <= 4088u, "certificate length %u", (unsigned)length);
    zassert_equal(trust_anchor[0], 0x30, "a DER certificate starts with a SEQUENCE");
    zassert_equal(tls_credential_get(CONFIG_CRUX_WEB_TLS_SEC_TAG, TLS_CREDENTIAL_PRIVATE_KEY,
                                     &probe, &key_length),
                  -EFBIG, "the key is registered, and a one byte buffer is too small for it");
    zassert_true(key_length > 0u);
    zassert_equal(
        tls_credential_add(CLIENT_CA_TAG, TLS_CREDENTIAL_CA_CERTIFICATE, trust_anchor, length), 0);

    const char *log = drain_log();

    zassert_not_null(strstr(log, "certificate sha256="), "%s", log);
    zassert_not_null(strstr(log, "source=generated"), "a blank disk gives a generated one: %s",
                     log);
    the_server_answers();
}

/* A client whose only cipher suite is a TLS 1.2 suite is refused. Zephyr takes the version as a
 * minimum, so the suite is the restriction. A failed connect alone would pass for many reasons, so
 * the case has a positive control and looks at the errno: the same client with the same minimum
 * version, options and retries, with one TLS 1.3 suite, must connect, so the listener is open and
 * only the suite differs below; and the refusal must not be a refused connection or a timeout,
 * which would mean that the server never took part in a handshake. Who refused cannot be fully
 * shown in one process: the client and the server share the TLS library, and Zephyr maps an alert
 * from the server and a local failure alike to a failed connect. */
ZTEST(management_listener, test_03_a_client_with_only_a_tls12_suite_is_refused)
{
    const int control =
        connect_tls(NET_IPPROTO_TLS_1_2, SUITE_TLS13_AES_128_GCM_SHA256, CONNECT_ATTEMPTS);

    zassert_true(control >= 0,
                 "the control client (TLS 1.2 minimum, a TLS 1.3 suite) did not connect");
    (void)zsock_close(control);

    last_connect_errno = 0;
    const int sock =
        connect_tls(NET_IPPROTO_TLS_1_2, SUITE_TLS12_ECDHE_ECDSA_AES_128_GCM_SHA256, 1);
    const int why = last_connect_errno;

    if (sock >= 0) {
        (void)zsock_close(sock);
    }
    TC_PRINT("TLS 1.2 suite only: connect %s, errno %d\n", sock >= 0 ? "succeeded" : "failed", why);
    zassert_true(sock < 0, "a client with only a TLS 1.2 suite connected");
    zassert_true(why != 0, "the connect failed and left no errno");
    zassert_true(why != ECONNREFUSED,
                 "the server refused the connection and did not take part in a handshake");
    zassert_true(why != ETIMEDOUT, "the connect timed out: the server did not answer");
    the_server_answers();
}

/* Plain HTTP bytes on the TLS port get no HTTP answer, and the next TLS client is served. */
ZTEST(management_listener, test_04_plain_http_is_not_answered)
{
    const struct net_sockaddr_in address = loopback_address();
    static const char plain[] = "GET / HTTP/1.1\r\nHost: " SERVER_NAME "\r\n\r\n";
    const int sock = zsock_socket(NET_AF_INET, NET_SOCK_STREAM, NET_IPPROTO_TCP);

    zassert_true(sock >= 0);
    zassert_equal(zsock_connect(sock, (const struct net_sockaddr *)&address, sizeof address), 0);
    (void)zsock_send(sock, plain, sizeof plain - 1u, 0);

    const size_t got = read_until_quiet(sock, response, sizeof response);

    (void)zsock_close(sock);
    zassert_false(contains(response, got, "HTTP/"), "plain HTTP was answered: %.40s", response);
    the_server_answers();
}

/* Each file of the packaged folder is served with its type and the content policy header, and its
 * bytes are either the compressed form (the header says gzip) or hold a mark of the file. The
 * packager compresses a file when that is smaller, so the bytes of a small file are not always its
 * text. */
ZTEST(management_listener, test_05_the_page_files_are_served_with_type_and_policy)
{
    static const struct {
        const char *path;
        const char *type;
        const char *mark;
    } files[] = {
        {"/", "text/html", "Crux device management"},
        {"/index.html", "text/html", "Crux device management"},
        {"/page.css", "text/css", "background"},
        {"/page.js", "text/javascript", "X-Crux-Request"},
    };

    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        const int got = https_get(files[i].path, "");

        zassert_true(got > 0, "no answer for %s", files[i].path);
        zassert_true(starts_with(response, (size_t)got, "HTTP/1.1 200"), "%s: %.40s", files[i].path,
                     response);
        zassert_true(contains(response, (size_t)got, files[i].type), "%s has no type %s",
                     files[i].path, files[i].type);
        zassert_true(contains(response, (size_t)got, "Content-Security-Policy"), "%s: no policy",
                     files[i].path);
        zassert_true(contains(response, (size_t)got, "Content-Encoding: gzip") ||
                         contains(response, (size_t)got, files[i].mark),
                     "%s is neither compressed nor the packaged text", files[i].path);
    }
}

/* The poll of a real login attempt without the custom request header answers 403 csrf_rejected,
 * and the same poll with the header answers 200: only the header differs. The login carries the
 * right Origin and is queued (202 and an attempt identifier); its password is nobody's, because the
 * image has no account. */
ZTEST(management_listener, test_06_a_poll_without_the_request_header_is_refused)
{
    static const char body[] = "{\"user\":\"admin\",\"password\":\"not the password of anyone\"}";
    char request[512];
    char path[160];

    (void)snprintf(request, sizeof request,
                   "POST /api/v1/session HTTP/1.1\r\nHost: " SERVER_NAME "\r\n"
                   "Origin: https://" SERVER_NAME "\r\nContent-Type: application/json\r\n"
                   "Content-Length: %u\r\nConnection: close\r\n\r\n%s",
                   (unsigned)(sizeof body - 1u), body);
    int got = https_exchange(request);

    zassert_true(got > 0);
    zassert_true(starts_with(response, (size_t)got, "HTTP/1.1 202"), "login: %.60s", response);

    const char *start = strstr(response, "{\"id\":\"");

    zassert_not_null(start, "no attempt identifier in: %s", response);
    start += strlen("{\"id\":\"");
    const size_t id_length = strcspn(start, "\"");

    zassert_true(id_length > 8u && id_length < sizeof attempt_id, "identifier length %u",
                 (unsigned)id_length);
    memcpy(attempt_id, start, id_length);
    attempt_id[id_length] = '\0';
    (void)snprintf(path, sizeof path, "/api/v1/session/attempt/%s", attempt_id);

    got = https_get(path, "");
    zassert_true(got > 0);
    zassert_true(starts_with(response, (size_t)got, "HTTP/1.1 403"), "poll: %.60s", response);
    zassert_true(contains(response, (size_t)got, "csrf_rejected"), "answer: %s", response);

    for (int poll = 0; poll < POLLS; poll++) {
        got = https_get(path, "X-Crux-Request: 1\r\n");
        zassert_true(got > 0);
        zassert_true(starts_with(response, (size_t)got, "HTTP/1.1 200"), "poll: %.60s", response);
        if (!contains(response, (size_t)got, "\"state\":\"pending\"")) {
            zassert_true(contains(response, (size_t)got, "\"state\":\"rejected\""),
                         "the attempt ended as: %s", response);
            return;
        }
        k_msleep(POLL_MS);
    }
    zassert_unreachable("the attempt was still pending after %d polls", POLLS);
}

/* An idle client on a kept connection, after its whole answer. */
ZTEST(management_listener, test_07_an_idle_client_is_released_by_the_inactivity_timer)
{
    expect_released("GET / HTTP/1.1\r\nHost: " SERVER_NAME "\r\n\r\n", true,
                    CONFIG_HTTP_SERVER_CLIENT_INACTIVITY_TIMEOUT * MSEC_PER_SEC);
}

ZTEST(management_listener, test_08_an_unfinished_head_is_released_by_the_header_deadline)
{
    expect_released("GET / HTTP/1.1\r\nHost: " SERVER_NAME "\r\n", false,
                    CONFIG_CRUX_WEB_HEADER_DEADLINE_MS);
}
