/* SPDX-License-Identifier: Apache-2.0 */

/* The listener of web management in the base composition, built as a product builds it: the
 * framework comes from the Zephyr module of this repository and the Kconfig symbol
 * CONFIG_CRUX_CONTROLLER_FRAMEWORK, the test calls the start function of <controller/framework.h>,
 * and the CMake file of this scenario names no source or include directory of this repository. A
 * TLS client of this test, in the same process, connects to the listener over Zephyr's loopback
 * interface and verifies the server with the certificate that the framework registered.
 *
 * One image runs the cases in order (ztest runs them in alphanumerical order), because the start
 * function runs once per program. The cases are those of the listener that no other scenario of
 * tests/framework shows: the generated certificate is in Zephyr's credential store with its key and
 * is the one the server presents, plain HTTP on the TLS port gets no HTTP answer, each file of the
 * packaged page is served with its type and the content policy, and the poll of a login attempt
 * without the custom request header is refused as a cross-site request.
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

#include <controller/framework.h>
#include <zephyr/device.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>
#include <zephyr/ztest.h>

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))

/* The trust anchor of the client: the framework's certificate, added as a CA under another tag. */
#define CLIENT_CA_TAG 2
/* A name in the framework's certificate, so that the hostname check passes. */
#define SERVER_NAME "crux-controller"
/* The listener opens on Zephyr's own thread, so the first connects can be refused. */
#define CONNECT_ATTEMPTS 40
#define CONNECT_RETRY_MS 100
#define READ_WAIT_MS 3000
#define POLLS 50
#define POLL_MS 100

#define RESPONSE_CAPACITY 8192u

static char log_text[16384];
static size_t log_length;
static uint8_t trust_anchor[4096];
static char response[RESPONSE_CAPACITY];
static char attempt_id[80];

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

/* A TLS 1.3 socket that requires the peer to present a certificate that chains to the trust anchor
 * and names SERVER_NAME, connected to the listener. The connect of a TLS socket runs the handshake.
 * Returns the socket, or -1 when no attempt connected. */
static int connect_verified(void)
{
    const struct net_sockaddr_in address = loopback_address();
    sec_tag_t tags[] = {CLIENT_CA_TAG};
    const int required = ZSOCK_TLS_PEER_VERIFY_REQUIRED;

    for (int attempt = 0; attempt < CONNECT_ATTEMPTS; attempt++) {
        const int sock = zsock_socket(NET_AF_INET, NET_SOCK_STREAM, NET_IPPROTO_TLS_1_3);

        zassert_true(sock >= 0, "no socket (errno %d)", errno);
        zassert_equal(
            zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_SEC_TAG_LIST, tags, sizeof tags), 0);
        zassert_equal(zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_PEER_VERIFY, &required,
                                       sizeof required),
                      0);
        zassert_equal(zsock_setsockopt(sock, ZSOCK_SOL_TLS, ZSOCK_TLS_HOSTNAME, SERVER_NAME,
                                       sizeof SERVER_NAME),
                      0);
        if (zsock_connect(sock, (const struct net_sockaddr *)&address, sizeof address) == 0) {
            return sock;
        }
        (void)zsock_close(sock);
        k_msleep(CONNECT_RETRY_MS);
    }
    return -1;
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

/* The server answers a verified request for the page: the positive control of the cases below. */
static void the_server_answers(void)
{
    const int got = https_get("/", "");

    zassert_true(got > 0, "no verified TLS connection to the listener; log: %s", drain_log());
    zassert_true(starts_with(response, (size_t)got, "HTTP/1.1 200"), "answered: %.60s", response);
}

ZTEST_SUITE(management_listener, NULL, NULL, NULL, NULL, NULL);

ZTEST(management_listener, test_01_the_framework_starts_the_listener)
{
    zassert_true(device_is_ready(LOG_UART));
    zassert_equal(controller_framework_start(NULL), CONTROLLER_FRAMEWORK_OK);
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

/* Plain HTTP bytes on the TLS port get no HTTP answer, and the next TLS client is served. */
ZTEST(management_listener, test_03_plain_http_is_not_answered)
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
ZTEST(management_listener, test_04_the_page_files_are_served_with_type_and_policy)
{
    static const struct {
        const char *path;
        const char *type;
        const char *mark;
    } files[] = {
        {"/", "text/html", "Crux controller management"},
        {"/index.html", "text/html", "Crux controller management"},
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
ZTEST(management_listener, test_05_a_poll_without_the_request_header_is_refused)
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
