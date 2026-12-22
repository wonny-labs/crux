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
        fake.serve_allowed = crux_framework_reboot_policy_allow(&port);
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
        (void)crux_framework_reboot_policy_allow(&port);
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
    CHECK(crux_framework_reboot_policy_allow(&port));
    CHECK(!fake.marker && fake.planned_resets == 0);
    CHECK(fake.marker_writes == 0);
}

static void test_a_refusal_writes_none(void)
{
    reset();
    fake.allowed = false;
    fake.reboot_thread = true;
    CHECK(!crux_framework_reboot_policy_allow(&port));
    CHECK(fake.marker_writes == 0);
    fake.reboot_thread = false;
    CHECK(!crux_framework_reboot_policy_allow(&port));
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
    CHECK(!crux_framework_reboot_policy_allow(NULL));
    CHECK(!crux_framework_reboot_policy_allow(&none));
    CHECK(!crux_framework_reboot_policy_allow(&no_end));
    crux_framework_reboot_policy_pass(NULL);
    crux_framework_reboot_policy_pass(&none);
    crux_framework_reboot_policy_pass(&no_end);
    CHECK(fake.marker_writes == 0);
    CHECK(fake.work_calls == 0);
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
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
