/* SPDX-License-Identifier: Apache-2.0 */

/* What a start does with the reset record (reset_report.h): the lines, the event and its mark, the
 * status text, and the guard of the volume, over the real record. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/logging.h>
#include <crux/security_event.h>

#include "framework_events.h"
#include "framework_status.h"
#include "reset_port.h"
#include "reset_record.h"
#include "reset_report.h"
#include "storage_port.h"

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

static uint8_t medium[RESET_RECORD_COPIES][RESET_RECORD_SIZE];
static bool write_fails[RESET_RECORD_COPIES];
static unsigned record_writes;
static uint32_t uptime;

bool crux_framework_reset_port_read(unsigned copy, uint8_t *data, size_t size)
{
    memcpy(data, medium[copy], size);
    return true;
}

bool crux_framework_reset_port_write(unsigned copy, const uint8_t *data, size_t size)
{
    if (write_fails[copy]) {
        return false;
    }
    record_writes++;
    memcpy(medium[copy], data, size);
    return true;
}

uint32_t crux_framework_reset_port_uptime(void)
{
    return uptime;
}

static char log_text[1000];

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the contract fixes this signature.
crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    (void)level;
    (void)tag;
    const size_t used = strlen(log_text);

    CHECK(strlen(text) < CRUX_LOG_TEXT_MAX);
    (void)snprintf(&log_text[used], sizeof log_text - used, "%s\n", text);
    return CRUX_OK;
}

static bool logged(const char *text)
{
    return strstr(log_text, text) != NULL;
}

/* The security events: a ring that hands an event to the log when time passes. */
static unsigned events;
static crux_security_event_t last_event;
static char last_subject[64];
static bool ring_full;
static bool drain_hangs;
static crux_security_event_stats_t stats;

void crux_security_event_emit(const crux_security_event_t *event)
{
    if (ring_full) {
        stats.dropped++;
        return;
    }
    events++;
    stats.emitted++;
    last_event = *event;
    (void)snprintf(last_subject, sizeof last_subject, "%s", event->subject);
    /* The mark is not there yet. */
    reset_record_t record;

    crux_framework_reset_get(&record);
    CHECK(!record.reported);
}

crux_status_t crux_security_event_get_stats(crux_security_event_stats_t *out)
{
    *out = stats;
    return CRUX_OK;
}

void crux_framework_reset_port_msleep(uint32_t ms)
{
    uptime += ms;
    if (!drain_hangs) {
        stats.delivered = stats.emitted;
    }
}

/* The volume. */
static bool volume_mounts;
static unsigned mounts;
static unsigned formats;

storage_port_status_t crux_framework_storage_port_mount(storage_port_policy_t policy)
{
    mounts++;
    if (volume_mounts) {
        return STORAGE_PORT_OK;
    }
    if (policy == STORAGE_PORT_FORMAT_ON_FAILED_MOUNT) {
        reset_record_t copies[RESET_RECORD_COPIES];
        uint32_t sequence;

        /* Both copies are on the medium before the format. */
        for (unsigned copy = 0; copy < RESET_RECORD_COPIES; copy++) {
            CHECK(crux_framework_reset_decode(medium[copy], copy, &copies[copy], &sequence));
            CHECK(copies[copy].state == RESET_STATE_PREPARED);
        }
        formats++;
        volume_mounts = true;
        return STORAGE_PORT_OK;
    }
    return STORAGE_PORT_ERR_MOUNT;
}

static void place(unsigned copy, const reset_record_t *record, uint32_t sequence)
{
    crux_framework_reset_encode(copy, record, sequence, medium[copy]);
}

static void place_both(const reset_record_t *record)
{
    place(0u, record, 8u);
    place(1u, record, 8u);
}

/* A start of the device: what is on the medium stays. */
static int start(void)
{
    memset(write_fails, 0, sizeof write_fails);
    memset(&stats, 0, sizeof stats);
    log_text[0] = '\0';
    record_writes = 0u;
    events = 0u;
    mounts = 0u;
    formats = 0u;
    ring_full = false;
    drain_hangs = false;
    volume_mounts = true;
    return crux_framework_reset_record_step();
}

static bool status_is(const char *expected)
{
    char text[64];

    crux_framework_status_reset(text, sizeof text);
    if (strcmp(text, expected) != 0) {
        printf("status \"%s\", not \"%s\"\n", text, expected);
        return false;
    }
    return true;
}

static reset_record_t reset(reset_state_t state, reset_source_t source, reset_result_t result)
{
    return (reset_record_t){.state = state,
                            .operation = RESET_OPERATION_RESET,
                            .source = source,
                            .result = result,
                            .number = 3u};
}

static void test_new_device(void)
{
    memset(medium, 0xff, sizeof medium);
    CHECK(start() == 0);
    CHECK(log_text[0] == '\0');
    CHECK(status_is("none"));
    crux_framework_reset_report();
    CHECK(events == 0u);
}

/* One line and one event for each way to end, then never again. */
static void test_report(void)
{
    static const struct {
        reset_state_t state;
        reset_source_t source;
        reset_result_t result;
        const char *status;
        const char *subject;
        crux_security_event_result_t event_result;
    } cases[] = {
        {RESET_STATE_ENDED, RESET_SOURCE_INPUT, RESET_RESULT_DONE, "reset 3 by input done",
         "reset:input:done", CRUX_SECURITY_EVENT_OK},
        {RESET_STATE_ENDED, RESET_SOURCE_COMMAND, RESET_RESULT_FAILED, "reset 3 by command failed",
         "reset:command:failed", CRUX_SECURITY_EVENT_FAILED},
        {RESET_STATE_STARTED, RESET_SOURCE_INPUT, RESET_RESULT_NONE,
         "reset 3 by input not-finished", "reset:input:not-finished", CRUX_SECURITY_EVENT_FAILED},
    };

    for (size_t index = 0; index < sizeof cases / sizeof cases[0]; index++) {
        const reset_record_t record =
            reset(cases[index].state, cases[index].source, cases[index].result);

        place_both(&record);
        CHECK(start() == 0);
        CHECK(status_is(cases[index].status));
        CHECK(logged(cases[index].status));
        CHECK(record_writes == 0u);
        crux_framework_reset_report();
        CHECK(events == 1u);
        CHECK((uint32_t)last_event.id == FRAMEWORK_EVENT_RESET_REPORTED);
        CHECK(last_event.result == cases[index].event_result);
        CHECK(strcmp(last_subject, cases[index].subject) == 0);
        CHECK(record_writes == RESET_RECORD_COPIES);

        CHECK(start() == 0);
        CHECK(log_text[0] == '\0');
        CHECK(status_is(cases[index].status));
        crux_framework_reset_report();
        CHECK(events == 0u && record_writes == 0u);
    }
}

/* An event that Crux did not take, or not hand on in time, comes again at the next start. */
static void test_report_repeats(void)
{
    const reset_record_t record = reset(RESET_STATE_ENDED, RESET_SOURCE_INPUT, RESET_RESULT_DONE);

    place_both(&record);
    CHECK(start() == 0);
    ring_full = true;
    crux_framework_reset_report();
    CHECK(record_writes == 0u);

    CHECK(start() == 0);
    drain_hangs = true;
    const uint32_t before = uptime;

    crux_framework_reset_report();
    CHECK(events == 1u && record_writes == 0u);
    CHECK(uptime - before <= RESET_REPORT_WAIT_MS + 50u);

    /* The mark fails: the event comes again too. */
    CHECK(start() == 0);
    write_fails[0] = true;
    write_fails[1] = true;
    crux_framework_reset_report();
    CHECK(events == 1u);
    CHECK(start() == 0);
    crux_framework_reset_report();
    CHECK(events == 1u && record_writes == RESET_RECORD_COPIES);
    CHECK(start() == 0);
    crux_framework_reset_report();
    CHECK(events == 0u);
}

/* A copy that cannot be written again is said, and the volume is used. */
static void test_not_repaired(void)
{
    const reset_record_t newer = reset(RESET_STATE_ENDED, RESET_SOURCE_INPUT, RESET_RESULT_DONE);
    const reset_record_t older = reset(RESET_STATE_STARTED, RESET_SOURCE_INPUT, RESET_RESULT_NONE);

    (void)start();
    place(0u, &newer, 9u);
    place(1u, &older, 8u);
    log_text[0] = '\0';
    write_fails[1] = true;
    CHECK(crux_framework_reset_record_step() == 0);
    CHECK(logged("one copy of the reset record cannot be written"));
    CHECK(crux_framework_reset_mount(STORAGE_PORT_KEEP_VOLUME) == STORAGE_PORT_OK);
}

/* S5 to S7: said, and neither mounted nor formatted, whatever the image. */
static void refused(const char *line)
{
    CHECK(crux_framework_reset_record_step() == -1);
    CHECK(logged(line));
    volume_mounts = false;
    CHECK(crux_framework_reset_mount(STORAGE_PORT_KEEP_VOLUME) == STORAGE_PORT_ERR_RECORD);
    CHECK(crux_framework_reset_mount(STORAGE_PORT_FORMAT_ON_FAILED_MOUNT) ==
          STORAGE_PORT_ERR_RECORD);
    CHECK(mounts == 0u && formats == 0u);
    crux_framework_reset_report();
    CHECK(events == 0u && record_writes == 0u);
}

static void test_refused(void)
{
    const reset_record_t requested = {.state = RESET_STATE_REQUESTED,
                                      .operation = RESET_OPERATION_ERASE,
                                      .source = RESET_SOURCE_COMMAND,
                                      .number = 4u};
    const reset_record_t erased = {.state = RESET_STATE_ERASED,
                                   .operation = RESET_OPERATION_ERASE,
                                   .source = RESET_SOURCE_COMMAND,
                                   .result = RESET_RESULT_DONE,
                                   .number = 4u};

    place_both(&erased);
    (void)start();
    place_both(&requested);
    log_text[0] = '\0';
    refused("a full erase is open");
    CHECK(status_is("erase 4 by command open"));

    place_both(&erased);
    (void)start();
    memset(medium, 0x21, sizeof medium);
    log_text[0] = '\0';
    events = 0u;
    record_writes = 0u;
    refused("reset record damaged, service needed");
    CHECK(status_is("damaged"));

    place_both(&erased);
    (void)start();
    place(0u, &erased, 9u);
    place(1u, &requested, 8u);
    log_text[0] = '\0';
    write_fails[1] = true;
    refused("the older copy of the reset record cannot be replaced, service needed");
    CHECK(status_is("older copy not replaced"));
}

/* The guard in an image that keeps its volume, and in one that prepares a device. */
static void test_mount(void)
{
    memset(medium, 0xff, sizeof medium);
    CHECK(start() == 0);
    CHECK(crux_framework_reset_mount(STORAGE_PORT_KEEP_VOLUME) == STORAGE_PORT_OK);
    CHECK(mounts == 1u);
    volume_mounts = false;
    CHECK(crux_framework_reset_mount(STORAGE_PORT_KEEP_VOLUME) == STORAGE_PORT_ERR_MOUNT);
    CHECK(formats == 0u);

    /* A volume that mounts is not formatted, and the record stays. */
    CHECK(start() == 0);
    CHECK(crux_framework_reset_mount(STORAGE_PORT_FORMAT_ON_FAILED_MOUNT) == STORAGE_PORT_OK);
    CHECK(formats == 0u && record_writes == 0u);

    /* The fake volume checks that the record says "prepared" when the format comes. */
    volume_mounts = false;
    CHECK(crux_framework_reset_mount(STORAGE_PORT_FORMAT_ON_FAILED_MOUNT) == STORAGE_PORT_OK);
    CHECK(formats == 1u && record_writes == RESET_RECORD_COPIES);
    CHECK(start() == 0);
    CHECK(status_is("prepared"));

    /* Without that record there is no format. */
    memset(medium, 0xff, sizeof medium);
    CHECK(start() == 0);
    volume_mounts = false;
    for (unsigned copy = 0; copy < RESET_RECORD_COPIES; copy++) {
        memset(write_fails, 0, sizeof write_fails);
        write_fails[copy] = true;
        CHECK(crux_framework_reset_mount(STORAGE_PORT_FORMAT_ON_FAILED_MOUNT) ==
              STORAGE_PORT_ERR_RECORD);
        CHECK(formats == 0u);
    }
    CHECK(logged("not formatted"));
}

/* Before the check nothing may touch the volume. The first test, because a check stays. */
static void test_unread(void)
{
    volume_mounts = true;
    CHECK(crux_framework_reset_mount(STORAGE_PORT_KEEP_VOLUME) == STORAGE_PORT_ERR_RECORD);
    CHECK(mounts == 0u);
}

int main(void)
{
    test_unread();
    test_new_device();
    test_report();
    test_report_repeats();
    test_not_repaired();
    test_refused();
    test_mount();
    printf("reset report: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
