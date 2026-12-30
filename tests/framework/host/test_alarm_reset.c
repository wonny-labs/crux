/* SPDX-License-Identifier: Apache-2.0 */

/* The reset after an alarm that lasts (alarm_reset.h), over the real alarm of service_alarm.c and
 * the real steps of reboot_policy.c: when a reset is due, what holds it back before and after the
 * wait for the saves, and which start may not reset the device again so soon. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/logging.h>
#include <crux/status.h>

#include "alarm_reset.h"
#include "boot_record.h"
#include "reboot_policy.h"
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

/* What holds a reset back, as the checks of the device answer it. */
typedef struct {
    bool app_stopped;
    bool faulted;
    bool saving;
    const char *update;
} state_t;

static struct {
    uint64_t now_ms;
    state_t state;
    const state_t *after_settle; /* what the state becomes in the wait for the saves, or NULL */
    int asked;
    int settles;
    int stops; /* planned stops of the application */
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

static bool app_stopped(void)
{
    return device.state.app_stopped;
}

static bool faulted(void)
{
    return device.state.faulted;
}

static bool saving(void)
{
    return device.state.saving;
}

static const char *update(void)
{
    return device.state.update;
}

static const alarm_reset_checks_t all_checks = {app_stopped, faulted, saving, update};

static const char *hold(void)
{
    return crux_framework_alarm_reset_hold(device.now_ms, &all_checks);
}

static void settle(void)
{
    device.settles++;
    if (device.after_settle != NULL) {
        device.state = *device.after_settle;
    }
}

/* It returns, so the reset did not happen. */
static void device_reset(void)
{
    device.resets++;
    (void)snprintf(device.name, sizeof device.name, "%s", crux_framework_alarm_reset_name());
}

static bool yes(void)
{
    return true;
}

static void planned_reset(void)
{
    device.stops++;
    device.state.app_stopped = true;
}

static void marker_write(bool set)
{
    (void)set;
}

static void nothing(void)
{
}

static const reboot_policy_port_t policy = {.on_reboot_thread = yes,
                                            .restart_allowed = yes,
                                            .planned_reset = planned_reset,
                                            .marker_write = marker_write,
                                            .serve_requests = nothing,
                                            .work_once = yes,
                                            .request_ended = nothing};

/* As the reboot thread does it. */
static const char *reset(void)
{
    static const reboot_alarm_reset_t steps = {hold, settle, crux_framework_alarm_reset_begin,
                                               device_reset};

    device.asked++;
    return crux_framework_reboot_alarm_reset(&policy, &steps);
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
    device.state.update = "a new image is on trial";
    pass_at(due_ms);
    CHECK(device.asked == 1 && device.lines == 1);
    CHECK(strcmp(device.line, "alarm ssh: the reset waits: a new image is on trial") == 0);
    pass_at(due_ms + ALARM_RESET_RETRY_MS - 1u);
    CHECK(device.asked == 1);
    pass_at(due_ms + ALARM_RESET_RETRY_MS);
    CHECK(device.asked == 2 && device.lines == 1);
    device.state.update = NULL;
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
    CHECK(device.state.app_stopped);
    crux_framework_alarm_progress(SERVICE_ALARM_SSH);
    pass_at(due_ms + ALARM_RESET_RETRY_MS - 1u);
    CHECK(device.asked == 1);
    pass_at(due_ms + ALARM_RESET_RETRY_MS);
    CHECK(device.resets == 2);
    CHECK(strcmp(device.name, "alarm ssh") == 0);
    /* Nothing new to say. */
    CHECK(device.lines == 2);
}

static const struct {
    state_t state;
    const char *reason;
} holds[] = {
    /* A reset would start an application that an operator has stopped, for maintenance say. */
    {{.app_stopped = true}, "the application has been stopped"},
    {{.faulted = true}, "a fault resets the device"},
    {{.saving = true}, "the network settings are being saved"},
    {{.update = "a new image is on trial"}, "a new image is on trial"},
};

static bool said(const char *reason)
{
    char expected[CRUX_LOG_TEXT_MAX];

    (void)snprintf(expected, sizeof expected, "alarm ssh: the reset waits: %s", reason);
    return strcmp(device.line, expected) == 0;
}

/* Each reason alone holds the reset back, whether it is there at once or comes up in the wait for
 * the saves. The application then runs on, and the reset comes once the reason is gone. */
static void test_each_reason_holds_the_reset(void)
{
    const uint64_t due_ms = RAISED_MS + DELAY_MS;

    for (size_t index = 0; index < sizeof holds / sizeof holds[0]; index++) {
        for (int late = 0; late < 2; late++) {
            boot(false);
            if (late != 0) {
                device.after_settle = &holds[index].state;
            } else {
                device.state = holds[index].state;
            }
            pass_at(due_ms);
            CHECK(device.asked == 1 && device.settles == late);
            CHECK(device.stops == 0 && device.resets == 0);
            CHECK(said(holds[index].reason));
            device.state = (state_t){0};
            device.after_settle = NULL;
            pass_at(due_ms + ALARM_RESET_RETRY_MS);
            CHECK(device.stops == 1 && device.resets == 1);
        }
    }
}

/* Once the application has been stopped for the reset, its own stop holds nothing back, but a
 * reset would still cut the rest. */
static void test_what_still_holds_a_reset_that_has_begun(void)
{
    const uint64_t due_ms = RAISED_MS + DELAY_MS;

    for (size_t index = 0; index < sizeof holds / sizeof holds[0]; index++) {
        boot(false);
        pass_at(due_ms);
        CHECK(device.resets == 1);
        device.state = holds[index].state;
        device.state.app_stopped = true;
        pass_at(due_ms + ALARM_RESET_RETRY_MS);
        CHECK(device.resets == (holds[index].state.app_stopped ? 2 : 1));
    }
}

static void test_an_image_without_an_update_agent_has_no_such_reason(void)
{
    const alarm_reset_checks_t without = {app_stopped, faulted, saving, NULL};

    boot(false);
    device.state.saving = true;
    pass_at(RAISED_MS + DELAY_MS);
    device.state.saving = false;
    CHECK(crux_framework_alarm_reset_hold(device.now_ms, &without) == NULL);
}

static void test_the_start_of_the_reset_is_said(void)
{
    boot(false);
    device.state.update = "a new image is on trial";
    pass_at(RAISED_MS + DELAY_MS);
    crux_framework_alarm_reset_begin();
    CHECK(device.lines == 2);
    CHECK(strcmp(device.line, "alarm ssh: it lasts, so the device resets") == 0);
}

/* The alarm can end while the reset waits for the events and the saves. */
static void test_an_alarm_that_ended_holds_the_reset(void)
{
    boot(false);
    device.state.update = "a new image is on trial"; /* so the application still runs */
    pass_at(RAISED_MS + DELAY_MS);
    device.state.update = NULL;
    CHECK(hold() == NULL);
    crux_framework_alarm_progress(SERVICE_ALARM_SSH);
    pass_at(RAISED_MS + DELAY_MS + 1000u);
    CHECK(device.asked == 1);
    const char *held = hold();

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

#define BOTH (BOOT_CAUSE_POR | BOOT_CAUSE_SOFTWARE)

static bool own(alarm_reset_boot_t boot_before)
{
    return crux_framework_alarm_reset_after_own(&boot_before);
}

/* The record of the retained region tells. The cause may be missing. */
static void test_a_region_tells_which_reset_it_was(void)
{
    CHECK(own((alarm_reset_boot_t){.boot_class = BOOT_CLASS_RESTART, .region_valid = true}));
    CHECK(own((alarm_reset_boot_t){.boot_class = BOOT_CLASS_FAULT, .region_valid = true}));
    CHECK(!own((alarm_reset_boot_t){.boot_class = BOOT_CLASS_NOT_FAULT, .region_valid = true}));
    CHECK(!own((alarm_reset_boot_t){.boot_class = BOOT_CLASS_NEW_IMAGE, .region_valid = true}));
}

/* Without a region the cause tells, when the device can report a software reset at all. */
static void test_a_cause_tells_which_reset_it_was(void)
{
    alarm_reset_boot_t power = {BOOT_CLASS_POWER_CYCLE, false, true, BOOT_CAUSE_POR, BOTH};

    CHECK(!own(power));
    power.causes = 0u;
    CHECK(!own(power));
    power.supported = BOOT_CAUSE_POR;
    CHECK(own(power));
    power.supported = BOTH;
    power.cause_captured = false;
    CHECK(own(power));
}

/* A POR that stays latched, or is reported at every reset, hides a restart of the device's own: the
 * boot class says power cycle. A region that survived, or another cause of an own reset, shows that
 * the POR may be old. */
static void test_a_latched_power_on_reset_tells_nothing(void)
{
    static const uint32_t others[] = {BOOT_CAUSE_SOFTWARE, BOOT_CAUSE_WATCHDOG,
                                      BOOT_CAUSE_CPU_LOCKUP};
    alarm_reset_boot_t boot_before = {BOOT_CLASS_POWER_CYCLE, true, true, BOOT_CAUSE_POR, BOTH};

    CHECK(own(boot_before));
    boot_before.region_valid = false;
    for (size_t index = 0; index < sizeof others / sizeof others[0]; index++) {
        boot_before.causes = BOOT_CAUSE_POR | others[index];
        CHECK(own(boot_before));
    }
    /* A pin reset is nobody's own. */
    boot_before.causes = BOOT_CAUSE_POR | BOOT_CAUSE_PIN;
    CHECK(!own(boot_before));
}

int main(void)
{
    test_an_alarm_resets_only_after_it_has_lasted();
    test_progress_starts_the_time_again();
    test_a_stopped_service_resets_nothing();
    test_the_reset_names_the_time_service();
    test_a_refused_reset_is_tried_again_and_said_once();
    test_a_reset_that_did_not_happen_is_tried_until_it_comes();
    test_each_reason_holds_the_reset();
    test_what_still_holds_a_reset_that_has_begun();
    test_an_image_without_an_update_agent_has_no_such_reason();
    test_the_start_of_the_reset_is_said();
    test_an_alarm_that_ended_holds_the_reset();
    test_a_start_after_an_own_reset_waits_for_a_day();
    test_a_region_tells_which_reset_it_was();
    test_a_cause_tells_which_reset_it_was();
    test_a_latched_power_on_reset_tells_nothing();
    printf("alarm reset: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
