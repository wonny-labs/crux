/* SPDX-License-Identifier: Apache-2.0 */
/* The remote syslog output with wolfSSL, over sockets of this computer, to the servers of
 * ../server.py. It is not evidence for a board: neither its memory nor its times. */
#include "test_certificates.h"

#include <crux/syslog.h>
#include <crux/time_authority.h>

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/net/socket.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

#include <wolfssl/ssl.h>

LOG_MODULE_REGISTER(syslog_tls_test, LOG_LEVEL_INF);

#define NAME "syslog.example.com"

/* As in ../server.py. */
enum {
    SERVER_13 = 7101,
    SERVER_12,
    EXPIRED_13,
    EXPIRED_12,
    CHAIN_13,
    CHAIN_12,
    OLD_TLS,
    CLOSES_WHEN_TOLD,
    NEVER_READS_13,
    NEVER_READS_12,
    NEVER_ANSWERS,
    RSA_13,
    RSA_12,
    ENDLESS_TICKETS,
    ASKS_FOR_CERTIFICATE_13,
    ASKS_FOR_CERTIFICATE_12,
    WILDCARD,
    WEAK_RSA_13,
    WEAK_RSA_12,
    WEAK_CHAIN_13,
    WEAK_CHAIN_12,
    SHA1_13,
    SHA1_12,
    SHA1_CHAIN_13,
    SHA1_CHAIN_12,
    SHA1_RSA_13,
    SHA1_RSA_12,
    SHA1_PSS_13,
    SHA1_PSS_12,
    SHA256_PSS_13,
    SHA256_PSS_12,
    SHA1_ROOT_13,
    SHA1_ROOT_12,
    STOLEN_13,
    STOLEN_12,
    PSS_KEY_13,
    PSS_KEY_12,
    NOBODY,
};

static const crux_syslog_fingerprint_t wrong = {{1, 2, 3}};
static const crux_syslog_certificate_t root = {root_der, sizeof(root_der)};
static const crux_syslog_certificate_t other = {other_der, sizeof(other_der)};
static const crux_syslog_certificate_t rsa_root = {rsa_root_der, sizeof(rsa_root_der)};
static const crux_syslog_certificate_t weak_middle = {weak_middle_der, sizeof(weak_middle_der)};
static const crux_syslog_certificate_t sha1_middle = {sha1_middle_der, sizeof(sha1_middle_der)};
static const crux_syslog_certificate_t sha1_root = {sha1_root_der, sizeof(sha1_root_der)};

static crux_syslog_status_t status(void)
{
    crux_syslog_status_t now;
    zassert_equal(crux_syslog_get_status(&now), CRUX_OK);
    return now;
}

static void start(uint16_t port, const crux_syslog_fingerprint_t *fingerprints, size_t count,
                  const crux_syslog_certificate_t *authority, const char *name)
{
    const crux_syslog_config_t config = {
        .address = {127, 0, 0, 1},
        .port = port,
        .server_name = name,
        .fingerprints = fingerprints,
        .fingerprint_count = count,
        .authorities = authority,
        .authority_count = authority != NULL ? 1 : 0,
    };
    zassert_equal(crux_syslog_start(&config), CRUX_OK);
}

/* The result of the first attempt to connect. */
static crux_syslog_status_t result(void)
{
    crux_syslog_status_t now = status();
    for (int waited = 0; waited < 12000 && now.state == CRUX_SYSLOG_WAITING; waited += 20) {
        (void)k_msleep(20);
        now = status();
    }
    return now;
}

/* Until everything that was logged has left the device. */
static void wait_until_sent(uint32_t sent_before)
{
    crux_syslog_status_t now = status();
    for (int waited = 0; waited < 5000; waited += 10) {
        if (now.messages_sent != sent_before && !log_data_pending() && now.queued_bytes == 0u) {
            return;
        }
        (void)k_msleep(10);
        now = status();
    }
    zassert_unreachable("%u bytes wait, state %d error %d", now.queued_bytes, (int)now.state,
                        (int)now.error);
}

/* The heap that wolfSSL uses. Only the output's thread changes it once the tests run. */
static size_t used_bytes;
static size_t most_bytes;
static size_t base_bytes; /* Of the library itself. */

typedef struct {
    size_t size;
    _Alignas(max_align_t) uint8_t data[];
} counted_block_t;

static void *count_malloc(size_t size)
{
    counted_block_t *block = malloc(sizeof(*block) + size);
    if (block == NULL) {
        return NULL;
    }
    block->size = size;
    used_bytes += size;
    most_bytes = MAX(most_bytes, used_bytes);
    return block->data;
}

static void count_free(void *data)
{
    if (data != NULL) {
        counted_block_t *block = CONTAINER_OF(data, counted_block_t, data);
        used_bytes -= block->size;
        free(block);
    }
}

static void *count_realloc(void *data, size_t size)
{
    void *moved = count_malloc(size);
    if (moved != NULL && data != NULL) {
        memcpy(moved, data, MIN(CONTAINER_OF(data, counted_block_t, data)->size, size));
        count_free(data);
    }
    return moved;
}

/* The linker puts it in front of the socket's own function. While send_failure is an errno value,
 * nothing can be sent, as when Zephyr's TCP stack finds no free buffer (ENOBUFS). */
static atomic_t send_failure;
static atomic_t sends_refused;

ssize_t __real_z_impl_zsock_sendto(int sock, const void *data, size_t length, int flags,
                                   const struct sockaddr *address, socklen_t address_length);
ssize_t __wrap_z_impl_zsock_sendto(int sock, const void *data, size_t length, int flags,
                                   const struct sockaddr *address, socklen_t address_length);

ssize_t __wrap_z_impl_zsock_sendto(int sock, const void *data, size_t length, int flags,
                                   const struct sockaddr *address, socklen_t address_length)
{
    int failure = (int)atomic_get(&send_failure);
    if (failure != 0) {
        (void)atomic_inc(&sends_refused);
        errno = failure;
        return -1;
    }
    return __real_z_impl_zsock_sendto(sock, data, length, flags, address, address_length);
}

static void set_clock(int64_t seconds)
{
    const crux_realtime_t time = {.seconds = seconds};
    zassert_equal(crux_realtime_set(&time, CRUX_REALTIME_SOURCE_MANUAL, false), CRUX_OK);
}

static void *setup(void)
{
    zassert_equal(crux_realtime_init(), CRUX_OK);
    zassert_equal(wolfSSL_SetAllocators(count_malloc, count_free, count_realloc), 0);
    zassert_equal(wolfSSL_Init(), WOLFSSL_SUCCESS);
    base_bytes = used_bytes;
    return NULL;
}

static void before(void *fixture)
{
    ARG_UNUSED(fixture);
    set_clock(TEST_NOW);
}

static void after(void *fixture)
{
    ARG_UNUSED(fixture);
    (void)crux_syslog_stop();
    (void)atomic_set(&send_failure, 0);
}

static void check(crux_syslog_error_t expected)
{
    crux_syslog_status_t now = result();
    if (expected != CRUX_SYSLOG_ERROR_NONE) {
        zassert_equal(now.state, CRUX_SYSLOG_FAILED, "state %d", (int)now.state);
        zassert_equal(now.error, expected, "error %d", (int)now.error);
        zassert_equal(crux_syslog_stop(), CRUX_OK);
        return;
    }
    zassert_equal(now.state, CRUX_SYSLOG_CONNECTED, "state %d error %d", (int)now.state,
                  (int)now.error);
    /* scripts/test-syslog-tls.sh looks for it in what the servers got. */
    static unsigned number;
    LOG_INF("accepted %u", ++number);
    wait_until_sent(now.messages_sent);
    zassert_equal(crux_syslog_stop(), CRUX_OK);
}

ZTEST(syslog_tls, test_a_fingerprint_decides_alone)
{
    const crux_syslog_fingerprint_t current_and_next[] = {wrong, server_fingerprint};
    const crux_syslog_fingerprint_t both_wrong[] = {wrong, expired_fingerprint};
    start(SERVER_13, &server_fingerprint, 1, NULL, NULL);
    check(CRUX_SYSLOG_ERROR_NONE);
    start(SERVER_12, &server_fingerprint, 1, NULL, "a.name.that.is.only.sent");
    check(CRUX_SYSLOG_ERROR_NONE);
    start(SERVER_13, current_and_next, 2, NULL, NULL);
    check(CRUX_SYSLOG_ERROR_NONE);
    start(EXPIRED_13, &expired_fingerprint, 1, NULL, NULL);
    check(CRUX_SYSLOG_ERROR_NONE);
    start(EXPIRED_12, &expired_fingerprint, 1, NULL, NULL);
    check(CRUX_SYSLOG_ERROR_NONE);
    start(CHAIN_13, &chain_fingerprint, 1, NULL, NULL);
    check(CRUX_SYSLOG_ERROR_NONE);
    start(CHAIN_12, &chain_fingerprint, 1, NULL, NULL);
    check(CRUX_SYSLOG_ERROR_NONE);
    start(SERVER_13, both_wrong, 2, NULL, NAME);
    check(CRUX_SYSLOG_ERROR_CERTIFICATE);
    start(SERVER_12, both_wrong, 2, NULL, NAME);
    check(CRUX_SYSLOG_ERROR_CERTIFICATE);
    start(CHAIN_13, &server_fingerprint, 1, NULL, NAME);
    check(CRUX_SYSLOG_ERROR_CERTIFICATE);
    start(CHAIN_12, &server_fingerprint, 1, NULL, NAME);
    check(CRUX_SYSLOG_ERROR_CERTIFICATE);
}

ZTEST(syslog_tls, test_b_an_authority_needs_the_name_and_the_dates)
{
    static const uint16_t servers[] = {SERVER_13, SERVER_12, CHAIN_13, CHAIN_12};
    for (size_t index = 0; index < ARRAY_SIZE(servers); ++index) {
        start(servers[index], NULL, 0, &root, NAME);
        check(CRUX_SYSLOG_ERROR_NONE);
        start(servers[index], NULL, 0, &root, "other.example.com");
        check(CRUX_SYSLOG_ERROR_CERTIFICATE);
        start(servers[index], NULL, 0, &other, NAME);
        check(CRUX_SYSLOG_ERROR_CERTIFICATE);
    }
    start(EXPIRED_13, NULL, 0, &root, NAME);
    check(CRUX_SYSLOG_ERROR_CERTIFICATE);
    start(EXPIRED_12, NULL, 0, &root, NAME);
    check(CRUX_SYSLOG_ERROR_CERTIFICATE);
    /* The dates are compared with Crux Time, not with this computer's clock. */
    set_clock(TEST_NOW + INT64_C(31) * 86400);
    start(SERVER_13, NULL, 0, &root, NAME);
    check(CRUX_SYSLOG_ERROR_CERTIFICATE);
    set_clock(TEST_NOW - INT64_C(2) * 86400);
    start(EXPIRED_13, NULL, 0, &root, NAME);
    check(CRUX_SYSLOG_ERROR_NONE);
    static const uint8_t no_certificate[] = {0x30, 0x03, 1, 2, 3};
    const crux_syslog_certificate_t broken = {no_certificate, sizeof(no_certificate)};
    start(SERVER_13, NULL, 0, &broken, NAME);
    check(CRUX_SYSLOG_ERROR_CERTIFICATE);
}

/* wolfSSL compares a full DNS name only. So a name without a dot and an address never connect. */
ZTEST(syslog_tls, test_b_what_a_server_name_can_be)
{
    static const char *const refused[] = {"example.com", "a.syslog.example.com"};
    static const char *const no_names[] = {"127.0.0.1", "syslog", "*.example.com"};
    start(WILDCARD, NULL, 0, &root, NAME);
    check(CRUX_SYSLOG_ERROR_NONE);
    for (size_t index = 0; index < ARRAY_SIZE(refused); ++index) {
        start(WILDCARD, NULL, 0, &root, refused[index]);
        check(CRUX_SYSLOG_ERROR_CERTIFICATE);
    }
    for (size_t index = 0; index < ARRAY_SIZE(no_names); ++index) {
        start(WILDCARD, NULL, 0, &root, no_names[index]);
        check(CRUX_SYSLOG_ERROR_TLS);
    }
}

/* An authority that a fingerprint connection saw must not be trusted by the next connection. */
ZTEST(syslog_tls, test_c_a_connection_leaves_no_trust_behind)
{
    start(CHAIN_13, &chain_fingerprint, 1, NULL, NULL);
    check(CRUX_SYSLOG_ERROR_NONE);
    start(CHAIN_13, NULL, 0, &other, NAME);
    check(CRUX_SYSLOG_ERROR_CERTIFICATE);
}

ZTEST(syslog_tls, test_d_other_failures_are_told_apart)
{
    start(OLD_TLS, &server_fingerprint, 1, NULL, NULL);
    crux_syslog_error_t error = result().error;
    zassert_true(error == CRUX_SYSLOG_ERROR_TLS || error == CRUX_SYSLOG_ERROR_CLOSED, "%d",
                 (int)error);
    zassert_equal(crux_syslog_stop(), CRUX_OK);
    start(NOBODY, &server_fingerprint, 1, NULL, NULL);
    check(CRUX_SYSLOG_ERROR_NETWORK);
    int64_t begin = k_uptime_get();
    start(NEVER_ANSWERS, &server_fingerprint, 1, NULL, NULL);
    check(CRUX_SYSLOG_ERROR_TIMEOUT);
    zassert_within(k_uptime_get() - begin, 10000, 1000);
}

/* RFC 9662 section 4 and RFC 8446 section 9.1. The TLS 1.2 server has only the cipher suite
 * TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256. */
ZTEST(syslog_tls, test_e_a_server_can_have_an_rsa_certificate)
{
    static const uint16_t servers[] = {RSA_13, RSA_12};
    for (size_t index = 0; index < ARRAY_SIZE(servers); ++index) {
        start(servers[index], &rsa_fingerprint, 1, NULL, NULL);
        check(CRUX_SYSLOG_ERROR_NONE);
        start(servers[index], NULL, 0, &rsa_root, NAME);
        check(CRUX_SYSLOG_ERROR_NONE);
        start(servers[index], &wrong, 1, NULL, NULL);
        check(CRUX_SYSLOG_ERROR_CERTIFICATE);
        start(servers[index], NULL, 0, &root, NAME);
        check(CRUX_SYSLOG_ERROR_CERTIFICATE);
    }
}

/* RFC 9325 section 4.5. A right fingerprint and a right authority do not make up for a server key
 * of 2047 bits. */
ZTEST(syslog_tls, test_e_an_rsa_key_of_the_server_needs_2048_bits)
{
    static const uint16_t servers[] = {WEAK_RSA_13, WEAK_RSA_12};
    for (size_t index = 0; index < ARRAY_SIZE(servers); ++index) {
        start(servers[index], &weak_rsa_fingerprint, 1, NULL, NULL);
        check(CRUX_SYSLOG_ERROR_CERTIFICATE);
        start(servers[index], NULL, 0, &root, NAME);
        check(CRUX_SYSLOG_ERROR_CERTIFICATE);
    }
}

/* An authority with 1024 bits does not count, in the server's chain or in the configuration. A
 * fingerprint does not look at authorities. */
ZTEST(syslog_tls, test_e_an_rsa_key_of_an_authority_needs_2048_bits)
{
    static const uint16_t servers[] = {WEAK_CHAIN_13, WEAK_CHAIN_12};
    for (size_t index = 0; index < ARRAY_SIZE(servers); ++index) {
        start(servers[index], NULL, 0, &root, NAME);
        check(CRUX_SYSLOG_ERROR_CERTIFICATE);
        start(servers[index], NULL, 0, &weak_middle, NAME);
        check(CRUX_SYSLOG_ERROR_CERTIFICATE);
        start(servers[index], &weak_chain_fingerprint, 1, NULL, NULL);
        check(CRUX_SYSLOG_ERROR_NONE);
    }
}

/* RFC 4055 section 1.2: the key's own type says that it is for RSA-PSS only. */
ZTEST(syslog_tls, test_e_an_rsa_key_for_pss_only_is_refused)
{
    static const uint16_t servers[] = {PSS_KEY_13, PSS_KEY_12};
    for (size_t index = 0; index < ARRAY_SIZE(servers); ++index) {
        start(servers[index], &pss_key_fingerprint, 1, NULL, NULL);
        check(CRUX_SYSLOG_ERROR_CERTIFICATE);
        start(servers[index], NULL, 0, &root, NAME);
        check(CRUX_SYSLOG_ERROR_CERTIFICATE);
    }
}

/* RFC 9325 section 4.5, for each signature that leads to the authority: on the server's certificate
 * and on an authority between, with ECDSA, RSA and RSA-PSS. */
ZTEST(syslog_tls, test_e_a_sha1_signature_of_an_authority_is_refused)
{
    static const struct {
        uint16_t port;
        const crux_syslog_certificate_t *authority;
    } servers[] = {
        {SHA1_13, &root},         {SHA1_12, &root},         {SHA1_CHAIN_13, &root},
        {SHA1_CHAIN_12, &root},   {SHA1_RSA_13, &rsa_root}, {SHA1_RSA_12, &rsa_root},
        {SHA1_PSS_13, &rsa_root}, {SHA1_PSS_12, &rsa_root},
    };
    for (size_t index = 0; index < ARRAY_SIZE(servers); ++index) {
        start(servers[index].port, NULL, 0, servers[index].authority, NAME);
        crux_syslog_status_t now = result();
        zassert_equal(now.error, CRUX_SYSLOG_ERROR_CERTIFICATE, "port %u state %d error %d",
                      servers[index].port, (int)now.state, (int)now.error);
        zassert_equal(crux_syslog_stop(), CRUX_OK);
    }
}

/* RFC 8446 section 4.4.2.4: nobody relies on the signature of a trusted certificate itself. A
 * fingerprint relies on no signature of an authority. */
ZTEST(syslog_tls, test_e_a_sha1_signature_that_is_not_needed_is_accepted)
{
    static const struct {
        uint16_t port;
        const crux_syslog_certificate_t *authority;
    } servers[] = {{SHA1_ROOT_13, &sha1_root},
                   {SHA1_ROOT_12, &sha1_root},
                   {SHA1_CHAIN_13, &sha1_middle},
                   {SHA1_CHAIN_12, &sha1_middle}};
    for (size_t index = 0; index < ARRAY_SIZE(servers); ++index) {
        start(servers[index].port, NULL, 0, servers[index].authority, NAME);
        check(CRUX_SYSLOG_ERROR_NONE);
    }
    start(SHA1_13, &sha1_fingerprint, 1, NULL, NULL);
    check(CRUX_SYSLOG_ERROR_NONE);
    start(SHA1_CHAIN_12, &sha1_chain_fingerprint, 1, NULL, NULL);
    check(CRUX_SYSLOG_ERROR_NONE);
}

ZTEST(syslog_tls, test_e_a_sha256_signature_with_rsa_pss_is_accepted)
{
    static const uint16_t servers[] = {SHA256_PSS_13, SHA256_PSS_12};
    for (size_t index = 0; index < ARRAY_SIZE(servers); ++index) {
        start(servers[index], NULL, 0, &rsa_root, NAME);
        check(CRUX_SYSLOG_ERROR_NONE);
    }
}

/* Everybody can copy a certificate. These servers show the certificate of SERVER_13 and SERVER_12
 * and sign the handshake with another key. */
ZTEST(syslog_tls, test_e_a_certificate_without_its_key_is_refused)
{
    static const uint16_t servers[] = {STOLEN_13, STOLEN_12};
    for (size_t index = 0; index < ARRAY_SIZE(servers); ++index) {
        start(servers[index], &server_fingerprint, 1, NULL, NULL);
        check(CRUX_SYSLOG_ERROR_TLS);
        start(servers[index], NULL, 0, &root, NAME);
        check(CRUX_SYSLOG_ERROR_TLS);
    }
}

/* The server ends the connection between two messages. */
ZTEST(syslog_tls, test_f_no_message_goes_into_a_closed_connection)
{
    start(CLOSES_WHEN_TOLD, &server_fingerprint, 1, NULL, NULL);
    crux_syslog_status_t now = result();
    zassert_equal(now.state, CRUX_SYSLOG_CONNECTED);
    LOG_INF("close now");
    wait_until_sent(now.messages_sent);
    (void)k_msleep(500); /* For the server's answer. */
    LOG_INF("into the closed connection");
    for (int waited = 0; waited < 3000 && status().state == CRUX_SYSLOG_CONNECTED; waited += 10) {
        (void)k_msleep(10);
    }
    zassert_equal(status().state, CRUX_SYSLOG_FAILED);
    zassert_equal(status().error, CRUX_SYSLOG_ERROR_CLOSED);
    uint32_t sent = status().messages_sent;
    (void)k_msleep(7000);
    zassert_equal(status().state, CRUX_SYSLOG_CONNECTED);
    wait_until_sent(sent);
}

/* wolfSSL would otherwise keep the session with its keys for a resumption. */
ZTEST(syslog_tls, test_g_a_connection_leaves_nothing_in_memory)
{
    const struct {
        uint16_t port;
        crux_syslog_fingerprint_t fingerprint;
    } servers[] = {{SERVER_13, server_fingerprint}, {SERVER_12, server_fingerprint},
                   {CHAIN_13, chain_fingerprint},   {CHAIN_12, chain_fingerprint},
                   {RSA_13, rsa_fingerprint},       {RSA_12, rsa_fingerprint}};
    zassert_equal(used_bytes, base_bytes, "%zu bytes stay from the tests before",
                  used_bytes - base_bytes);
    for (size_t index = 0; index < 2u * ARRAY_SIZE(servers); ++index) {
        uint16_t port = servers[index % ARRAY_SIZE(servers)].port;
        most_bytes = 0;
        start(port, &servers[index % ARRAY_SIZE(servers)].fingerprint, 1, NULL, NULL);
        crux_syslog_status_t now = result();
        zassert_equal(now.state, CRUX_SYSLOG_CONNECTED);
        LOG_INF("memory");
        wait_until_sent(now.messages_sent);
        zassert_equal(crux_syslog_stop(), CRUX_OK);
        printk("port %u: at most %zu bytes of heap\n", port, most_bytes);
        zassert_equal(used_bytes, base_bytes, "%zu bytes stay", used_bytes - base_bytes);
    }
}

/* In TLS 1.3 the server refuses after the client has connected, so the first error can come with a
 * message. The server closes while the client still sends, and the reset can overtake its alert. */
ZTEST(syslog_tls, test_h_a_server_that_asks_for_a_certificate_fails)
{
    static const uint16_t servers[] = {ASKS_FOR_CERTIFICATE_13, ASKS_FOR_CERTIFICATE_12};
    for (size_t index = 0; index < ARRAY_SIZE(servers); ++index) {
        start(servers[index], &server_fingerprint, 1, NULL, NULL);
        for (int count = 0; count < 20 && status().state != CRUX_SYSLOG_FAILED; ++count) {
            LOG_INF("for nobody");
            (void)k_msleep(100);
        }
        zassert_equal(status().state, CRUX_SYSLOG_FAILED);
        crux_syslog_error_t error = status().error;
        zassert_true(error == CRUX_SYSLOG_ERROR_TLS || error == CRUX_SYSLOG_ERROR_CLOSED,
                     "port %u error %d", servers[index], (int)error);
        zassert_equal(crux_syslog_stop(), CRUX_OK);
    }
}

/* Data that never ends must not hold the thread longer than silence does. */
ZTEST(syslog_tls, test_i_a_server_that_sends_without_end_holds_the_thread_for_five_seconds)
{
    start(ENDLESS_TICKETS, &server_fingerprint, 1, NULL, NULL);
    zassert_equal(result().state, CRUX_SYSLOG_CONNECTED);
    LOG_INF("behind the tickets");
    uint32_t longest = 0;
    for (int waited = 0; waited < 15000 && status().state == CRUX_SYSLOG_CONNECTED; waited += 10) {
        (void)k_msleep(10);
        longest = MAX(longest, status().progress_age_ms);
    }
    zassert_true(longest < 6000u, "%u ms", longest);
    zassert_equal(status().error, CRUX_SYSLOG_ERROR_TIMEOUT, "error %d", (int)status().error);
}

static void flood(uint16_t port)
{
    static char text[301];
    memset(text, 'f', sizeof(text) - 1u);
    start(port, &server_fingerprint, 1, NULL, NULL);
    zassert_equal(result().state, CRUX_SYSLOG_CONNECTED);
    uint32_t longest = 0;
    int64_t begin = k_uptime_get();
    while (status().state == CRUX_SYSLOG_CONNECTED && k_uptime_get() - begin < 120000) {
        for (int count = 0; count < 5; ++count) {
            LOG_INF("%s", text);
        }
        (void)k_msleep(1);
        longest = MAX(longest, status().progress_age_ms);
    }
    zassert_equal(status().error, CRUX_SYSLOG_ERROR_TIMEOUT, "error %d", (int)status().error);
    zassert_within(longest, 5000, 1000, "%u ms", longest);
    int64_t stop = k_uptime_get();
    zassert_equal(crux_syslog_stop(), CRUX_OK);
    zassert_true(k_uptime_get() - stop < 1000);
}

ZTEST(syslog_tls, test_j_a_server_that_does_not_read_holds_the_thread_for_five_seconds)
{
    flood(NEVER_READS_13);
    flood(NEVER_READS_12);
}

/* No free buffer is a matter of the device: it says nothing about the server or the connection. */
ZTEST(syslog_tls, test_k_a_shortage_of_buffers_is_waited_for)
{
    static const int failures[] = {ENOBUFS, ENOMEM};
    start(SERVER_13, &server_fingerprint, 1, NULL, NULL);
    crux_syslog_status_t now = result();
    zassert_equal(now.state, CRUX_SYSLOG_CONNECTED);
    LOG_INF("before the shortage");
    wait_until_sent(now.messages_sent);
    (void)k_msleep(200); /* For a last message that has left the queue and not the device. */
    for (size_t index = 0; index < ARRAY_SIZE(failures); ++index) {
        uint32_t sent = status().messages_sent;
        (void)atomic_set(&sends_refused, 0);
        (void)atomic_set(&send_failure, failures[index]);
        LOG_INF("waits for buffers");
        (void)k_msleep(1000);
        now = status();
        zassert_equal(now.state, CRUX_SYSLOG_CONNECTED, "errno %d: state %d error %d",
                      failures[index], (int)now.state, (int)now.error);
        zassert_equal(now.messages_sent, sent);
        /* It tries again and again, and leaves the processor to others in between. */
        zassert_between_inclusive(atomic_get(&sends_refused), 3, 200);
        (void)atomic_set(&send_failure, 0);
        wait_until_sent(sent);
        zassert_equal(status().state, CRUX_SYSLOG_CONNECTED);
    }
}

ZTEST(syslog_tls, test_l_a_shortage_of_buffers_that_stays_is_told)
{
    start(SERVER_13, &server_fingerprint, 1, NULL, NULL);
    zassert_equal(result().state, CRUX_SYSLOG_CONNECTED);
    (void)atomic_set(&send_failure, ENOBUFS);
    LOG_INF("never sent");
    int64_t begin = k_uptime_get();
    while (status().state == CRUX_SYSLOG_CONNECTED && k_uptime_get() - begin < 15000) {
        (void)k_msleep(10);
    }
    check(CRUX_SYSLOG_ERROR_RESOURCES);
    zassert_within(k_uptime_get() - begin, 5000, 1000);
    begin = k_uptime_get();
    start(SERVER_13, &server_fingerprint, 1, NULL, NULL);
    check(CRUX_SYSLOG_ERROR_RESOURCES);
    zassert_within(k_uptime_get() - begin, 10000, 1000);
}

ZTEST_SUITE(syslog_tls, NULL, setup, before, after, NULL);
