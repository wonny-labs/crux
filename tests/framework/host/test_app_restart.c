/* SPDX-License-Identifier: Apache-2.0 */

/* The restart that an application asks for (crux_app_restart() of <crux/app.h>) over the real
 * recovery.c, with the ports, the log and Crux System faked in this file: the order of the record,
 * safe_state and the reset, and what a refusal leaves. The fakes note each call by name. */

#include <pthread.h>
#include <setjmp.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <crux/app.h>
#include <crux/logging.h>
#include <crux/status.h>
#include <crux/system.h>

#include "app_port.h"
#include "app_restart.h"
#include "boot_record.h"
#include "framework_control.h"
#include "recovery.h"
#include "retained_port.h"
#include "supervisor_port.h"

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

#define IMAGE 0x1111u

static uint8_t bytes[BOOT_REGION_SIZE];
static char calls[96];
static char log_text[CRUX_LOG_TAG_MAX + CRUX_LOG_TEXT_MAX]; /* the last line, with its tag */
static bool in_interrupt;
static bool reset_refused;
static bool stop_failed;
static boot_fault_reason_t due;    /* what the supervisor finds, BOOT_FAULT_NONE for nothing */
static boot_fault_reason_t due_at; /* what becomes due while safe_state runs */
static boot_fault_reason_t due_in_reset; /* and while the reset writes out the log */
static void (*watch)(void);
static pthread_mutex_t restart_mutex = PTHREAD_MUTEX_INITIALIZER;
/* Two threads at once: the calls are then not noted by name. */
static bool concurrent;
static atomic_int inside;
static atomic_int most_inside;
static jmp_buf ended; /* a reset does not return */

static void called(const char *name)
{
    if (concurrent) {
        return;
    }
    (void)strncat(calls, name, sizeof calls - strlen(calls) - 1u);
}

bool crux_framework_retained_port_present(void)
{
    return true;
}

bool crux_framework_retained_port_read(uint8_t *buffer, size_t size)
{
    memcpy(buffer, bytes, size);
    return true;
}

bool crux_framework_retained_port_write(const uint8_t *buffer, size_t size)
{
    called("write ");
    memcpy(bytes, buffer, size);
    return true;
}

unsigned int crux_framework_retained_port_lock(void)
{
    return 0u;
}

void crux_framework_retained_port_unlock(unsigned int key)
{
    (void)key;
}

bool crux_framework_app_port_in_interrupt(void)
{
    return in_interrupt;
}

uint64_t crux_framework_supv_port_uptime_ms(void)
{
    return 42150u;
}

void crux_framework_app_port_lock_restart(void)
{
    (void)pthread_mutex_lock(&restart_mutex);
}

void crux_framework_app_port_unlock_restart(void)
{
    (void)pthread_mutex_unlock(&restart_mutex);
}

void crux_framework_app_port_reset_watch(void (*check)(void))
{
    watch = check;
    if (check != NULL) {
        check();
    }
}

bool crux_framework_supv_port_fault(boot_fault_reason_t *reason, char name[BOOT_NAME_SIZE])
{
    if (due == BOOT_FAULT_NONE) {
        return false;
    }
    *reason = due;
    (void)snprintf(name, BOOT_NAME_SIZE, "worker");
    return true;
}

bool crux_framework_control_stop_failed(void)
{
    return stop_failed;
}

void crux_framework_control_safe_state(void)
{
    called("safe_state ");
    if (due_at != BOOT_FAULT_NONE) {
        due = due_at;
    }
    if (concurrent) {
        const int now = atomic_fetch_add(&inside, 1) + 1;

        if (now > atomic_load(&most_inside)) {
            atomic_store(&most_inside, now);
        }
        (void)nanosleep(&(struct timespec){0, 50000000L}, NULL);
        (void)atomic_fetch_sub(&inside, 1);
    }
}

crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    CHECK(level <= CRUX_LOG_WARN);
    CHECK(strlen(tag) <= CRUX_LOG_TAG_MAX && strlen(text) <= CRUX_LOG_TEXT_MAX);
    called("log ");
    (void)snprintf(log_text, sizeof log_text, "%s: %s", tag, text);
    return CRUX_OK;
}

crux_status_t crux_system_reset(void)
{
    called("reset ");
    /* The real reset first writes out the log on the caller's stack, while the timer runs. */
    if (due_in_reset != BOOT_FAULT_NONE) {
        due = due_in_reset;
    }
    if (watch != NULL) {
        watch();
    }
    if (reset_refused) {
        return CRUX_ERR_IO;
    }
    longjmp(ended, 1);
}

static boot_region_t stored(void)
{
    boot_region_t region;

    memset(&region, 0, sizeof region);
    CHECK(crux_framework_boot_region_decode(bytes, &region));
    return region;
}

/* Startup step 1 of a boot of the image. */
static void step_1(uint32_t causes)
{
    crux_framework_recovery_boot(true, causes, IMAGE, 3u, 10u, NULL);
    calls[0] = '\0';
    log_text[0] = '\0';
}

/* Call it; true when the device was reset, false when the call returned a refusal. */
static bool restarts(const char *reason)
{
    if (setjmp(ended) == 0) {
        CHECK(crux_app_restart(reason) == CRUX_APP_ERR_REFUSED);
        return false;
    }
    /* The reset came under the restart lock; the next boot finds the lock free. */
    CHECK(pthread_mutex_unlock(&restart_mutex) == 0);
    return true;
}

/* Runs first: the state of recovery.c is that of a boot before step 1. */
static void test_a_call_before_step_1_is_refused_and_runs_nothing(void)
{
    calls[0] = '\0';
    CHECK(!restarts("supply"));
    CHECK(strcmp(calls, "") == 0);
}

static void test_a_call_in_an_interrupt_is_refused_and_runs_nothing(void)
{
    step_1(BOOT_CAUSE_PIN);
    in_interrupt = true;
    CHECK(!restarts("supply"));
    in_interrupt = false;
    CHECK(strcmp(calls, "") == 0);
    CHECK(stored().fault.reason == BOOT_FAULT_NONE);
}

static void test_the_record_comes_first_and_safe_state_before_the_reset(void)
{
    step_1(BOOT_CAUSE_PIN);
    CHECK(restarts("supply"));
    CHECK(strcmp(calls, "write safe_state log reset ") == 0);
    CHECK(strcmp(log_text, "framework: restart requested by the application: supply") == 0);
    const boot_region_t region = stored();

    CHECK(region.fault.reason == BOOT_FAULT_RESTART);
    CHECK(strcmp(region.fault.name, "supply") == 0);
    CHECK(region.fault.uptime_ms == 42150u);
    CHECK(region.fault.detail == 1u);
    char text[48];

    step_1(BOOT_CAUSE_SOFTWARE);
    crux_framework_recovery_last_fault_text(text, sizeof text);
    CHECK(strcmp(text, "restart supply 42150") == 0);
}

static void test_a_refused_reset_leaves_no_record(void)
{
    step_1(BOOT_CAUSE_POR);
    const boot_region_t before = stored();

    reset_refused = true;
    CHECK(!restarts("supply"));
    reset_refused = false;
    CHECK(strcmp(calls, "write safe_state log reset write log ") == 0);
    CHECK(strcmp(log_text, "framework: restart refused status=-5") == 0);
    CHECK(stored().fault.reason == BOOT_FAULT_NONE);
    CHECK(stored().fault.sequence == before.fault.sequence);
}

static void test_the_name_has_a_default_and_is_cut(void)
{
    step_1(BOOT_CAUSE_POR);
    CHECK(restarts(NULL));
    CHECK(strcmp(stored().fault.name, "application") == 0);
    CHECK(strcmp(log_text, "framework: restart requested by the application: application") == 0);
    step_1(BOOT_CAUSE_POR);
    CHECK(restarts(""));
    CHECK(strcmp(stored().fault.name, "application") == 0);
    step_1(BOOT_CAUSE_POR);
    CHECK(restarts("a name of more than fifteen bytes"));
    CHECK(strcmp(stored().fault.name, "a name of more ") == 0);
    CHECK(strcmp(log_text, "framework: restart requested by the application: a name of more ") ==
          0);
}

static void nothing_due(void)
{
    due = BOOT_FAULT_NONE;
    due_at = BOOT_FAULT_NONE;
    due_in_reset = BOOT_FAULT_NONE;
    stop_failed = false;
}

/* The supervisor finds a fault once per period. A restart before its next pass must not hide it. */
static void test_a_fault_that_waits_for_the_supervisor_is_recorded_first(void)
{
    static const boot_fault_reason_t reasons[] = {BOOT_FAULT_DEADLINE, BOOT_FAULT_CHANNEL,
                                                  BOOT_FAULT_STOP};

    for (size_t index = 0; index < sizeof reasons / sizeof reasons[0]; index++) {
        step_1(BOOT_CAUSE_POR);
        due = reasons[index];
        CHECK(restarts("supply"));
        nothing_due();
        CHECK(stored().fault.reason == reasons[index]);
        CHECK(strcmp(stored().fault.name, "worker") == 0);
        CHECK(stored().fault.uptime_ms == 42150u);
    }
}

/* The application thread has not handed its failed stop to the supervisor yet. */
static void test_a_failed_stop_is_recorded_first(void)
{
    step_1(BOOT_CAUSE_POR);
    stop_failed = true;
    CHECK(restarts("supply"));
    nothing_due();
    CHECK(stored().fault.reason == BOOT_FAULT_STOP);
    CHECK(strcmp(stored().fault.name, "app stop") == 0);
}

static void test_a_fault_that_comes_up_in_safe_state_replaces_the_restart(void)
{
    step_1(BOOT_CAUSE_POR);
    due_at = BOOT_FAULT_CHANNEL;
    CHECK(restarts("supply"));
    nothing_due();
    CHECK(stored().fault.reason == BOOT_FAULT_CHANNEL);
}

/* The last check of the caller has passed when the reset writes out the log. */
static void test_a_fault_that_comes_up_in_the_reset_replaces_the_restart(void)
{
    step_1(BOOT_CAUSE_POR);
    due_in_reset = BOOT_FAULT_CHANNEL;
    CHECK(restarts("supply"));
    nothing_due();
    CHECK(stored().fault.reason == BOOT_FAULT_CHANNEL);
    CHECK(strcmp(stored().fault.name, "worker") == 0);
    CHECK(strcmp(calls, "write safe_state log reset write ") == 0);
}

/* A refused reset ends the watch, and a fault that it found stays. */
static void test_a_refused_reset_ends_the_watch_and_keeps_its_fault(void)
{
    step_1(BOOT_CAUSE_POR);
    due_in_reset = BOOT_FAULT_DEADLINE;
    reset_refused = true;
    CHECK(!restarts("supply"));
    reset_refused = false;
    nothing_due();
    CHECK(watch == NULL);
    CHECK(stored().fault.reason == BOOT_FAULT_DEADLINE);
}

static void *restart_thread(void *argument)
{
    return crux_app_restart(argument) == CRUX_APP_ERR_REFUSED ? argument : NULL;
}

/* Two threads ask at once, and both resets are refused: safe_state runs for one after the other. */
static void test_two_restarts_do_not_run_at_the_same_time(void)
{
    char first[] = "first";
    char second[] = "second";
    pthread_t threads[2];
    void *results[2] = {NULL, NULL};

    step_1(BOOT_CAUSE_POR);
    concurrent = true;
    reset_refused = true;
    CHECK(pthread_create(&threads[0], NULL, restart_thread, first) == 0);
    CHECK(pthread_create(&threads[1], NULL, restart_thread, second) == 0);
    CHECK(pthread_join(threads[0], &results[0]) == 0);
    CHECK(pthread_join(threads[1], &results[1]) == 0);
    concurrent = false;
    reset_refused = false;
    CHECK(results[0] == first && results[1] == second);
    CHECK(atomic_load(&most_inside) == 1);
    CHECK(stored().fault.reason == BOOT_FAULT_NONE);
}

/* The framework's own restart after an alarm that lasts (alarm_reset.h) leaves the same record, and
 * its line does not name the application. */
static void test_a_restart_after_an_alarm_leaves_the_record_of_a_restart(void)
{
    char text[48];

    step_1(BOOT_CAUSE_POR);
    if (setjmp(ended) == 0) {
        crux_framework_restart_after_alarm("alarm ssh");
        CHECK(false);
    }
    CHECK(pthread_mutex_unlock(&restart_mutex) == 0);
    CHECK(strcmp(calls, "write safe_state log reset ") == 0);
    CHECK(strcmp(log_text, "framework: restart after an alarm: alarm ssh") == 0);
    CHECK(stored().fault.reason == BOOT_FAULT_RESTART);
    step_1(BOOT_CAUSE_SOFTWARE);
    crux_framework_recovery_last_fault_text(text, sizeof text);
    CHECK(strcmp(text, "restart alarm ssh 42150") == 0);
}

int main(void)
{
    test_a_call_before_step_1_is_refused_and_runs_nothing();
    test_a_call_in_an_interrupt_is_refused_and_runs_nothing();
    test_the_record_comes_first_and_safe_state_before_the_reset();
    test_a_refused_reset_leaves_no_record();
    test_the_name_has_a_default_and_is_cut();
    test_a_fault_that_waits_for_the_supervisor_is_recorded_first();
    test_a_failed_stop_is_recorded_first();
    test_a_fault_that_comes_up_in_safe_state_replaces_the_restart();
    test_a_fault_that_comes_up_in_the_reset_replaces_the_restart();
    test_a_refused_reset_ends_the_watch_and_keeps_its_fault();
    test_two_restarts_do_not_run_at_the_same_time();
    test_a_restart_after_an_alarm_leaves_the_record_of_a_restart();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
