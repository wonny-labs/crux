/* SPDX-License-Identifier: Apache-2.0 */

/* A factory reset from the command to the planned reset (specification section 5.3): the command
 * (framework/compose/supervision_start.c), the request and its mark
 * (framework/src/factory_reset.h), the pass of the reboot thread (framework/src/reboot_policy.h)
 * and Crux's own reboot service.
 *
 * The program's main thread is the reboot thread. A second thread types one command. They run one
 * at a time: the main thread waits until the other one has ended or waits for an answer, so each
 * test fixes one order of the two. The reset of the device returns here, and the test then goes on
 * as the same boot. */

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "factory_reset.h"
#include "reboot_policy.h"
#include "reboot_port.h"
#include "supervision_compose.h"
#include "supervision_start.h"

#include <crux/cli.h>
#include <crux/reboot.h>
#include <crux/security_event.h>

/* Crux's private ports of the service. */
#include "../../../components/reboot/src/reboot_port.h"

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

/* --- the thread that types --- */

static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static pthread_t main_thread;

static struct {
    pthread_t thread;
    bool joined;
    const char *command;
    bool waiting;
    bool ended;
    bool answered;
    bool time_over;
    crux_cli_result_t result;
    char output[256];
} typist;

static bool on_main_thread(void)
{
    return pthread_equal(pthread_self(), main_thread) != 0;
}

static crux_cli_result_t run(const char *name)
{
    for (size_t index = 0u; index < SUPERVISION_COMMAND_COUNT; index++) {
        const crux_cli_command_t *command = &crux_framework_supervision_commands[index];

        if (strcmp(command->name, name) == 0) {
            return command->handler(NULL, 0u, NULL, command->context);
        }
    }
    return CRUX_CLI_ERR_INVALID_ARGUMENT;
}

static void *type_command(void *unused)
{
    (void)unused;
    const crux_cli_result_t result = run(typist.command);

    (void)pthread_mutex_lock(&guard);
    typist.result = result;
    typist.ended = true;
    (void)pthread_cond_broadcast(&changed);
    (void)pthread_mutex_unlock(&guard);
    return NULL;
}

static void join_typist(void)
{
    if (!typist.joined) {
        (void)pthread_join(typist.thread, NULL);
        typist.joined = true;
    }
}

/* Type a command, and come back when it has ended or waits for the reboot thread. The command
 * before it has its answer. */
static void type(const char *command)
{
    join_typist();
    memset(&typist, 0, sizeof typist);
    typist.command = command;
    (void)pthread_create(&typist.thread, NULL, type_command, NULL);
    (void)pthread_mutex_lock(&guard);
    while (!typist.ended && !typist.waiting) {
        (void)pthread_cond_wait(&changed, &guard);
    }
    (void)pthread_mutex_unlock(&guard);
}

/* The end of the command, after its answer or after its time is over. */
static bool command_accepted(void)
{
    join_typist();
    return typist.result == CRUX_CLI_OK && strcmp(typist.output, "restart requested\n") == 0;
}

/* The answer to a request that was not taken. It speaks of that request only: a factory reset that
 * was accepted before it may be erasing at this moment. */
static bool told_that_this_request_erases_nothing(void)
{
    return strstr(typist.output, "This request erases nothing") != NULL &&
           strstr(typist.output, "a factory reset accepted before it still runs") != NULL &&
           strstr(typist.output, "Nothing is erased") == NULL &&
           strstr(typist.output, "nothing is erased") == NULL;
}

static void let_the_time_pass(void)
{
    (void)pthread_mutex_lock(&guard);
    typist.time_over = true;
    (void)pthread_cond_broadcast(&changed);
    (void)pthread_mutex_unlock(&guard);
}

crux_cli_result_t crux_cli_write(crux_cli_call_t *call, const void *data, size_t length)
{
    (void)call;
    (void)strncat(typist.output, data, length);
    return CRUX_CLI_OK;
}

/* --- the device --- */

static struct {
    crux_access_result_t access;
    /* Hold a permission check of the thread that types until the test lets it go on. */
    bool access_held;
    bool allowed;
    int erased;
    int resets;
    /* The number of resets when something was erased: the erase belongs to the next one. */
    int erased_before_reset;
    int withdrawn;
    /* What happens at one point of the pass, once. */
    void (*at_last_check)(void);
    void (*after_the_end)(void);
    void (*at_the_request)(void);
    int accepted_events;
    int busy_events;
} device;

void crux_security_event_emit(const crux_security_event_t *event)
{
    device.accepted_events += event->result == CRUX_SECURITY_EVENT_OK ? 1 : 0;
    device.busy_events += event->result == CRUX_SECURITY_EVENT_BUSY ? 1 : 0;
}

static void once(void (**what)(void))
{
    void (*const now)(void) = *what;

    *what = NULL;
    if (now != NULL) {
        now();
    }
}

static void let_the_permission_check_go_on(void)
{
    (void)pthread_mutex_lock(&guard);
    device.access_held = false;
    (void)pthread_cond_broadcast(&changed);
    (void)pthread_mutex_unlock(&guard);
}

crux_access_result_t crux_access_check(crux_access_session_t session, const char *permission)
{
    (void)session;
    (void)permission;
    if (!on_main_thread()) {
        (void)pthread_mutex_lock(&guard);
        while (device.access_held) {
            typist.waiting = true;
            (void)pthread_cond_broadcast(&changed);
            (void)pthread_cond_wait(&changed, &guard);
        }
        (void)pthread_mutex_unlock(&guard);
    }
    return device.access;
}

crux_status_t crux_reboot_port_reset(void)
{
    device.resets++;
    return CRUX_ERR_IO;
}

bool crux_reboot_port_sleep(uint32_t milliseconds)
{
    (void)milliseconds;
    return true;
}

bool crux_reboot_port_events_pending(void)
{
    return false;
}

void crux_reboot_port_event(crux_reboot_event_t event, crux_access_session_t session)
{
    (void)event;
    (void)session;
}

/* --- the port of the reboot thread, as framework/ports/zephyr/reboot_zephyr.c has it --- */

static crux_reboot_result_t request(crux_access_session_t session,
                                    char reason[CRUX_REBOOT_REASON_SIZE])
{
    CHECK(on_main_thread());
    const crux_reboot_result_t result = crux_reboot_request(session, reason);

    once(&device.at_the_request);
    return result;
}

static bool wait_for_answer(uint32_t timeout_ms)
{
    (void)timeout_ms;
    (void)pthread_mutex_lock(&guard);
    typist.waiting = true;
    (void)pthread_cond_broadcast(&changed);
    while (!typist.answered && !typist.time_over) {
        (void)pthread_cond_wait(&changed, &guard);
    }
    const bool answered = typist.answered;

    typist.answered = false;
    (void)pthread_mutex_unlock(&guard);
    return answered;
}

static void give_answer(void)
{
    (void)pthread_mutex_lock(&guard);
    typist.answered = true;
    (void)pthread_cond_broadcast(&changed);
    (void)pthread_mutex_unlock(&guard);
}

static const factory_reset_port_t factory_reset_port = {request, wait_for_answer, give_answer};

const factory_reset_port_t *crux_framework_reboot_port_factory_reset(void)
{
    return &factory_reset_port;
}

static bool restart_allowed(void)
{
    if (on_main_thread()) {
        once(&device.at_last_check);
    }
    return device.allowed;
}

static void planned_reset(void)
{
    if (crux_framework_factory_reset_take()) {
        device.erased++;
        device.erased_before_reset = device.resets;
    }
}

static void marker_write(bool set)
{
    (void)set;
}

static void serve_requests(void)
{
    crux_framework_factory_reset_serve(&factory_reset_port);
}

static bool work_once(void)
{
    const bool ended = crux_reboot_work_once();

    if (ended) {
        once(&device.after_the_end);
    }
    return ended;
}

static void request_ended(void)
{
    if (crux_framework_factory_reset_take()) {
        device.withdrawn++;
    }
}

static const reboot_policy_port_t port = {
    .on_reboot_thread = on_main_thread,
    .restart_allowed = restart_allowed,
    .planned_reset = planned_reset,
    .marker_write = marker_write,
    .serve_requests = serve_requests,
    .work_once = work_once,
    .request_ended = request_ended,
};

const reboot_policy_port_t *crux_framework_reboot_policy_port(void)
{
    return &port;
}

static void pass(void)
{
    crux_framework_reboot_policy_pass(&port);
}

/* --- the tests --- */

static void reset(void)
{
    memset(&device, 0, sizeof device);
    device.access = CRUX_ACCESS_OK;
    device.allowed = true;
}

static void refuse(void)
{
    device.allowed = false;
}

static void type_factory_reset(void)
{
    type("factory reset");
}

/* The policy refused the restart that ended; it allows the next one. */
static void allow_and_type_factory_reset(void)
{
    device.allowed = true;
    type("factory reset");
}

static void an_ordinary_restart_waits(void)
{
    type("reboot");
    CHECK(command_accepted());
}

static void test_an_accepted_factory_reset_erases_before_its_reset(void)
{
    reset();
    type("factory reset");
    pass();
    CHECK(command_accepted());
    CHECK(device.erased == 1 && device.erased_before_reset == 0 && device.resets == 1);
    an_ordinary_restart_waits();
    pass();
    CHECK(device.erased == 1 && device.resets == 2);
}

/* An ordinary restart is on its way to its reset when an operator types factory reset. The planned
 * reset comes before Crux Reboot looks at the request, and the request is then refused: that
 * restart must erase nothing. */
static void test_a_refused_request_erases_nothing_at_a_restart_that_is_under_way(void)
{
    reset();
    an_ordinary_restart_waits();
    device.access = CRUX_ACCESS_ERR_DENIED;
    device.access_held = true;
    device.at_last_check = type_factory_reset;
    pass();
    CHECK(device.resets == 1 && device.erased == 0);
    let_the_permission_check_go_on();
    pass();
    CHECK(!command_accepted());
    CHECK(device.erased == 0);
    device.access = CRUX_ACCESS_OK;
    an_ordinary_restart_waits();
    pass();
    CHECK(device.erased == 0 && device.resets == 2);
}

/* The same with a request that nothing refuses. The restart was not asked for as a factory reset,
 * so it erases nothing. On a device the request is gone with the reset. */
static void test_a_request_during_a_restart_does_not_change_that_restart(void)
{
    reset();
    an_ordinary_restart_waits();
    device.at_last_check = type_factory_reset;
    pass();
    CHECK(device.erased == 0 && device.resets == 1);
    pass(); /* the reset returned, so the request starts a restart of its own */
    CHECK(command_accepted());
    CHECK(device.erased == 1 && device.erased_before_reset == 1 && device.resets == 2);
}

/* A restart ended without a reset. Crux Reboot already accepts a new one, but the reboot thread has
 * not yet withdrawn what was marked for the old one: the new factory reset must keep its mark. */
static void test_the_end_of_a_restart_does_not_withdraw_the_next_factory_reset(void)
{
    reset();
    an_ordinary_restart_waits();
    device.at_last_check = refuse;
    device.after_the_end = allow_and_type_factory_reset;
    pass();
    CHECK(device.resets == 0 && device.erased == 0);
    pass();
    CHECK(command_accepted());
    CHECK(device.erased == 1 && device.resets == 1 && device.withdrawn == 0);
}

/* The same order, but the mark that must go is there too: that of the restart that ended. */
static void test_a_factory_reset_that_ended_is_withdrawn_alone(void)
{
    reset();
    type("factory reset");
    device.at_last_check = NULL;
    device.at_the_request = refuse;
    device.after_the_end = type_factory_reset;
    pass();
    CHECK(device.withdrawn == 1 && device.erased == 0 && device.resets == 0);
    device.allowed = false;
    pass();
    CHECK(!command_accepted());
    CHECK(strstr(typist.output, "restart refused: ") != NULL);
    device.allowed = true;
    an_ordinary_restart_waits();
    pass();
    CHECK(device.erased == 0 && device.resets == 1);
}

/* A restart that waits is joined: Crux Reboot accepts the request and starts nothing new. */
static void test_a_factory_reset_joins_a_restart_that_waits(void)
{
    reset();
    an_ordinary_restart_waits();
    type("factory reset");
    pass();
    CHECK(command_accepted());
    CHECK(device.erased == 1 && device.resets == 1);
}

static void test_a_joined_restart_that_ends_withdraws_the_factory_reset(void)
{
    reset();
    an_ordinary_restart_waits();
    type("factory reset");
    device.at_last_check = refuse;
    pass();
    CHECK(command_accepted());
    CHECK(device.erased == 0 && device.withdrawn == 1 && device.resets == 0);
    device.allowed = true;
    an_ordinary_restart_waits();
    pass();
    CHECK(device.erased == 0 && device.resets == 1);
}

/* The operator is told that this request erases nothing, so it may erase nothing later. */
static void test_a_request_that_is_not_taken_in_time_is_taken_back(void)
{
    reset();
    type("factory reset");
    let_the_time_pass();
    CHECK(!command_accepted());
    CHECK(told_that_this_request_erases_nothing());
    pass();
    CHECK(device.erased == 0 && device.resets == 0);
    type("factory reset");
    pass();
    CHECK(command_accepted());
    CHECK(device.erased == 1 && device.resets == 1);
}

static void give_up(void)
{
    let_the_time_pass();
    CHECK(!command_accepted());
    CHECK(told_that_this_request_erases_nothing());
}

/* The time is over between Crux Reboot's answer and the reboot thread's: the restart that was
 * accepted is an ordinary one, and the next request finds the way free. */
static void test_a_request_given_up_during_the_answer_erases_nothing(void)
{
    reset();
    type("factory reset");
    device.at_the_request = give_up;
    pass();
    CHECK(device.erased == 0 && device.resets == 1);
    type("factory reset");
    pass();
    CHECK(command_accepted());
    CHECK(device.erased == 1 && device.resets == 2);
}

static void type_factory_reset_until_the_time_is_over(void)
{
    CHECK(command_accepted()); /* the first request, before the second one is typed */
    type("factory reset");
    give_up();
}

/* The policy is also asked when the first request is made, so wait for the check after it. */
static void type_it_again_at_the_last_check(void)
{
    device.at_last_check = type_factory_reset_until_the_time_is_over;
}

/* The operator types it again while the accepted one is on its way to its reset. */
static void test_a_repeated_request_does_not_deny_the_factory_reset_that_runs(void)
{
    reset();
    type("factory reset");
    device.at_the_request = type_it_again_at_the_last_check;
    pass();
    CHECK(device.erased == 1 && device.erased_before_reset == 0 && device.resets == 1);
    CHECK(device.accepted_events == 1 && device.busy_events == 1);
    pass(); /* the reset returned: the request that was taken back left nothing */
    CHECK(device.erased == 1 && device.resets == 1);
}

static void test_a_second_request_does_not_replace_one_that_waits(void)
{
    char reason[CRUX_REBOOT_REASON_SIZE];
    crux_reboot_result_t result = CRUX_REBOOT_OK;

    reset();
    type("factory reset");
    CHECK(!crux_framework_factory_reset_ask(&factory_reset_port, (crux_access_session_t){2u},
                                            &result, reason));
    pass();
    CHECK(command_accepted());
    CHECK(device.erased == 1);
}

int main(void)
{
    main_thread = pthread_self();
    typist.joined = true;
    CHECK(crux_framework_compose_reboot_start() == 0);
    test_an_accepted_factory_reset_erases_before_its_reset();
    test_a_refused_request_erases_nothing_at_a_restart_that_is_under_way();
    test_a_request_during_a_restart_does_not_change_that_restart();
    test_the_end_of_a_restart_does_not_withdraw_the_next_factory_reset();
    test_a_factory_reset_that_ended_is_withdrawn_alone();
    test_a_factory_reset_joins_a_restart_that_waits();
    test_a_joined_restart_that_ends_withdraws_the_factory_reset();
    test_a_request_that_is_not_taken_in_time_is_taken_back();
    test_a_request_given_up_during_the_answer_erases_nothing();
    test_a_repeated_request_does_not_deny_the_factory_reset_that_runs();
    test_a_second_request_does_not_replace_one_that_waits();
    printf("factory_reset: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
