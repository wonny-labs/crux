/* SPDX-License-Identifier: Apache-2.0 */
/* The drain's sink: each line reaches it after the log, whatever the log said, and before the line
 * is counted; a refusal is counted and stops nothing; the sink is released after each pass and when
 * the drain stops. */
#include "event_test.h"

#define MAX_SEEN 64u

typedef struct {
    unsigned writes;
    unsigned closes;
    bool answer;
    bool closed_last; /* Whether the last call was a close. */
    char lines[MAX_SEEN][CRUX_SECURITY_EVENT_LINE_MAX + 1u];
    size_t lengths[MAX_SEEN];
    /* What the sink saw of the rest at its first write. */
    size_t log_lines_at_write;
    uint32_t delivered_at_write;
    uint32_t log_errors_at_write;
} recorder_t;

static recorder_t seen;

static bool record_write(void *context, const char *line, size_t length)
{
    recorder_t *recorder = context;
    if (recorder->writes == 0u) {
        crux_security_event_stats_t stats = event_test_stats();
        recorder->log_lines_at_write = event_test_line_count();
        recorder->delivered_at_write = stats.delivered;
        recorder->log_errors_at_write = stats.log_errors;
    }
    if (recorder->writes < MAX_SEEN && length <= CRUX_SECURITY_EVENT_LINE_MAX) {
        memcpy(recorder->lines[recorder->writes], line, length);
        recorder->lines[recorder->writes][length] = '\0';
        recorder->lengths[recorder->writes] = length;
    }
    recorder->writes += 1u;
    recorder->closed_last = false;
    return recorder->answer;
}

static void record_close(void *context)
{
    recorder_t *recorder = context;
    recorder->closes += 1u;
    recorder->closed_last = true;
}

static const crux_security_event_sink_t recording_sink = {record_write, record_close, &seen};

static void boot_with_sink(void)
{
    event_test_boot();
    memset(&seen, 0, sizeof(seen));
    seen.answer = true;
    CHECK(crux_security_event_set_sink(&recording_sink) == CRUX_OK);
}

static void set_sink_refuses_what_it_cannot_call(void)
{
    event_test_boot();
    const crux_security_event_sink_t no_write = {NULL, record_close, &seen};
    CHECK(crux_security_event_set_sink(NULL) == CRUX_ERR_INVALID_ARGUMENT);
    CHECK(crux_security_event_set_sink(&no_write) == CRUX_ERR_INVALID_ARGUMENT);
    /* Nothing was set, so a line reaches the log only. */
    memset(&seen, 0, sizeof(seen));
    event_test_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, CRUX_SECURITY_EVENT_DENIED,
                    "operator", NULL);
    CHECK(event_test_drain_all() == 1u);
    CHECK(seen.writes == 0u);
}

static void set_sink_after_the_start_is_refused(void)
{
    boot_with_sink();
    event_test_clock_real(true);
    CHECK(crux_security_event_start() == CRUX_OK);
    const crux_security_event_sink_t other = {record_write, NULL, &seen};
    CHECK(crux_security_event_set_sink(&other) == CRUX_ERR_INVALID_STATE);
    CHECK(crux_security_event_test_stop_drain() == CRUX_OK);
}

/* Criterion 2: the line in the sink is the log line, and the log still has it. */
static void each_line_reaches_the_log_and_then_the_sink(void)
{
    boot_with_sink();
    event_test_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, CRUX_SECURITY_EVENT_DENIED,
                    "operator", "config.save");
    event_test_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_OK, CRUX_SECURITY_EVENT_OK, "operator",
                    NULL);
    CHECK(event_test_drain_all() == 2u);
    CHECK(event_test_line_count() == 2u);
    CHECK(seen.writes == 2u);
    for (size_t index = 0; index < 2u && index < event_test_line_count(); ++index) {
        CHECK(strcmp(seen.lines[index], event_test_line(index)->text) == 0);
        CHECK(seen.lengths[index] == strlen(event_test_line(index)->text));
    }
    /* After the log write, before the line is counted. */
    CHECK(seen.log_lines_at_write == 1u);
    CHECK(seen.delivered_at_write == 0u);
    crux_security_event_stats_t stats = event_test_stats();
    CHECK(stats.delivered == 2u);
    CHECK(stats.sink_errors == 0u);
}

/* Criterion 6 at the core: a log error does not keep the line from the sink. */
static void a_log_error_still_reaches_the_sink(void)
{
    boot_with_sink();
    event_test_log_status(CRUX_ERR_IO);
    event_test_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, CRUX_SECURITY_EVENT_DENIED,
                    "operator", NULL);
    CHECK(event_test_drain_all() == 1u);
    CHECK(seen.writes == 1u);
    CHECK(seen.log_errors_at_write == 0u);
    crux_security_event_stats_t stats = event_test_stats();
    CHECK(stats.log_errors == 1u);
    CHECK(stats.delivered == 0u);
}

/* Criterion 6: a sink that fails is counted, the log line is written, the emitter is not told, and
 * the next line that the sink keeps is kept. */
static void a_sink_failure_is_counted_and_passes(void)
{
    boot_with_sink();
    seen.answer = false;
    event_test_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, CRUX_SECURITY_EVENT_DENIED,
                    "operator", NULL);
    event_test_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, CRUX_SECURITY_EVENT_DENIED,
                    "operator", NULL);
    CHECK(event_test_drain_all() == 2u);
    crux_security_event_stats_t stats = event_test_stats();
    CHECK(stats.sink_errors == 2u);
    CHECK(stats.delivered == 2u);
    CHECK(stats.dropped == 0u);
    CHECK(event_test_line_count() == 2u);
    seen.answer = true;
    event_test_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_OK, CRUX_SECURITY_EVENT_OK, "operator",
                    NULL);
    CHECK(event_test_drain_all() == 1u);
    stats = event_test_stats();
    CHECK(stats.sink_errors == 2u);
    CHECK(stats.delivered == 3u);
    CHECK(seen.writes == 3u);
}

static void a_loss_report_reaches_the_sink(void)
{
    boot_with_sink();
    event_test_hold_ring_lock();
    event_test_emit_routine();
    event_test_release_ring_lock();
    CHECK(crux_security_event_test_drain_step() == 1u);
    CHECK(seen.writes == 1u);
    CHECK(strncmp(seen.lines[0], "evt=event.lost seq=1 ", 21) == 0);
    CHECK(strcmp(seen.lines[0], event_test_last_line()) == 0);
}

/* The sink is released at the end of each pass that gave it a line, and only then. */
static void the_sink_is_released_after_each_pass(void)
{
    boot_with_sink();
    CHECK(crux_security_event_test_drain_step() == 0u);
    CHECK(seen.closes == 0u);
    event_test_emit_change();
    event_test_emit_change();
    CHECK(crux_security_event_test_drain_step() == 2u);
    CHECK(seen.writes == 2u);
    CHECK(seen.closes == 1u);
    CHECK(seen.closed_last);
    CHECK(crux_security_event_test_drain_step() == 0u);
    CHECK(seen.closes == 1u);
}

static void a_sink_with_no_close_is_called(void)
{
    event_test_boot();
    memset(&seen, 0, sizeof(seen));
    seen.answer = true;
    const crux_security_event_sink_t no_close = {record_write, NULL, &seen};
    CHECK(crux_security_event_set_sink(&no_close) == CRUX_OK);
    event_test_emit_change();
    CHECK(event_test_drain_all() == 1u);
    CHECK(seen.writes == 1u);
    CHECK(seen.closes == 0u);
}

/* Criterion 9: when the drain stops, the sink holds nothing. */
static void the_drain_stop_releases_the_sink(void)
{
    boot_with_sink();
    event_test_clock_real(true);
    CHECK(crux_security_event_start() == CRUX_OK);
    event_test_emit_change();
    event_test_emit_change();
    for (unsigned wait = 0; wait < 5000u && event_test_stats().delivered < 2u; ++wait) {
        (void)crux_thread_sleep_for(crux_duration_from_ms(1));
    }
    CHECK(crux_security_event_test_stop_drain() == CRUX_OK);
    CHECK(seen.writes == 2u);
    CHECK(seen.closes >= 1u);
    CHECK(seen.closed_last);
}

/* Criterion 1: with no sink, nothing new is counted. */
static void no_sink_counts_nothing_new(void)
{
    event_test_boot();
    event_test_emit_change();
    CHECK(event_test_drain_all() == 1u);
    crux_security_event_stats_t stats = event_test_stats();
    CHECK(stats.delivered == 1u);
    CHECK(stats.sink_errors == 0u);
}

/* A reset of the component forgets the sink, as it forgets the rest. */
static void a_reset_forgets_the_sink(void)
{
    boot_with_sink();
    event_test_boot();
    event_test_emit_change();
    CHECK(event_test_drain_all() == 1u);
    CHECK(seen.writes == 0u);
}

int main(void)
{
    set_sink_refuses_what_it_cannot_call();
    set_sink_after_the_start_is_refused();
    each_line_reaches_the_log_and_then_the_sink();
    a_log_error_still_reaches_the_sink();
    a_sink_failure_is_counted_and_passes();
    a_loss_report_reaches_the_sink();
    the_sink_is_released_after_each_pass();
    a_sink_with_no_close_is_called();
    the_drain_stop_releases_the_sink();
    no_sink_counts_nothing_new();
    a_reset_forgets_the_sink();
    return event_test_finish("Security event sink");
}
