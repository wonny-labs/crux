/* SPDX-License-Identifier: Apache-2.0 */

/* Time synchronisation in the base composition, built as a product builds it: the framework comes
 * from the Zephyr module of this repository and the Kconfig symbol
 * CONFIG_CRUX_FRAMEWORK, the test calls the start function of <crux/framework.h>,
 * and the CMake file of this scenario names no source or include directory of this repository. The
 * framework's own time synchronisation thread polls the SNTP server through Zephyr's SNTP library,
 * over the loopback interface, and sets the Crux Time realtime clock. A UDP responder of this test
 * answers on port 123 of 127.0.0.1 with a real SNTP packet. The test reads the Crux Time snapshot
 * and the log, and never sets a clock.
 *
 * One image runs the cases in order (ztest runs them in alphanumerical order), because the start
 * function runs once per program and Crux Time keeps its state. Everything from the first answer on
 * is one case (test_05) of seven steps: with CONFIG_ZTEST, Zephyr's lib/os/clock.c registers a
 * ztest rule that resets the realtime clock offset to 0 after every case, so a case boundary after
 * the clock is set would put the native clock back at 1970, and Crux Time would then read a value
 * outside its range and drop the time. Before the first answer nothing is set, and the cases stay
 * apart. The responder answers one poll of
 * the framework at a time, in the order of `script` below: a kiss-o'-death, a late answer and two
 * answers outside the supported range while the clock is not set, then the first answer, an answer
 * close to the clock, a correction, a step that is too large, the re-synchronisation after it, and
 * silence until the clock goes stale. The limits are test values of prj.conf (a 16 s interval, a
 * 600 ms timeout and a 60 s stale age), not the defaults of the image.
 *
 * What this scenario cannot show: a real server, a real network path or a board, and a failed
 * native write, because the simulator's clock accepts every value in range. */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <crux/app.h>
#include <crux/framework_test.h>
#include <crux/status.h>
#include <crux/time.h>
#include <zephyr/device.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/net/socket.h>
#include <zephyr/ztest.h>

#include "../../../../framework/src/device_state.h"
#include "../../../../framework/src/framework_status.h"

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))

#define NTP_PACKET_BYTES 48
#define NTP_OFFSET_1970 INT64_C(2208988800) /* seconds from 1900-01-01 to 1970-01-01 */
#define NTP_FRACTION_HALF 0x80000000u       /* 0.5 s in units of 2^-32 s */

/* 2030-01-01T00:00:00Z */
#define T0 INT64_C(1893456000)
#define NS_PER_SECOND INT64_C(1000000000)

/* A request that comes more than this long after the previous request starts a new poll of the
 * framework. The library resends within one poll (100, 200, 400 ms and so on, up to the timeout and
 * one more round); polls are the interval (16 s) apart. */
#define NEW_POLL_GAP_MS 5000
/* How often the test reads the log while it waits, and the longest it waits for one line: more than
 * the interval, or more than the stale age with margin for the stale case. */
#define WAIT_STEP_MS 50
#define WAIT_POLL_MS (40 * 1000)
#define WAIT_STALE_MS (120 * 1000)

typedef enum {
    ANSWER_FIXED,         /* the time in `seconds` and `fraction` */
    ANSWER_FROM_CLOCK,    /* the Crux Time clock now plus `offset_ms` */
    ANSWER_KISS_OF_DEATH, /* stratum 0 */
    ANSWER_NONE,          /* no answer: the poll times out */
} answer_kind_t;

typedef struct {
    answer_kind_t kind;
    int64_t seconds;
    uint32_t fraction;
    int64_t offset_ms;
    uint32_t delay_ms; /* before the answer is sent */
} answer_t;

/* One entry for each poll of the framework, in order; polls after the last entry get no answer. */
static const answer_t script[] = {
    {.kind = ANSWER_KISS_OF_DEATH, .seconds = T0},
    /* Sent after 3 s, when the library has given up (600 ms and at most one more round). */
    {.kind = ANSWER_FIXED, .seconds = T0, .delay_ms = 3000},
    {.kind = ANSWER_FIXED, .seconds = INT64_C(946684799)},  /* 1999-12-31T23:59:59Z */
    {.kind = ANSWER_FIXED, .seconds = INT64_C(4102444800)}, /* 2100-01-01T00:00:00Z */
    {.kind = ANSWER_FIXED, .seconds = T0, .fraction = NTP_FRACTION_HALF},
    {.kind = ANSWER_FROM_CLOCK, .offset_ms = 50},
    {.kind = ANSWER_FROM_CLOCK, .offset_ms = 500},
    {.kind = ANSWER_FROM_CLOCK, .offset_ms = 3600 * 1000},
    {.kind = ANSWER_FROM_CLOCK, .offset_ms = 3600 * 1000},
};

static struct k_thread responder_thread;
K_THREAD_STACK_DEFINE(responder_stack, 4096);
static int responder_socket = -1;
/* Written by the responder thread, read by the test. */
static atomic_t polls_seen;
static atomic_t late_answer_sent;
static int64_t last_answer_seconds;
/* For each entry of the script: the answer in nanoseconds since 1970, the clock when the answer was
 * made (ANSWER_FROM_CLOCK only), the uptime when it was sent and when the poll's first request
 * came, and the requests of that poll (the first and the resent ones). */
static int64_t answer_ns[ARRAY_SIZE(script)];
static int64_t clock_at_answer_ns[ARRAY_SIZE(script)];
static int64_t answer_sent_ms[ARRAY_SIZE(script)];
static int64_t first_request_ms[ARRAY_SIZE(script)];
static atomic_t requests[ARRAY_SIZE(script)];

static char log_text[65536];
static size_t log_length;

static void put32(uint8_t *at, uint32_t value)
{
    at[0] = (uint8_t)(value >> 24);
    at[1] = (uint8_t)(value >> 16);
    at[2] = (uint8_t)(value >> 8);
    at[3] = (uint8_t)value;
}

static crux_realtime_snapshot_t snapshot(void)
{
    crux_realtime_snapshot_t now = {0};

    zassert_equal(CRUX_OK, crux_realtime_get_snapshot(&now));
    return now;
}

/* A server packet: version 3, mode 4, stratum 2 (0 for a kiss-o'-death), the originate time copied
 * from the request's transmit time, and the chosen time as receive and transmit time. */
static void build_reply(uint8_t *reply, const uint8_t *request, const answer_t *answer,
                        size_t entry)
{
    int64_t seconds = answer->seconds;
    uint32_t fraction = answer->fraction;
    /* The nanoseconds that the fraction stands for, as the library converts it. */
    int64_t ns =
        seconds * NS_PER_SECOND + (int64_t)(((uint64_t)fraction * (uint64_t)NS_PER_SECOND) >> 32);

    if (answer->kind == ANSWER_FROM_CLOCK) {
        crux_realtime_snapshot_t now = {0};

        (void)crux_realtime_get_snapshot(&now);
        clock_at_answer_ns[entry] =
            now.timestamp.seconds * NS_PER_SECOND + (int64_t)now.timestamp.nanoseconds;
        ns = clock_at_answer_ns[entry] + answer->offset_ms * INT64_C(1000000);
        seconds = ns / NS_PER_SECOND;
        fraction = (uint32_t)(((uint64_t)(ns % NS_PER_SECOND) << 32) / (uint64_t)NS_PER_SECOND);
    }
    answer_ns[entry] = ns;
    last_answer_seconds = seconds;

    const uint32_t ntp_seconds = (uint32_t)(seconds + NTP_OFFSET_1970);

    memset(reply, 0, NTP_PACKET_BYTES);
    reply[0] = (0u << 6) | (3u << 3) | 4u;
    reply[1] = answer->kind == ANSWER_KISS_OF_DEATH ? 0u : 2u;
    memcpy(reply + 24, request + 40, 8);
    put32(reply + 32, ntp_seconds);
    put32(reply + 36, fraction);
    put32(reply + 40, ntp_seconds);
    put32(reply + 44, fraction);
}

/* Answers the first request of each poll as the script says, and none of the resent requests of
 * the same poll, so that one poll uses one entry whatever the library resends. */
static void responder_entry(void *a, void *b, void *c)
{
    ARG_UNUSED(a);
    ARG_UNUSED(b);
    ARG_UNUSED(c);
    int64_t last_request = 0;
    bool any_request = false;

    for (;;) {
        struct zsock_pollfd wait = {.fd = responder_socket, .events = ZSOCK_POLLIN};
        uint8_t request[NTP_PACKET_BYTES];
        struct net_sockaddr_in from;
        net_socklen_t from_length = sizeof from;

        if (zsock_poll(&wait, 1, 20) <= 0) {
            continue;
        }
        const ssize_t got = zsock_recvfrom(responder_socket, request, sizeof request, 0,
                                           (struct net_sockaddr *)&from, &from_length);
        const int64_t now = k_uptime_get();
        const bool new_poll = !any_request || now - last_request > NEW_POLL_GAP_MS;

        any_request = true;
        last_request = now;
        if (got != NTP_PACKET_BYTES) {
            continue;
        }
        if (!new_poll) {
            const atomic_val_t current = atomic_get(&polls_seen) - 1;

            if (current >= 0 && current < (atomic_val_t)ARRAY_SIZE(script)) {
                (void)atomic_inc(&requests[current]);
            }
            continue;
        }
        const atomic_val_t entry = atomic_inc(&polls_seen);

        if (entry >= (atomic_val_t)ARRAY_SIZE(script) || script[entry].kind == ANSWER_NONE) {
            continue;
        }
        const answer_t *answer = &script[entry];
        uint8_t reply[NTP_PACKET_BYTES];

        first_request_ms[entry] = now;
        (void)atomic_inc(&requests[entry]);
        k_msleep((int32_t)answer->delay_ms);
        build_reply(reply, request, answer, (size_t)entry);
        answer_sent_ms[entry] = k_uptime_get();
        (void)zsock_sendto(responder_socket, reply, sizeof reply, 0, (struct net_sockaddr *)&from,
                           from_length);
        if (answer->delay_ms > 0u) {
            atomic_set(&late_answer_sent, 1);
        }
    }
}

static void start_responder(void)
{
    struct net_sockaddr_in address = {
        .sin_family = NET_AF_INET,
        .sin_port = net_htons(123),
    };

    zassert_equal(zsock_inet_pton(NET_AF_INET, "127.0.0.1", &address.sin_addr), 1);
    responder_socket = zsock_socket(NET_AF_INET, NET_SOCK_DGRAM, NET_IPPROTO_UDP);
    zassert_true(responder_socket >= 0);
    zassert_equal(zsock_bind(responder_socket, (struct net_sockaddr *)&address, sizeof address), 0);
    (void)k_thread_create(&responder_thread, responder_stack,
                          K_THREAD_STACK_SIZEOF(responder_stack), responder_entry, NULL, NULL, NULL,
                          5, 0, K_NO_WAIT);
}

/* Everything that Crux Logging wrote since the last call, appended to what was read before. */
static const char *drain_log(void)
{
    log_flush();
    log_length += uart_emul_get_tx_data(LOG_UART, (uint8_t *)log_text + log_length,
                                        sizeof log_text - 1u - log_length);
    log_text[log_length] = '\0';
    return log_text;
}

static unsigned int occurrences(const char *text, const char *needle)
{
    unsigned int count = 0;

    for (const char *at = strstr(text, needle); at != NULL; at = strstr(at + 1, needle)) {
        count++;
    }
    return count;
}

/* Wait until the log holds the line at least `count` times, up to `limit_ms` of simulated time. */
static const char *wait_for(const char *line, unsigned int count, int32_t limit_ms)
{
    const char *log = drain_log();

    for (int32_t waited = 0; occurrences(log, line) < count && waited < limit_ms;
         waited += WAIT_STEP_MS) {
        k_msleep(WAIT_STEP_MS);
        log = drain_log();
    }
    zassert_true(occurrences(log, line) >= count, "\"%s\" not %u times in: %s", line, count, log);
    return log;
}

/* What the status service shows as device.health.time. */
static void expect_health(const char *expected)
{
    char health[32];

    crux_framework_status_health(SERVICE_TIME, health, sizeof health);
    zassert_str_equal(expected, health);
}

static int64_t total_ns(crux_realtime_t time)
{
    return time.seconds * NS_PER_SECOND + (int64_t)time.nanoseconds;
}

/* The clock now, less a reference instant carried forward by the uptime that passed since the
 * entry's answer was sent: near 0 when the clock runs from that instant. The clock is read in a
 * poll, not when the framework set it, so the comparison carries the reference forward instead of
 * reading at once as the old direct call could. The uptime has millisecond steps. */
static int64_t clock_less(int64_t reference_ns, size_t entry)
{
    const crux_realtime_snapshot_t now = snapshot();
    const int64_t elapsed_ns = (k_uptime_get() - answer_sent_ms[entry]) * INT64_C(1000000);

    return total_ns(now.timestamp) - (reference_ns + elapsed_ns);
}

#define MS(value) (INT64_C(value) * INT64_C(1000000))
/* The entries of the script that the cases below read. */
#define ENTRY_LATE 1u
#define ENTRY_FIRST 4u
#define ENTRY_SMALL 5u
#define ENTRY_MEDIUM 6u

ZTEST_SUITE(time_sync, NULL, NULL, NULL, NULL, NULL);

/* The framework starts its time synchronisation with the options of this image. */
ZTEST(time_sync, test_01_the_framework_starts_time_synchronisation)
{
    zassert_true(device_is_ready(LOG_UART));
    start_responder();
    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    const char *log = drain_log();

    zassert_not_null(strstr(log, "phase time synchronisation ok"), "%s", log);
    zassert_not_null(strstr(log, "time sync started server=127.0.0.1 interval=16 s timeout=600 ms "
                                 "stale=60 s threshold=100 ms max_step=1000 ms"),
                     "%s", log);
    expect_health("degraded");
}

/* A kiss-o'-death sets nothing: the clock stays unset and the reason is reported. */
ZTEST(time_sync, test_02_a_kiss_of_death_never_sets_the_clock)
{
    const char *log = wait_for("sync action=no-action reason=kiss-of-death", 1, WAIT_POLL_MS);
    const crux_realtime_snapshot_t now = snapshot();

    zassert_false(now.is_valid);
    zassert_false(now.is_synchronized);
    zassert_equal(CRUX_REALTIME_SOURCE_NONE, now.last_source);
    zassert_is_null(strstr(log, "apply-set"), "a set was reported in: %s", log);
}

/* An answer that arrives after the timeout sets nothing: the library has closed its socket by then.
 */
ZTEST(time_sync, test_03_an_answer_after_the_timeout_never_sets_the_clock)
{
    static const char line[] = "sync action=no-action reason=timeout";
    const char *log = drain_log();

    /* Read the log in steps of 10 ms, so that the time from the poll's first request to the
     * decision is known within that step plus the log thread's delay. */
    for (int32_t waited = 0; occurrences(log, line) == 0u && waited < WAIT_POLL_MS; waited += 10) {
        k_msleep(10);
        log = drain_log();
    }
    zassert_equal(1u, occurrences(log, line), "%s", log);
    const int64_t took = k_uptime_get() - first_request_ms[ENTRY_LATE];

    /* The library waits about the timeout (600 ms) and at most one more round (up to 1600 ms). */
    zassert_true(took >= 500 && took < 1900, "the query took about %lld ms", (long long)took);

    for (int waited = 0; !atomic_get(&late_answer_sent) && waited < 5000; waited += WAIT_STEP_MS) {
        k_msleep(WAIT_STEP_MS);
    }
    zassert_true(atomic_get(&late_answer_sent), "the responder sent no late answer");
    k_msleep(500);
    const crux_realtime_snapshot_t now = snapshot();

    zassert_false(now.is_valid);
    zassert_false(now.is_synchronized);
    log = drain_log();
    zassert_is_null(strstr(log, "apply-set"), "a set was reported in: %s", log);
}

/* An answer before 2000-01-01 and one at 2100-01-01 are both refused, and neither sets the clock.
 */
ZTEST(time_sync, test_04_an_answer_outside_the_supported_range_never_sets_the_clock)
{
    const char *log = wait_for("sync action=refuse-range reason=out-of-range", 2, 2 * WAIT_POLL_MS);
    const crux_realtime_snapshot_t now = snapshot();

    zassert_false(now.is_valid);
    zassert_false(now.is_synchronized);
    zassert_equal(CRUX_REALTIME_SOURCE_NONE, now.last_source);
    zassert_is_null(strstr(log, "apply-set"), "a set was reported in: %s", log);
}

/* The first answer sets the clock, marks it synchronised and names the source as external. */
static void step_05_the_first_answer_sets_the_clock_synchronised_from_an_external_source(void)
{
    const char *log = wait_for("sync action=apply-set reason=first-sync", 1, WAIT_POLL_MS);
    const crux_realtime_snapshot_t now = snapshot();

    zassert_true(now.is_valid);
    zassert_true(now.is_synchronized);
    zassert_equal(CRUX_REALTIME_SOURCE_EXTERNAL, now.last_source);
    zassert_equal(answer_ns[ENTRY_FIRST], T0 * NS_PER_SECOND + MS(500));
    const int64_t off = clock_less(answer_ns[ENTRY_FIRST], ENTRY_FIRST);

    zassert_true(off > -MS(100) && off < MS(100), "the clock is %lld ns from the answer",
                 (long long)off);
    zassert_equal(1u, occurrences(log, "action=apply-set"), "%s", log);
    zassert_equal(1, atomic_get(&requests[ENTRY_FIRST]), "the library sent more than one request");
    expect_health("healthy");
}

/* An answer about 50 ms from a synchronised clock is left alone, and the clock stays synchronised.
 */
static void step_06_a_small_difference_is_left_alone(void)
{
    const char *log = wait_for("sync action=no-action reason=within-threshold", 1, WAIT_POLL_MS);

    zassert_true(snapshot().is_synchronized);
    zassert_equal(1u, occurrences(log, "action=apply-set"), "the small answer was set: %s", log);
    /* Left alone: the clock only moved on by the time that passed, not by the 50 ms. */
    const int64_t moved = clock_less(clock_at_answer_ns[ENTRY_SMALL], ENTRY_SMALL);

    zassert_true(moved > -MS(40) && moved < MS(40), "the clock moved %lld ns beyond the time",
                 (long long)moved);
}

/* An answer about 500 ms from a synchronised clock is set as a correction. */
static void step_07_a_medium_difference_is_corrected(void)
{
    const char *log = wait_for("sync action=apply-set reason=correction", 1, WAIT_POLL_MS);
    const crux_realtime_snapshot_t now = snapshot();

    zassert_true(now.is_synchronized);
    zassert_equal(CRUX_REALTIME_SOURCE_EXTERNAL, now.last_source);
    zassert_equal(2u, occurrences(log, "action=apply-set"), "%s", log);
    /* Corrected: the clock runs from the answer, about 500 ms past the clock it replaced. */
    const int64_t off = clock_less(answer_ns[ENTRY_MEDIUM], ENTRY_MEDIUM);
    const int64_t moved = clock_less(clock_at_answer_ns[ENTRY_MEDIUM], ENTRY_MEDIUM);

    zassert_true(off > -MS(100) && off < MS(100), "the clock is %lld ns from the answer",
                 (long long)off);
    zassert_true(moved > MS(400), "the clock moved only %lld ns", (long long)moved);
}

/* An answer an hour away from a synchronised clock is refused: the clock keeps its time, stays
 * valid and loses its synchronisation. */
static void step_08_a_large_step_is_refused_and_synchronisation_is_lost(void)
{
    wait_for("sync action=refuse-step reason=step-too-large", 1, WAIT_POLL_MS);
    const crux_realtime_snapshot_t now = snapshot();

    zassert_true(now.is_valid, "a refused step must not invalidate the time");
    zassert_false(now.is_synchronized, "a refused step must mark synchronisation lost");
    zassert_equal(CRUX_REALTIME_SOURCE_EXTERNAL, now.last_source);
    zassert_true(now.timestamp.seconds < last_answer_seconds - 3000,
                 "the clock moved to %lld, the answer was %lld", (long long)now.timestamp.seconds,
                 (long long)last_answer_seconds);
    expect_health("degraded");
}

/* The next in-range answer after the refused step sets the clock again, whatever it says. */
static void step_09_the_next_answer_synchronises_again(void)
{
    const char *log = wait_for("sync action=apply-set reason=resync", 1, WAIT_POLL_MS);
    const crux_realtime_snapshot_t now = snapshot();

    zassert_true(now.is_valid);
    zassert_true(now.is_synchronized);
    zassert_true(now.timestamp.seconds >= last_answer_seconds &&
                     now.timestamp.seconds < last_answer_seconds + 5,
                 "the clock reads %lld, the answer was %lld", (long long)now.timestamp.seconds,
                 (long long)last_answer_seconds);
    zassert_equal(1u, occurrences(log, "sync action=refuse-step reason=step-too-large"), "%s", log);
    zassert_equal(3u, occurrences(log, "action=apply-set"), "%s", log);
    expect_health("healthy");
}

/* A thread that makes no progress gives one warning, and the device goes on: its health is degraded
 * until the progress returns, and nothing resets (specification section 4.3). The limit of this
 * image is 6200 ms, and the wait covers more than one pass after it. */
static void step_10_a_hang_of_the_thread_gives_an_alarm_and_no_reset(void)
{
    static const char alarm[] = "no progress service=time age=";
    static const char recovered[] = "progress again service=time after=";

    zassert_equal(0u, occurrences(drain_log(), alarm));
    zassert_ok(crux_framework_inject(CRUX_FRAMEWORK_FAULT_THREAD_STALL, "time"));
    wait_for(alarm, 1, 10 * 1000);
    expect_health("degraded");
    k_msleep(10 * 1000);
    zassert_equal(1u, occurrences(drain_log(), alarm), "%s", log_text);
    zassert_equal(0u, occurrences(log_text, recovered), "%s", log_text);
    zassert_equal(0u, occurrences(log_text, "fault latched"), "%s", log_text);

    zassert_ok(crux_framework_inject(CRUX_FRAMEWORK_FAULT_NONE, NULL));
    wait_for(recovered, 1, 5 * 1000);
    expect_health("healthy");
}

/* A clock that no answer confirms for longer than the stale age is marked not synchronised, once,
 * and stays valid; the timeout after that clears nothing more. */
static void step_11_a_synchronised_clock_goes_stale_once_when_no_answer_confirms_it(void)
{
    const char *log = wait_for("sync action=mark-stale reason=timeout", 1, WAIT_STALE_MS);
    const unsigned int timeouts = occurrences(log, "sync action=no-action reason=timeout");
    crux_realtime_snapshot_t now = snapshot();

    zassert_true(now.is_valid, "going stale must not invalidate the time");
    zassert_false(now.is_synchronized);
    zassert_equal(CRUX_REALTIME_SOURCE_EXTERNAL, now.last_source);

    log = wait_for("sync action=no-action reason=timeout", timeouts + 1u, WAIT_POLL_MS);
    now = snapshot();
    zassert_true(now.is_valid);
    zassert_false(now.is_synchronized);
    zassert_equal(1u, occurrences(log, "sync action=mark-stale"), "%s", log);
    zassert_true(atomic_get(&polls_seen) > (atomic_val_t)ARRAY_SIZE(script),
                 "the stale polls were not past the script");
    expect_health("degraded");
}

/* From the first answer to the stale clock in one case, so that Zephyr's ztest rule does not reset
 * the realtime clock between the steps (see the comment at the top of this file). A failed check
 * ends the case and skips the steps after it. */
ZTEST(time_sync, test_05_from_the_first_answer_to_a_stale_clock)
{
    step_05_the_first_answer_sets_the_clock_synchronised_from_an_external_source();
    step_06_a_small_difference_is_left_alone();
    step_07_a_medium_difference_is_corrected();
    step_08_a_large_step_is_refused_and_synchronisation_is_lost();
    step_09_the_next_answer_synchronises_again();
    step_10_a_hang_of_the_thread_gives_an_alarm_and_no_reset();
    step_11_a_synchronised_clock_goes_stale_once_when_no_answer_confirms_it();
}
