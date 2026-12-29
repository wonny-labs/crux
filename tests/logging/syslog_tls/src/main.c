/* SPDX-License-Identifier: Apache-2.0 */
/* The remote syslog output with wolfSSL, over sockets of this computer, to the servers of
 * ../server.py. It is not evidence for a board: neither its memory nor its times. */
#include "test_certificates.h"

#include <crux/syslog.h>
#include <crux/time_authority.h>

#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/ztest.h>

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
    CLOSES_FIRST,
    NEVER_READS_13,
    NEVER_READS_12,
    NEVER_ANSWERS,
    NOBODY,
};

static const crux_syslog_fingerprint_t wrong = {{1, 2, 3}};
static const crux_syslog_certificate_t root = {root_der, sizeof(root_der)};
static const crux_syslog_certificate_t other = {other_der, sizeof(other_der)};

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

static void set_clock(int64_t seconds)
{
    const crux_realtime_t time = {.seconds = seconds};
    zassert_equal(crux_realtime_set(&time, CRUX_REALTIME_SOURCE_MANUAL, false), CRUX_OK);
}

static void *setup(void)
{
    zassert_equal(crux_realtime_init(), CRUX_OK);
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
    (void)k_msleep(200);
    zassert_equal(status().queued_bytes, 0u);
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

/* The server ends the connection between two messages. */
ZTEST(syslog_tls, test_e_no_message_goes_into_a_closed_connection)
{
    start(CLOSES_FIRST, &server_fingerprint, 1, NULL, NULL);
    zassert_equal(result().state, CRUX_SYSLOG_CONNECTED);
    (void)k_msleep(500);
    LOG_INF("into the closed connection");
    (void)k_msleep(500);
    zassert_equal(status().state, CRUX_SYSLOG_FAILED);
    zassert_equal(status().error, CRUX_SYSLOG_ERROR_CLOSED);
    (void)k_msleep(7000);
    zassert_equal(status().state, CRUX_SYSLOG_CONNECTED);
    zassert_equal(status().queued_bytes, 0u);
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

ZTEST(syslog_tls, test_f_a_server_that_does_not_read_holds_the_thread_for_five_seconds)
{
    flood(NEVER_READS_13);
    flood(NEVER_READS_12);
}

ZTEST_SUITE(syslog_tls, NULL, setup, before, after, NULL);
