/* SPDX-License-Identifier: Apache-2.0 */

/* The reset after an alarm that lasts (alarm_reset.h), over the real alarm of service_alarm.c: when
 * a reset is due, what holds it back, and which start may not reset the device again so soon. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/logging.h>
#include <crux/status.h>

#include "alarm_reset.h"
#include "boot_record.h"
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

#define LIMIT_MS 60000u
#define DELAY_MS ((uint64_t)600000u)
#define RAISED_MS                                                                                  \
    ((uint64_t)LIMIT_MS + 1u) /* the check that raises the alarm of a silent service */

static struct {
    uint64_t now_ms;
    bool app_stopped;
    const char *refusal; /* what the device's own checks answer */
    int asked;
    int resets;
    char name[BOOT_NAME_SIZE]; /* what the reset would record */
    int lines;
    char line[CRUX_LOG_TEXT_MAX];
} device;

crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    CHECK(level == CRUX_LOG_WARN);
    CHECK(strlen(tag) <= CRUX_LOG_TAG_MAX && strlen(text) <= CRUX_LOG_TEXT_MAX);
    device.lines++;
    (void)snprintf(device.line, sizeof device.line, "%s", text);
    return CRUX_OK;
}

static uint64_t uptime_ms(void)
{
    return device.now_ms;
}

/* As the reboot thread does it: the rules of this module, then those of the device. */
static const char *reset(void)
{
    const char *held = crux_framework_alarm_reset_hold(device.now_ms, device.app_stopped);

    device.asked++;
    if (held == NULL) {
        held = device.refusal;
    }
    if (held == NULL) {
        crux_framework_alarm_reset_begin();
        device.resets++;
        (void)snprintf(device.name, sizeof device.name, "%s", crux_framework_alarm_reset_name());
        held = "The reset did not happen";
    }
    return held;
}

static const alarm_reset_port_t port = {uptime_ms, reset};

/* One pass of the supervisor and then one of the reboot thread. */
static void pass_at(uint64_t now_ms)
{
    device.now_ms = now_ms;
    for (int alarm = 0; alarm < SERVICE_ALARM_COUNT; alarm++) {
        service_alarm_report_t report;

        (void)crux_framework_alarm_check((service_alarm_t)alarm, now_ms, &report);
    }
    crux_framework_alarm_reset_watch(now_ms);
    crux_framework_alarm_reset_pass(&port);
}

/* A boot whose services are silent from the start on. */
static void boot(bool after_own_reset)
{
    memset(&device, 0, sizeof device);
    crux_framework_alarm_stop(SERVICE_ALARM_TIME);
    crux_framework_alarm_stop(SERVICE_ALARM_SSH);
    crux_framework_alarm_reset_init(DELAY_MS, after_own_reset);
    crux_framework_alarm_start(SERVICE_ALARM_SSH, LIMIT_MS);
    pass_at(0u);
    pass_at(RAISED_MS);
    CHECK(crux_framework_alarm_late(SERVICE_ALARM_SSH));
}

static void test_an_alarm_resets_only_after_it_has_lasted(void)
{
    boot(false);
    pass_at(RAISED_MS + DELAY_MS - 1u);
    CHECK(device.asked == 0 && device.lines == 0);
    pass_at(RAISED_MS + DELAY_MS);
    CHECK(device.resets == 1);
    CHECK(strcmp(device.name, "alarm ssh") == 0);
}

static void test_progress_starts_the_time_again(void)
{
    boot(false);
    crux_framework_alarm_progress(SERVICE_ALARM_SSH);
    pass_at(RAISED_MS + DELAY_MS - 1u);
    pass_at(RAISED_MS + DELAY_MS);
    CHECK(device.asked == 0);
    /* Silent again: a new alarm with its own time. */
    const uint64_t raised_ms = RAISED_MS + DELAY_MS + LIMIT_MS;

    pass_at(raised_ms);
    CHECK(crux_framework_alarm_late(SERVICE_ALARM_SSH));
    pass_at(raised_ms + DELAY_MS - 1u);
    CHECK(device.asked == 0);
    pass_at(raised_ms + DELAY_MS);
    CHECK(device.resets == 1);
}

static void test_a_stopped_service_resets_nothing(void)
{
    boot(false);
    crux_framework_alarm_stop(SERVICE_ALARM_SSH);
    pass_at(RAISED_MS + 2u * DELAY_MS);
    CHECK(device.asked == 0);
}

static void test_the_reset_names_the_time_service(void)
{
    boot(false);
    crux_framework_alarm_stop(SERVICE_ALARM_SSH);
    crux_framework_alarm_start(SERVICE_ALARM_TIME, LIMIT_MS);
    pass_at(100000u);
    pass_at(100000u + RAISED_MS);
    pass_at(100000u + RAISED_MS + DELAY_MS);
    CHECK(device.resets == 1);
    CHECK(strcmp(device.name, "alarm time") == 0);
}

/* What holds the reset back is asked again, not at every pass, and said once. */
static void test_a_refused_reset_is_tried_again_and_said_once(void)
{
    const uint64_t due_ms = RAISED_MS + DELAY_MS;

    boot(false);
    device.refusal = "an update is running";
    pass_at(due_ms);
    CHECK(device.asked == 1 && device.lines == 1);
    CHECK(strcmp(device.line, "alarm ssh: the reset waits: an update is running") == 0);
    pass_at(due_ms + ALARM_RESET_RETRY_MS - 1u);
    CHECK(device.asked == 1);
    pass_at(due_ms + ALARM_RESET_RETRY_MS);
    CHECK(device.asked == 2 && device.lines == 1);
    device.refusal = NULL;
    pass_at(due_ms + 2u * ALARM_RESET_RETRY_MS);
    CHECK(device.resets == 1);
}

/* The application has stopped by then, and only the reset starts it again. So the reset is tried
 * until it comes, also when the alarm ends meanwhile. */
static void test_a_reset_that_did_not_happen_is_tried_until_it_comes(void)
{
    const uint64_t due_ms = RAISED_MS + DELAY_MS;

    boot(false);
    pass_at(due_ms);
    CHECK(device.resets == 1 && device.lines == 2);
    CHECK(strcmp(device.line, "alarm ssh: the reset waits: The reset did not happen") == 0);
    device.app_stopped = true;
    crux_framework_alarm_progress(SERVICE_ALARM_SSH);
    pass_at(due_ms + ALARM_RESET_RETRY_MS - 1u);
    CHECK(device.asked == 1);
    pass_at(due_ms + ALARM_RESET_RETRY_MS);
    CHECK(device.resets == 2);
    CHECK(strcmp(device.name, "alarm ssh") == 0);
    /* Nothing new to say. */
    CHECK(device.lines == 2);
}

/* A reset would start an application that an operator has stopped, for maintenance for example. */
static void test_a_stopped_application_holds_the_reset(void)
{
    const uint64_t due_ms = RAISED_MS + DELAY_MS;

    boot(false);
    device.app_stopped = true;
    pass_at(due_ms);
    CHECK(device.asked == 1 && device.resets == 0);
    CHECK(strcmp(device.line, "alarm ssh: the reset waits: the application has been stopped") == 0);
    device.app_stopped = false;
    pass_at(due_ms + ALARM_RESET_RETRY_MS);
    CHECK(device.resets == 1);
}

static void test_the_start_of_the_reset_is_said(void)
{
    boot(false);
    device.refusal = "an update is running";
    pass_at(RAISED_MS + DELAY_MS);
    crux_framework_alarm_reset_begin();
    CHECK(device.lines == 2);
    CHECK(strcmp(device.line, "alarm ssh: it lasts, so the device resets") == 0);
}

/* The alarm can end while the reset waits for the events and the saves. */
static void test_an_alarm_that_ended_holds_the_reset(void)
{
    boot(false);
    device.refusal = "an update is running"; /* so the application still runs */
    pass_at(RAISED_MS + DELAY_MS);
    CHECK(crux_framework_alarm_reset_hold(device.now_ms, device.app_stopped) == NULL);
    crux_framework_alarm_progress(SERVICE_ALARM_SSH);
    pass_at(RAISED_MS + DELAY_MS + 1000u);
    CHECK(device.asked == 1);
    const char *held = crux_framework_alarm_reset_hold(device.now_ms, device.app_stopped);

    CHECK(held != NULL && strcmp(held, "the alarm has ended") == 0);
}

/* A hang that comes back after the reset must not reset the device again and again. */
static void test_a_start_after_an_own_reset_waits_for_a_day(void)
{
    boot(true);
    pass_at(RAISED_MS + DELAY_MS);
    CHECK(device.asked == 1 && device.resets == 0);
    CHECK(strcmp(device.line, "alarm ssh: the reset waits: the device has restarted by itself less "
                              "than a day ago") == 0);
    pass_at(ALARM_RESET_SPACING_MS - 1u);
    CHECK(device.resets == 0 && device.lines == 1);
    pass_at(ALARM_RESET_SPACING_MS + ALARM_RESET_RETRY_MS);
    CHECK(device.resets == 1);
}

static bool own(boot_class_t boot_class, bool told)
{
    return crux_framework_alarm_reset_after_own(boot_class, told);
}

static void test_which_starts_follow_an_own_reset(void)
{
    CHECK(own(BOOT_CLASS_RESTART, true));
    CHECK(own(BOOT_CLASS_FAULT, true));
    CHECK(!own(BOOT_CLASS_NOT_FAULT, true));
    CHECK(!own(BOOT_CLASS_POWER_CYCLE, true));
    CHECK(!own(BOOT_CLASS_NEW_IMAGE, true));
    /* Neither the region nor the reset cause can tell: assume the worse. */
    CHECK(own(BOOT_CLASS_POWER_CYCLE, false));
}

int main(void)
{
    test_an_alarm_resets_only_after_it_has_lasted();
    test_progress_starts_the_time_again();
    test_a_stopped_service_resets_nothing();
    test_the_reset_names_the_time_service();
    test_a_refused_reset_is_tried_again_and_said_once();
    test_a_reset_that_did_not_happen_is_tried_until_it_comes();
    test_a_stopped_application_holds_the_reset();
    test_the_start_of_the_reset_is_said();
    test_an_alarm_that_ended_holds_the_reset();
    test_a_start_after_an_own_reset_waits_for_a_day();
    test_which_starts_follow_an_own_reset();
    printf("alarm reset: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
