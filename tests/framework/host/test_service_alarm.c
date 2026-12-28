/* SPDX-License-Identifier: Apache-2.0 */

/* The alarm for a service whose hang is reported and does not reset the device (service_alarm.h).
 * Plain C, no Crux or Zephyr include. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "service_alarm.h"

static int failures;
static int checks;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

#define LIMIT_MS 5000u

static bool is_named(const service_alarm_report_t *report, const char *name)
{
    return report->name != NULL && strcmp(report->name, name) == 0;
}

/* One check that reports nothing. */
static bool quiet(service_alarm_t alarm, uint64_t now_ms)
{
    service_alarm_report_t report;

    return !crux_framework_alarm_check(alarm, now_ms, &report);
}

static void test_a_service_that_is_not_watched_never_alarms(void)
{
    CHECK(quiet(SERVICE_ALARM_TIME, 0u));
    CHECK(quiet(SERVICE_ALARM_TIME, 1000000u));
    CHECK(!crux_framework_alarm_late(SERVICE_ALARM_TIME));
}

/* The age counts from the first check after the start, whatever the uptime is by then. */
static void test_a_late_start_does_not_alarm(void)
{
    crux_framework_alarm_start(SERVICE_ALARM_TIME, LIMIT_MS);
    CHECK(quiet(SERVICE_ALARM_TIME, 900000u));
    CHECK(quiet(SERVICE_ALARM_TIME, 900000u + LIMIT_MS));
    CHECK(!crux_framework_alarm_late(SERVICE_ALARM_TIME));
    crux_framework_alarm_stop(SERVICE_ALARM_TIME);
}

static void test_a_hang_is_reported_once_and_so_is_its_end(void)
{
    service_alarm_report_t report = {0};

    crux_framework_alarm_start(SERVICE_ALARM_TIME, LIMIT_MS);
    CHECK(quiet(SERVICE_ALARM_TIME, 1000u));
    crux_framework_alarm_progress(SERVICE_ALARM_TIME);
    CHECK(quiet(SERVICE_ALARM_TIME, 4000u));
    CHECK(quiet(SERVICE_ALARM_TIME, 4000u + LIMIT_MS));

    CHECK(crux_framework_alarm_check(SERVICE_ALARM_TIME, 4001u + LIMIT_MS, &report));
    CHECK(report.late && report.age_ms == LIMIT_MS + 1u && is_named(&report, "time"));
    CHECK(crux_framework_alarm_late(SERVICE_ALARM_TIME));
    CHECK(quiet(SERVICE_ALARM_TIME, 60000u));
    CHECK(crux_framework_alarm_late(SERVICE_ALARM_TIME));

    crux_framework_alarm_progress(SERVICE_ALARM_TIME);
    CHECK(crux_framework_alarm_check(SERVICE_ALARM_TIME, 64000u, &report));
    CHECK(!report.late && report.age_ms == 60000u && is_named(&report, "time"));
    CHECK(!crux_framework_alarm_late(SERVICE_ALARM_TIME));
    CHECK(quiet(SERVICE_ALARM_TIME, 64000u + LIMIT_MS));

    /* A second hang is a new event. */
    CHECK(crux_framework_alarm_check(SERVICE_ALARM_TIME, 64001u + LIMIT_MS, &report));
    CHECK(report.late);
    crux_framework_alarm_stop(SERVICE_ALARM_TIME);
}

/* A stop ends the alarm in silence, at once, and a new start counts from its own first check. */
static void test_a_stop_ends_the_alarm(void)
{
    service_alarm_report_t report;

    crux_framework_alarm_start(SERVICE_ALARM_SSH, LIMIT_MS);
    CHECK(quiet(SERVICE_ALARM_SSH, 0u));
    CHECK(crux_framework_alarm_check(SERVICE_ALARM_SSH, 10000u, &report));
    crux_framework_alarm_stop(SERVICE_ALARM_SSH);
    CHECK(!crux_framework_alarm_late(SERVICE_ALARM_SSH));
    CHECK(quiet(SERVICE_ALARM_SSH, 20000u));
    crux_framework_alarm_start(SERVICE_ALARM_SSH, LIMIT_MS);
    CHECK(quiet(SERVICE_ALARM_SSH, 90000u));
    CHECK(quiet(SERVICE_ALARM_SSH, 90000u + LIMIT_MS));

    /* Also when no check ran between the stop and the start. */
    CHECK(crux_framework_alarm_check(SERVICE_ALARM_SSH, 90001u + LIMIT_MS, &report));
    crux_framework_alarm_stop(SERVICE_ALARM_SSH);
    crux_framework_alarm_start(SERVICE_ALARM_SSH, LIMIT_MS);
    CHECK(quiet(SERVICE_ALARM_SSH, 200000u));
    CHECK(!crux_framework_alarm_late(SERVICE_ALARM_SSH));
    crux_framework_alarm_stop(SERVICE_ALARM_SSH);
}

/* A start without a stop, while the alarm is raised: the new start is not late. */
static void test_a_new_start_is_not_late(void)
{
    service_alarm_report_t report;

    crux_framework_alarm_start(SERVICE_ALARM_SSH, LIMIT_MS);
    CHECK(quiet(SERVICE_ALARM_SSH, 0u));
    CHECK(crux_framework_alarm_check(SERVICE_ALARM_SSH, 10000u, &report));
    crux_framework_alarm_start(SERVICE_ALARM_SSH, LIMIT_MS);
    CHECK(!crux_framework_alarm_late(SERVICE_ALARM_SSH));
    CHECK(quiet(SERVICE_ALARM_SSH, 20000u));
    CHECK(quiet(SERVICE_ALARM_SSH, 20000u + LIMIT_MS));
    CHECK(!crux_framework_alarm_late(SERVICE_ALARM_SSH));
    crux_framework_alarm_stop(SERVICE_ALARM_SSH);
}

static void test_an_excuse_prevents_an_alarm_and_ends_none(void)
{
    service_alarm_report_t report = {0};

    crux_framework_alarm_start(SERVICE_ALARM_SSH, LIMIT_MS);
    CHECK(quiet(SERVICE_ALARM_SSH, 0u));
    crux_framework_alarm_excuse(SERVICE_ALARM_SSH);
    CHECK(quiet(SERVICE_ALARM_SSH, 4000u));
    CHECK(quiet(SERVICE_ALARM_SSH, 4000u + LIMIT_MS));
    CHECK(crux_framework_alarm_check(SERVICE_ALARM_SSH, 4001u + LIMIT_MS, &report));
    crux_framework_alarm_excuse(SERVICE_ALARM_SSH);
    CHECK(quiet(SERVICE_ALARM_SSH, 20000u));
    CHECK(crux_framework_alarm_late(SERVICE_ALARM_SSH));
    crux_framework_alarm_progress(SERVICE_ALARM_SSH);
    CHECK(crux_framework_alarm_check(SERVICE_ALARM_SSH, 21000u, &report));
    /* The age counts from the last progress or accepted excuse. */
    CHECK(!report.late && report.age_ms == 17000u);
    crux_framework_alarm_stop(SERVICE_ALARM_SSH);
}

static void test_the_progress_of_one_service_does_not_hide_another(void)
{
    service_alarm_report_t report = {0};

    crux_framework_alarm_start(SERVICE_ALARM_TIME, LIMIT_MS);
    crux_framework_alarm_start(SERVICE_ALARM_SSH, 2u * LIMIT_MS);
    CHECK(quiet(SERVICE_ALARM_TIME, 0u));
    CHECK(quiet(SERVICE_ALARM_SSH, 0u));
    crux_framework_alarm_progress(SERVICE_ALARM_TIME);
    CHECK(quiet(SERVICE_ALARM_TIME, 2u * LIMIT_MS + 1u));
    CHECK(crux_framework_alarm_check(SERVICE_ALARM_SSH, 2u * LIMIT_MS + 1u, &report));
    CHECK(is_named(&report, "ssh"));
    CHECK(!crux_framework_alarm_late(SERVICE_ALARM_TIME));
    crux_framework_alarm_stop(SERVICE_ALARM_TIME);
    crux_framework_alarm_stop(SERVICE_ALARM_SSH);
}

/* The report-only channels of the application have an entry each. The application's contract holds
 * their names, so a report has none. */
static void test_each_channel_has_an_alarm_of_its_own(void)
{
    const service_alarm_t first = SERVICE_ALARM_CHANNEL;
    const service_alarm_t last = (service_alarm_t)(SERVICE_ALARM_COUNT - 1);
    service_alarm_report_t report = {.name = "not written"};

    CHECK((int)last - (int)first + 1 == (int)SERVICE_ALARM_CHANNELS);
    crux_framework_alarm_start(first, LIMIT_MS);
    crux_framework_alarm_start(last, LIMIT_MS);
    CHECK(quiet(first, 0u));
    CHECK(quiet(last, 0u));
    crux_framework_alarm_progress(first);
    CHECK(quiet(first, LIMIT_MS + 1u));
    CHECK(crux_framework_alarm_check(last, LIMIT_MS + 1u, &report));
    CHECK(report.late && report.name == NULL);
    CHECK(crux_framework_alarm_late(last) && !crux_framework_alarm_late(first));
    crux_framework_alarm_stop(first);
    crux_framework_alarm_stop(last);
}

static void test_an_unknown_service_is_refused(void)
{
    const service_alarm_t unknown = SERVICE_ALARM_COUNT;

    crux_framework_alarm_start(unknown, LIMIT_MS);
    crux_framework_alarm_progress(unknown);
    crux_framework_alarm_excuse(unknown);
    CHECK(quiet(unknown, 100000u));
    CHECK(!crux_framework_alarm_late(unknown));
    crux_framework_alarm_stop(unknown);
}

int main(void)
{
    test_a_service_that_is_not_watched_never_alarms();
    test_a_late_start_does_not_alarm();
    test_a_hang_is_reported_once_and_so_is_its_end();
    test_a_stop_ends_the_alarm();
    test_a_new_start_is_not_late();
    test_an_excuse_prevents_an_alarm_and_ends_none();
    test_the_progress_of_one_service_does_not_hide_another();
    test_each_channel_has_an_alarm_of_its_own();
    test_an_unknown_service_is_refused();
    printf("service alarm: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
