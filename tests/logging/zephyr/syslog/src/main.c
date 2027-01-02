/* SPDX-License-Identifier: Apache-2.0 */
/* The remote syslog output on Zephyr: its backend, thread and public functions, over a transport
 * that the suite implements. What is sent and when is covered on the Host (tests/logging/syslog).
 * The suite sees no network. */
#include "syslog_transport.h"

#include <crux/logging.h>
#include <crux/logging_zephyr.h>
#include <crux/syslog.h>
#include <crux/time_authority.h>

#include <stdlib.h>
#include <string.h>
#include <zephyr/irq_offload.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/logging/log_internal.h>
#include <zephyr/ztest.h>

LOG_MODULE_REGISTER(syslog_test, LOG_LEVEL_DBG);
/* The longest tag, so that the longest source reaches the server whole. */
CRUX_LOG_SOURCE_DEFINE(abcdefghijklmnopqrstuvwx);

#define PATIENCE_MS 5000u

/* The server. */
static char received[32768];
static size_t received_length;
static K_MUTEX_DEFINE(received_lock);
static atomic_t opens, closes, calls_after_panic;
static atomic_t panicked;
static atomic_t open_error, send_error; /* crux_syslog_error_t */
static atomic_t hold;                   /* The next call waits for the release. */
static K_SEM_DEFINE(reached, 0, 1);
static K_SEM_DEFINE(release, 0, 1);

static void enter(void)
{
    if (atomic_get(&panicked) != 0) {
        (void)atomic_inc(&calls_after_panic);
    }
    if (atomic_cas(&hold, 1, 0)) {
        k_sem_give(&reached);
        (void)k_sem_take(&release, K_FOREVER);
    }
}

crux_syslog_error_t crux_syslog_transport_open(const crux_syslog_target_t *target, uint8_t host[4])
{
    static const uint8_t own[4] = {192, 0, 2, 17};
    ARG_UNUSED(target);
    enter();
    (void)atomic_inc(&opens);
    memcpy(host, own, sizeof(own));
    return (crux_syslog_error_t)atomic_get(&open_error);
}

crux_syslog_error_t crux_syslog_transport_send(const void *data, size_t length)
{
    enter();
    if (atomic_get(&send_error) != 0) {
        return (crux_syslog_error_t)atomic_get(&send_error);
    }
    (void)k_mutex_lock(&received_lock, K_FOREVER);
    if (received_length + length < sizeof(received)) {
        memcpy(&received[received_length], data, length);
        received_length += length;
        received[received_length] = '\0';
    }
    (void)k_mutex_unlock(&received_lock);
    return CRUX_SYSLOG_ERROR_NONE;
}

void crux_syslog_transport_close(void)
{
    enter();
    (void)atomic_inc(&closes);
}

static bool has(const char *part)
{
    (void)k_mutex_lock(&received_lock, K_FOREVER);
    bool found = strstr(received, part) != NULL;
    (void)k_mutex_unlock(&received_lock);
    return found;
}

static bool comes(const char *part)
{
    for (uint32_t waited = 0; waited < PATIENCE_MS; waited += 10u) {
        if (has(part)) {
            return true;
        }
        (void)k_msleep(10);
    }
    return false;
}

static unsigned count_of(const char *part)
{
    unsigned count = 0;
    (void)k_mutex_lock(&received_lock, K_FOREVER);
    for (const char *at = received; (at = strstr(at, part)) != NULL; ++at) {
        ++count;
    }
    (void)k_mutex_unlock(&received_lock);
    return count;
}

/* The sequenceId of the first message with this text, or 0. */
static unsigned long number_of(const char *text)
{
    static const char name[] = "sequenceId=\"";
    unsigned long number = 0;
    (void)k_mutex_lock(&received_lock, K_FOREVER);
    const char *found = strstr(received, text);
    for (const char *at = received; found != NULL && (at = strstr(at, name)) != NULL && at < found;
         ++at) {
        number = strtoul(at + sizeof(name) - 1u, NULL, 10);
    }
    (void)k_mutex_unlock(&received_lock);
    return number;
}

static crux_syslog_status_t status(void)
{
    crux_syslog_status_t now;
    zassert_equal(crux_syslog_get_status(&now), CRUX_OK);
    return now;
}

static bool reaches(crux_syslog_state_t state)
{
    for (uint32_t waited = 0; waited < PATIENCE_MS; waited += 10u) {
        if (status().state == state) {
            return true;
        }
        (void)k_msleep(10);
    }
    return false;
}

static const crux_syslog_fingerprint_t fingerprint = {{1, 2, 3}};
static const crux_syslog_config_t config = {.address = {198, 51, 100, 5},
                                            .port = CRUX_SYSLOG_DEFAULT_PORT,
                                            .fingerprints = &fingerprint,
                                            .fingerprint_count = 1};

static void start(void)
{
    zassert_equal(crux_syslog_start(&config), CRUX_OK);
    zassert_true(reaches(CRUX_SYSLOG_CONNECTED));
}

static void before(void *fixture)
{
    ARG_UNUSED(fixture);
    (void)crux_syslog_stop();
    atomic_set(&open_error, 0);
    atomic_set(&send_error, 0);
    atomic_set(&hold, 0);
    zassert_equal(crux_syslog_set_level(CRUX_LOG_INFO), CRUX_OK);
    crux_syslog_set_security_events(true);
}

static int log_early(void)
{
    LOG_INF("from before the start");
    return 0;
}
SYS_INIT(log_early, APPLICATION, 0);

ZTEST(syslog, test_a_messages_from_before_the_start_are_sent)
{
    (void)k_msleep(3000);
    zassert_equal(status().state, CRUX_SYSLOG_OFF);
    zassert_equal(atomic_get(&opens), 0, "a connection without a start");
    zassert_true(status().queued_bytes > 0u);
    start();
    zassert_true(comes("from before the start"));
    zassert_true(has(" 192.0.2.17 syslog_test - - [timeQuality tzKnown=\"1\" isSynced=\"0\"]"
                     "[meta sequenceId=\"1\" "));
    zassert_true(comes("connected"), "the output's own message");
    zassert_equal(status().error, CRUX_SYSLOG_ERROR_NONE);
    zassert_equal(status().queued_bytes, 0u);
    zassert_true(status().messages_sent >= 2u);
}

ZTEST(syslog, test_b_a_message_has_its_level_and_source)
{
    start();
    LOG_ERR("b error");
    LOG_WRN("b warning %d", 5);
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "network", "b native"), CRUX_OK);
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "abcdefghijklmnopqrstuvwx", "b declared"), CRUX_OK);
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "my-tag", "b undeclared"), CRUX_OK);
    LOG_RAW("b raw\n");
    zassert_true(comes("b raw"));
    zassert_true(has("<131>1 - 192.0.2.17 syslog_test - - "));
    zassert_true(has("<132>1 - 192.0.2.17 syslog_test - - "));
    zassert_true(has("] b warning 5"));
    zassert_true(has("<134>1 - 192.0.2.17 crux.network - - "));
    zassert_true(has("<134>1 - 192.0.2.17 app.abcdefghijklmnopqrstuvwx - - "));
    zassert_true(has("] b declared"));
    zassert_true(has("<134>1 - 192.0.2.17 app.other - - "));
    zassert_true(has("] my-tag: b undeclared"));
    zassert_true(has("<134>1 - 192.0.2.17 printk - - "));
}

ZTEST(syslog, test_c_the_level_and_the_security_choice_are_for_this_output)
{
    start();
    zassert_equal(crux_log_set_level(CRUX_LOG_DEBUG), CRUX_OK);
    LOG_DBG("c hidden");
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "crux.security", "c event one"), CRUX_OK);
    LOG_INF("c first end");
    zassert_true(comes("c first end"));
    zassert_false(has("c hidden"));
    zassert_true(has("c event one"));
    zassert_true(has("<86>1 - 192.0.2.17 crux.security - - "));
    zassert_equal(crux_syslog_set_level(CRUX_LOG_DEBUG), CRUX_OK);
    crux_syslog_set_security_events(false);
    LOG_DBG("c shown");
    zassert_equal(crux_log_write(CRUX_LOG_ERROR, "crux.security", "c event two"), CRUX_OK);
    LOG_INF("c second end");
    zassert_true(comes("c second end"));
    zassert_true(has("c shown"));
    zassert_false(has("c event two"));
    zassert_equal(crux_syslog_set_level((crux_log_level_t)9), CRUX_ERR_INVALID_ARGUMENT);
}

/* A server that hangs costs messages, and nobody but the output waits for it. */
ZTEST(syslog, test_d_a_server_that_hangs_does_not_stop_the_log)
{
    start();
    LOG_INF("d ready");
    zassert_true(comes("d ready"));
    uint32_t dropped = status().messages_dropped;
    atomic_set(&hold, 1);
    LOG_INF("d held");
    zassert_ok(k_sem_take(&reached, K_MSEC(PATIENCE_MS)));
    int64_t begin = k_uptime_get();
    for (int index = 0; index < 100; ++index) {
        LOG_INF("d line %d of a flood that does not fit the queue", index);
        if (index % 10 == 9) {
            (void)k_msleep(5); /* Zephyr's own buffer is small too. */
        }
    }
    zassert_true(k_uptime_get() - begin < 1000, "logging waited for the server");
    (void)k_msleep(2000);
    crux_syslog_status_t held = status();
    zassert_true(held.messages_dropped > dropped);
    zassert_true(held.progress_age_ms >= 2000u, "a hang must show");
    zassert_equal(held.state, CRUX_SYSLOG_CONNECTED);
    k_sem_give(&release);
    LOG_INF("d after");
    zassert_true(comes("d after"));
    zassert_true(has("log messages dropped ---"));
    zassert_true(has("d held") && has("d line 0 of"));
    zassert_true(status().progress_age_ms < 1000u);
}

ZTEST(syslog, test_e_a_failure_is_logged_once_and_the_message_is_sent_later)
{
    start();
    LOG_INF("e ready");
    zassert_true(comes("e ready"));
    unsigned failures = count_of("no connection err=6");
    int32_t opened = (int32_t)atomic_get(&opens);
    atomic_set(&open_error, CRUX_SYSLOG_ERROR_CLOSED);
    atomic_set(&send_error, CRUX_SYSLOG_ERROR_CLOSED);
    LOG_INF("e kept");
    zassert_true(reaches(CRUX_SYSLOG_FAILED));
    zassert_equal(status().error, CRUX_SYSLOG_ERROR_CLOSED);
    (void)k_msleep(60000);
    int32_t attempts = (int32_t)atomic_get(&opens) - opened;
    zassert_true(attempts >= 2 && attempts <= 4, "%d attempts in a minute", attempts);
    atomic_set(&open_error, 0);
    atomic_set(&send_error, 0);
    (void)k_msleep(100000);
    zassert_equal(status().state, CRUX_SYSLOG_CONNECTED);
    zassert_equal(count_of("e kept"), 1u);
    zassert_equal(count_of("no connection err=6"), failures + 1u, "one line for each change");
}

static K_THREAD_STACK_DEFINE(helper_stack, 2048);
static struct k_thread helper;
static atomic_t helper_done;

static void stop_output(void *first, void *second, void *third)
{
    ARG_UNUSED(first);
    ARG_UNUSED(second);
    ARG_UNUSED(third);
    (void)crux_syslog_stop();
    atomic_set(&helper_done, 1);
}

ZTEST(syslog, test_f_stop_waits_for_the_step_and_keeps_the_rest)
{
    start();
    LOG_INF("f ready");
    zassert_true(comes("f ready"));
    atomic_set(&hold, 1);
    LOG_INF("f held");
    zassert_ok(k_sem_take(&reached, K_MSEC(PATIENCE_MS)));
    LOG_INF("f waits");
    atomic_set(&helper_done, 0);
    (void)k_thread_create(&helper, helper_stack, K_THREAD_STACK_SIZEOF(helper_stack), stop_output,
                          NULL, NULL, NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
    (void)k_msleep(500);
    zassert_equal(atomic_get(&helper_done), 0, "a stop inside a network call");
    int32_t closed = (int32_t)atomic_get(&closes);
    k_sem_give(&release);
    zassert_ok(k_thread_join(&helper, K_MSEC(1000)));
    zassert_equal(status().state, CRUX_SYSLOG_OFF);
    zassert_equal(atomic_get(&closes), closed + 1);
    (void)k_msleep(1000);
    zassert_true(has("f held"));
    zassert_false(has("f waits"));
    start();
    zassert_true(comes("f waits"));
}

ZTEST(syslog, test_g_the_time_of_the_message_is_added)
{
    const crux_realtime_t time = {.seconds = INT64_C(1766532000)};
    start();
    zassert_equal(crux_realtime_init(), CRUX_OK);
    zassert_equal(crux_realtime_set(&time, CRUX_REALTIME_SOURCE_MANUAL, false), CRUX_OK);
    LOG_INF("g timed");
    zassert_true(comes("g timed"));
    zassert_true(has("<134>1 2025-12-23T23:20:0"));
}

static crux_status_t from_interrupt[2];

static void call_from_interrupt(const void *unused)
{
    ARG_UNUSED(unused);
    from_interrupt[0] = crux_syslog_start(&config);
    from_interrupt[1] = crux_syslog_stop();
}

ZTEST(syslog, test_h_wrong_calls_are_refused)
{
    crux_syslog_config_t wrong = config;
    wrong.fingerprint_count = 0;
    zassert_equal(crux_syslog_start(&wrong), CRUX_ERR_INVALID_ARGUMENT);
    zassert_equal(crux_syslog_start(NULL), CRUX_ERR_INVALID_ARGUMENT);
    zassert_equal(crux_syslog_get_status(NULL), CRUX_ERR_INVALID_ARGUMENT);
    zassert_equal(status().state, CRUX_SYSLOG_OFF);
    irq_offload(call_from_interrupt, NULL);
    zassert_equal(from_interrupt[0], CRUX_ERR_NOT_SUPPORTED);
    zassert_equal(from_interrupt[1], CRUX_ERR_NOT_SUPPORTED);
    start();
    zassert_equal(crux_syslog_start(&config), CRUX_ERR_INVALID_STATE);
    zassert_equal(crux_syslog_stop(), CRUX_OK);
    zassert_equal(crux_syslog_stop(), CRUX_OK);
}

/* Zephyr drops messages before any backend sees them, and reports their number with a later
 * message. */
ZTEST(syslog, test_i_what_zephyr_dropped_leaves_a_gap_of_the_right_size)
{
    unsigned long logged = 0;
    start();
    LOG_INF("i ready");
    zassert_true(comes("i ready"));
    LOG_INF("i base");
    for (; logged < 300u; ++logged) {
        LOG_INF("i line %lu of a flood without a pause", logged);
    }
    zassert_true(z_log_dropped_pending(), "the flood fitted Zephyr's buffer");
    for (; z_log_dropped_pending() && logged < 1000u; ++logged) {
        (void)k_msleep(5000);
        LOG_INF("i later");
    }
    (void)k_msleep(1000);
    LOG_INF("i last");
    zassert_true(comes("i last"));
    zassert_equal(number_of("i last") - number_of("i base"), logged + 1u, "%lu to %lu, %lu logged",
                  number_of("i base"), number_of("i last"), logged);
}

/* Last, because a panic is for good. It comes while the thread is inside a network call. */
ZTEST(syslog, test_z_after_a_panic_no_network_call_begins)
{
    start();
    LOG_INF("z ready");
    zassert_true(comes("z ready"));
    atomic_set(&hold, 1);
    LOG_INF("z held");
    zassert_ok(k_sem_take(&reached, K_MSEC(PATIENCE_MS)));
    log_panic();
    atomic_set(&panicked, 1);
    LOG_ERR("z after");
    zassert_equal(status().state, CRUX_SYSLOG_OFF);
    k_sem_give(&release);
    (void)k_msleep(2000);
    zassert_equal(atomic_get(&calls_after_panic), 0);
    zassert_false(has("z after"));
    zassert_equal(crux_syslog_start(&config), CRUX_ERR_NOT_READY);
    zassert_equal(crux_syslog_stop(), CRUX_OK);
}

ZTEST_SUITE(syslog, NULL, NULL, before, NULL, NULL);
