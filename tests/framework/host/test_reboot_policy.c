/* SPDX-License-Identifier: Apache-2.0 */

/* The operator reset marker rule for Crux Reboot (specification section 5.1, gap C14; criterion
 * 18) and the withdrawal of a factory reset mark when a restart ends without a reset (section 5.3):
 * plain C with a fake port, no Crux or Zephyr include. */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "reboot_policy.h"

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

static struct {
    bool reboot_thread;
    bool allowed;
    bool marker;
    int marker_writes;
    int work_calls;
    /* What the fake crux_reboot_work_once() does: ask the policy as Crux does before a reset. */
    bool work_asks_policy;
    /* A job that ends before the second check (a delay or settle wait failure in Crux). */
    bool work_fails_early;
    /* The framework's factory reset mark, withdrawn by request_ended. */
    bool factory_reset_marked;
    int request_ended_calls;
    int planned_resets;
    bool marker_at_planned_reset;
    /* What the fake serve_requests() does: ask the policy as the first check of a new request. */
    bool serve_asks_policy;
    bool serve_allowed;
    int serve_calls;
    int work_calls_at_serve;
} fake;

static bool on_reboot_thread(void)
{
    return fake.reboot_thread;
}

static bool restart_allowed(void)
{
    return fake.allowed;
}

static void marker_write(bool set)
{
    fake.marker = set;
    fake.marker_writes++;
}

static void planned_reset(void)
{
    fake.planned_resets++;
    fake.marker_at_planned_reset = fake.marker;
}

static const reboot_policy_port_t port;

static void serve_requests(void)
{
    fake.serve_calls++;
    fake.work_calls_at_serve = fake.work_calls;
    if (fake.serve_asks_policy) {
        fake.serve_allowed = crux_framework_reboot_policy_allow(&port, NULL);
    }
}

static void request_ended(void)
{
    fake.request_ended_calls++;
    fake.factory_reset_marked = false;
}

static bool work_once(void)
{
    fake.work_calls++;
    if (fake.work_fails_early) {
        return true;
    }
    if (fake.work_asks_policy) {
        /* The second check on the calling thread; the reset "returned", so the call returns. */
        (void)crux_framework_reboot_policy_allow(&port, NULL);
        return true;
    }
    return false;
}

static const reboot_policy_port_t port = {.on_reboot_thread = on_reboot_thread,
                                          .restart_allowed = restart_allowed,
                                          .planned_reset = planned_reset,
                                          .marker_write = marker_write,
                                          .serve_requests = serve_requests,
                                          .work_once = work_once,
                                          .request_ended = request_ended};

static void reset(void)
{
    memset(&fake, 0, sizeof fake);
    fake.allowed = true;
}

static void test_the_last_check_plans_the_reset_and_then_writes_the_marker(void)
{
    reset();
    fake.reboot_thread = true;
    fake.work_asks_policy = true;
    crux_framework_reboot_policy_pass(&port);
    CHECK(fake.planned_resets == 1 && !fake.marker_at_planned_reset);
    CHECK(fake.marker_writes == 2); /* written, then cleared because the reset returned */
}

/* The reboot thread asks for a factory reset itself. Crux Reboot then asks the policy on that
 * thread for the first time, which is not the last step before a reset. */
static void test_a_request_of_the_reboot_thread_plans_no_reset(void)
{
    reset();
    fake.reboot_thread = true;
    fake.serve_asks_policy = true;
    crux_framework_reboot_policy_pass(&port);
    CHECK(fake.serve_calls == 1 && fake.work_calls_at_serve == 0 && fake.serve_allowed);
    CHECK(fake.planned_resets == 0 && fake.marker_writes == 0);
    fake.allowed = false;
    crux_framework_reboot_policy_pass(&port);
    CHECK(!fake.serve_allowed);
}

static void test_an_allowed_check_on_another_thread_writes_none(void)
{
    reset();
    fake.reboot_thread = false;
    CHECK(crux_framework_reboot_policy_allow(&port, NULL));
    CHECK(!fake.marker && fake.planned_resets == 0);
    CHECK(fake.marker_writes == 0);
}

static void test_a_refusal_writes_none(void)
{
    reset();
    fake.allowed = false;
    fake.reboot_thread = true;
    CHECK(!crux_framework_reboot_policy_allow(&port, NULL));
    CHECK(fake.marker_writes == 0);
    fake.reboot_thread = false;
    CHECK(!crux_framework_reboot_policy_allow(&port, NULL));
    CHECK(fake.marker_writes == 0);
}

static void test_the_reboot_thread_clears_a_marker_when_work_once_returns(void)
{
    reset();
    fake.reboot_thread = true;
    fake.work_asks_policy = true;
    crux_framework_reboot_policy_pass(&port);
    CHECK(fake.work_calls == 1);
    CHECK(!fake.marker);
    CHECK(fake.marker_writes == 2);
}

static void test_a_pass_with_no_request_writes_nothing(void)
{
    reset();
    fake.reboot_thread = true;
    crux_framework_reboot_policy_pass(&port);
    CHECK(fake.work_calls == 1);
    CHECK(fake.marker_writes == 0);
}

/* A factory reset whose restart the second check refuses must not erase at a later plain restart
 * (specification sections 5.3 and 6.2): the pass withdraws the mark. */
static void test_a_refused_second_check_withdraws_the_factory_reset_mark(void)
{
    reset();
    fake.reboot_thread = true;
    fake.work_asks_policy = true;
    fake.allowed = false;
    fake.factory_reset_marked = true;
    crux_framework_reboot_policy_pass(&port);
    CHECK(fake.request_ended_calls == 1);
    CHECK(!fake.factory_reset_marked);
    CHECK(fake.marker_writes == 0);
}

/* Crux ends a job as failed before the second check when its delay or settle wait fails. */
static void test_a_job_that_fails_before_the_second_check_withdraws_the_mark(void)
{
    reset();
    fake.reboot_thread = true;
    fake.work_fails_early = true;
    fake.factory_reset_marked = true;
    crux_framework_reboot_policy_pass(&port);
    CHECK(fake.request_ended_calls == 1);
    CHECK(!fake.factory_reset_marked);
    CHECK(fake.marker_writes == 0);
}

/* A reset that returned is a restart that did not happen either. */
static void test_a_reset_that_returned_ends_the_request(void)
{
    reset();
    fake.reboot_thread = true;
    fake.work_asks_policy = true;
    crux_framework_reboot_policy_pass(&port);
    CHECK(fake.request_ended_calls == 1);
    CHECK(!fake.marker);
}

/* A pass that carried out nothing keeps the mark of a request posted just before the pass ends. */
static void test_an_idle_pass_keeps_the_factory_reset_mark(void)
{
    reset();
    fake.reboot_thread = true;
    fake.factory_reset_marked = true;
    crux_framework_reboot_policy_pass(&port);
    crux_framework_reboot_policy_pass(&port);
    CHECK(fake.work_calls == 2);
    CHECK(fake.request_ended_calls == 0);
    CHECK(fake.factory_reset_marked);
}

static void test_an_incomplete_port_refuses(void)
{
    const reboot_policy_port_t none = {0};
    reboot_policy_port_t no_end = port;

    no_end.request_ended = NULL;

    reset();
    CHECK(!crux_framework_reboot_policy_allow(NULL, NULL));
    CHECK(!crux_framework_reboot_policy_allow(&none, NULL));
    CHECK(!crux_framework_reboot_policy_allow(&no_end, NULL));
    crux_framework_reboot_policy_pass(NULL);
    crux_framework_reboot_policy_pass(&none);
    crux_framework_reboot_policy_pass(&no_end);
    CHECK(fake.marker_writes == 0);
    CHECK(fake.work_calls == 0);
}

/* The rule of an update that runs (update_start.h): a log of what the policy called, in order. */
static struct {
    const char *refusal; /* what the rule answers, or NULL */
    char calls[128];
    const char *late;
} update;

static void called(const char *name)
{
    const size_t length = strlen(update.calls);

    (void)snprintf(&update.calls[length], sizeof update.calls - length, "%s ", name);
}

static const char *reset_reserve(bool last)
{
    called(last ? "last" : "first");
    return update.refusal;
}

static void reset_release(void)
{
    called("release");
}

static void refused_late(const char *reason)
{
    called("late");
    update.late = reason;
}

/* The trial reset below asks this; a confirmation can end while the application stops. */
static bool still_wanted;
static bool confirmed_during_the_stop;

static void planned_reset_after_the_rule(void)
{
    called("planned");
    if (confirmed_during_the_stop) {
        still_wanted = false;
    }
}

static void request_ended_after_the_release(void)
{
    called("ended");
}

static const reboot_policy_port_t update_port;

static bool work_asks_the_update_rule(void)
{
    (void)crux_framework_reboot_policy_allow(&update_port, NULL);
    return true;
}

static const reboot_policy_port_t update_port = {.on_reboot_thread = on_reboot_thread,
                                                 .restart_allowed = restart_allowed,
                                                 .planned_reset = planned_reset_after_the_rule,
                                                 .marker_write = marker_write,
                                                 .serve_requests = serve_requests,
                                                 .work_once = work_asks_the_update_rule,
                                                 .request_ended = request_ended_after_the_release,
                                                 .reset_reserve = reset_reserve,
                                                 .reset_release = reset_release,
                                                 .refused_late = refused_late};

static void reset_update(const char *refusal)
{
    reset();
    memset(&update, 0, sizeof update);
    update.refusal = refusal;
}

/* The rule of an update comes before the application is stopped, and what it reserved is given back
 * before a new request can come. */
static void test_the_last_check_reserves_before_it_plans_the_reset(void)
{
    reset_update(NULL);
    fake.reboot_thread = true;
    crux_framework_reboot_policy_pass(&update_port);
    CHECK(strcmp(update.calls, "last planned release ended ") == 0);
}

static void test_an_update_refuses_the_last_check(void)
{
    reset_update("an update is running");
    fake.reboot_thread = true;
    crux_framework_reboot_policy_pass(&update_port);
    CHECK(strcmp(update.calls, "last late release ended ") == 0);
    CHECK(update.late != NULL && strcmp(update.late, "an update is running") == 0);
    CHECK(fake.marker_writes == 0);
}

/* The command that asks answers with the reason, so the first check logs nothing. */
static void test_a_refusal_gives_its_reason(void)
{
    const char *reason = NULL;

    reset_update("an update is running");
    CHECK(!crux_framework_reboot_policy_allow(&update_port, &reason));
    CHECK(reason != NULL && strcmp(reason, "an update is running") == 0);
    CHECK(strcmp(update.calls, "first ") == 0);

    /* During startup the update is not asked. */
    reset_update("an update is running");
    fake.allowed = false;
    reason = NULL;
    CHECK(!crux_framework_reboot_policy_allow(&update_port, &reason));
    CHECK(reason != NULL && strcmp(reason, "Application startup has not ended") == 0);
    CHECK(strcmp(update.calls, "") == 0);
}

static void test_a_part_of_the_update_rule_is_an_incomplete_port(void)
{
    reboot_policy_port_t part = update_port;

    reset_update(NULL);
    part.reset_release = NULL;
    CHECK(!crux_framework_reboot_policy_allow(&part, NULL));
    part = update_port;
    part.reset_reserve = NULL;
    CHECK(!crux_framework_reboot_policy_allow(&part, NULL));
    part = update_port;
    part.refused_late = NULL;
    CHECK(!crux_framework_reboot_policy_allow(&part, NULL));
    CHECK(strcmp(update.calls, "") == 0);
}

/* --- the reset that ends a trial (update_trial.h) --- */

static void settle(void)
{
    called("settle");
}

static bool wanted(void)
{
    called("wanted");
    return still_wanted;
}

static void kept(void)
{
    called("kept");
}

static void device_reset(void)
{
    called("reset");
}

static const reboot_trial_reset_t trial_reset = {settle, wanted, kept, device_reset};

static bool reset_answers(const reboot_policy_port_t *used, const char *expected)
{
    const char *reason = crux_framework_reboot_policy_trial_reset(used, &trial_reset);

    return reason != NULL && strcmp(reason, expected) == 0;
}

/* No operator asked for this reset, so it has no marker and counts as a fault reset. */
static void test_a_trial_reset_has_the_steps_of_a_restart_and_no_marker(void)
{
    reset_update(NULL);
    still_wanted = true;
    CHECK(reset_answers(&update_port, "The reset did not happen"));
    CHECK(strcmp(update.calls, "first settle last wanted planned wanted reset release ") == 0);
    CHECK(fake.marker_writes == 0);
}

/* An operator confirmed the image while the reset waited. */
static void test_a_trial_reset_that_is_no_longer_wanted_stops_nothing(void)
{
    reset_update(NULL);
    still_wanted = false;
    CHECK(reset_answers(&update_port, "The image is no longer on trial"));
    CHECK(strcmp(update.calls, "first settle last wanted release ") == 0);
}

/* The agent was not reserved, because an operation hung in it, and that operation was a
 * confirmation that went on while the application stopped. The restart is then no return to the
 * previous image: it says so, waits for the records of the command, and starts the stopped
 * application again. */
static void test_a_confirmation_during_the_planned_stop_is_seen(void)
{
    reset_update(NULL);
    still_wanted = true;
    confirmed_during_the_stop = true;
    CHECK(reset_answers(&update_port, "The reset did not happen"));
    CHECK(strcmp(update.calls,
                 "first settle last wanted planned wanted kept settle reset release ") == 0);
    confirmed_during_the_stop = false;
}

static void test_a_refused_trial_reset_stops_nothing(void)
{
    reset_update("an update is running");
    still_wanted = true;
    CHECK(reset_answers(&update_port, "an update is running"));
    CHECK(strcmp(update.calls, "first ") == 0);

    reset_update(NULL);
    fake.allowed = false;
    CHECK(reset_answers(&update_port, "Application startup has not ended"));
    CHECK(strcmp(update.calls, "") == 0);

    CHECK(reset_answers(NULL, "The restart policy is not complete"));
    CHECK(reset_answers(&port, "The restart policy is not complete")); /* no update agent */
}

/* --- the reset after an alarm that lasts (alarm_reset.h) --- */

static const char *held; /* what holds the reset back */
static bool held_after_the_settle;
static bool marker_at_reset;

static const char *hold(void)
{
    called("hold");
    return held;
}

static void settle_the_device(void)
{
    called("settle");
    if (held_after_the_settle) {
        held = "the alarm has ended";
    }
}

static void begin(void)
{
    called("begin");
}

static void reset_with_the_record(void)
{
    called("reset");
    marker_at_reset = fake.marker;
}

static const reboot_alarm_reset_t alarm_reset = {hold, settle_the_device, begin,
                                                 reset_with_the_record};

static void planned_reset_noted(void)
{
    called("planned");
    fake.marker_at_planned_reset = fake.marker;
}

static bool alarm_answers(const reboot_policy_port_t *used, const char *expected)
{
    const char *reason = crux_framework_reboot_alarm_reset(used, &alarm_reset);

    return reason != NULL && strcmp(reason, expected) == 0;
}

static void reset_alarm(const char *refusal)
{
    reset_update(refusal);
    held = NULL;
    held_after_the_settle = false;
    marker_at_reset = false;
}

/* The steps of an operator's restart, with its marker, so that it leads to no safe mode. */
static void test_an_alarm_reset_has_the_steps_and_the_marker_of_a_restart(void)
{
    reset_alarm(NULL);
    CHECK(alarm_answers(&update_port, "The reset did not happen"));
    CHECK(strcmp(update.calls, "hold first settle last hold begin planned reset release ") == 0);
    CHECK(marker_at_reset);
    /* The reset came back, so the marker must not mark a later one. */
    CHECK(!fake.marker && fake.marker_writes == 2);
}

/* An image without an update agent has the same reset. */
static void test_an_alarm_reset_needs_no_update_agent(void)
{
    reboot_policy_port_t plain = port;

    reset_alarm(NULL);
    plain.planned_reset = planned_reset_noted;
    CHECK(alarm_answers(&plain, "The reset did not happen"));
    CHECK(strcmp(update.calls, "hold settle hold begin planned reset ") == 0);
    CHECK(marker_at_reset && !fake.marker_at_planned_reset && !fake.marker);
}

static void test_a_held_alarm_reset_stops_nothing(void)
{
    /* Held at once: the update agent is not even reserved. */
    reset_alarm(NULL);
    held = "a new image is on trial";
    CHECK(alarm_answers(&update_port, "a new image is on trial"));
    CHECK(strcmp(update.calls, "hold ") == 0);

    /* Held after the wait: the agent is given back. */
    reset_alarm(NULL);
    held_after_the_settle = true;
    CHECK(alarm_answers(&update_port, "the alarm has ended"));
    CHECK(strcmp(update.calls, "hold first settle last hold release ") == 0);
    CHECK(fake.marker_writes == 0);
}

static void test_a_refused_alarm_reset_stops_nothing(void)
{
    reset_alarm("an update is running");
    CHECK(alarm_answers(&update_port, "an update is running"));
    CHECK(strcmp(update.calls, "hold first ") == 0);

    reset_alarm(NULL);
    fake.allowed = false;
    CHECK(alarm_answers(&update_port, "Application startup has not ended"));
    CHECK(strcmp(update.calls, "hold ") == 0);
    CHECK(alarm_answers(NULL, "The restart policy is not complete"));
    CHECK(fake.marker_writes == 0);
}

int main(void)
{
    test_the_last_check_plans_the_reset_and_then_writes_the_marker();
    test_a_request_of_the_reboot_thread_plans_no_reset();
    test_an_allowed_check_on_another_thread_writes_none();
    test_a_refusal_writes_none();
    test_the_reboot_thread_clears_a_marker_when_work_once_returns();
    test_a_pass_with_no_request_writes_nothing();
    test_a_refused_second_check_withdraws_the_factory_reset_mark();
    test_a_job_that_fails_before_the_second_check_withdraws_the_mark();
    test_a_reset_that_returned_ends_the_request();
    test_an_idle_pass_keeps_the_factory_reset_mark();
    test_an_incomplete_port_refuses();
    test_the_last_check_reserves_before_it_plans_the_reset();
    test_an_update_refuses_the_last_check();
    test_a_refusal_gives_its_reason();
    test_a_part_of_the_update_rule_is_an_incomplete_port();
    test_a_trial_reset_has_the_steps_of_a_restart_and_no_marker();
    test_a_trial_reset_that_is_no_longer_wanted_stops_nothing();
    test_a_confirmation_during_the_planned_stop_is_seen();
    test_a_refused_trial_reset_stops_nothing();
    test_an_alarm_reset_has_the_steps_and_the_marker_of_a_restart();
    test_an_alarm_reset_needs_no_update_agent();
    test_a_held_alarm_reset_stops_nothing();
    test_a_refused_alarm_reset_stops_nothing();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
