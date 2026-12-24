/* SPDX-License-Identifier: Apache-2.0 */

/* The restart that an application asks for (crux_app_restart() of <crux/app.h>) over the real
 * recovery.c, with the ports, the log and Crux System faked in this file: the order of the record,
 * safe_state and the reset, and what a refusal leaves. The fakes note each call by name. */

#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/app.h>
#include <crux/logging.h>
#include <crux/status.h>
#include <crux/system.h>

#include "app_port.h"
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
static jmp_buf ended; /* a reset does not return */

static void called(const char *name)
{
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

void crux_framework_control_safe_state(void)
{
    called("safe_state ");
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

int main(void)
{
    test_a_call_before_step_1_is_refused_and_runs_nothing();
    test_a_call_in_an_interrupt_is_refused_and_runs_nothing();
    test_the_record_comes_first_and_safe_state_before_the_reset();
    test_a_refused_reset_leaves_no_record();
    test_the_name_has_a_default_and_is_cut();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
