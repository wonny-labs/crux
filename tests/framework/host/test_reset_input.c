/* SPDX-License-Identifier: Apache-2.0 */

/* The factory reset by the physical input (reset_input.h) with the real hold rule and the real
 * record, against an input, a clock, a record partition and an erase in the test. An image takes
 * one input and starts once, so each case runs in a process of its own (POSIX fork()). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <crux/framework.h>
#include <crux/logging.h>

#include "../../support/child_exit/child_exit.h"
#include "reset_input.h"
#include "reset_port.h"
#include "reset_record.h"

static int failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

/* The record partition. */
static uint8_t medium[RESET_RECORD_COPIES][RESET_RECORD_SIZE];
static bool record_works = true;
static unsigned record_writes;

bool crux_framework_reset_port_read(unsigned copy, uint8_t *data, size_t size)
{
    memcpy(data, medium[copy], size);
    return true;
}

bool crux_framework_reset_port_write(unsigned copy, const uint8_t *data, size_t size)
{
    if (!record_works) {
        return false;
    }
    record_writes++;
    memcpy(medium[copy], data, size);
    return true;
}

/* The clock, which only a wait or a slow input moves. */
static uint32_t uptime;

uint32_t crux_framework_reset_port_uptime(void)
{
    return uptime;
}

void crux_framework_reset_port_msleep(uint32_t ms)
{
    uptime += ms;
}

/* The log: the text of every line. */
static char log_text[2000];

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

/* The input and the indicator. */
static uint32_t released_at; /* active until this uptime */
static uint32_t read_takes;
static unsigned samples;
static crux_framework_reset_input_stage_t stages[8];
static size_t stage_count;
static int user;

static bool active(void *user_data)
{
    CHECK(user_data == &user);
    samples++;
    uptime += read_takes;
    return uptime < released_at;
}

static void show(crux_framework_reset_input_stage_t stage, void *user_data)
{
    CHECK(user_data == &user);
    if (stage_count < sizeof stages / sizeof stages[0]) {
        stages[stage_count] = stage;
    }
    stage_count++;
}

static const crux_framework_reset_input_t input = {active, show, &user};

#define SHOWN(...)                                                                                 \
    shown((const int[]){__VA_ARGS__}, sizeof((const int[]){__VA_ARGS__}) / sizeof(int))

static bool shown(const int *expected, size_t count)
{
    bool equal = stage_count == count;

    for (size_t index = 0; equal && index < count; index++) {
        equal = (int)stages[index] == expected[index];
    }
    return equal;
}

enum {
    HOLDING = CRUX_FRAMEWORK_RESET_INPUT_HOLDING,
    RELEASE = CRUX_FRAMEWORK_RESET_INPUT_RELEASE,
    CANCELLED = CRUX_FRAMEWORK_RESET_INPUT_CANCELLED,
    ERASING = CRUX_FRAMEWORK_RESET_INPUT_ERASING,
    DONE = CRUX_FRAMEWORK_RESET_INPUT_DONE,
    FAILED = CRUX_FRAMEWORK_RESET_INPUT_FAILED,
};

#define HOLD_MS (CONFIG_CRUX_FRAMEWORK_RESET_INPUT_HOLD_S * 1000u)
#define GOOD (HOLD_MS + 1000u)

/* The erase and the restart, in the order of the calls. */
static char order[16];
static bool ram_erased = true;
static bool volume_erased = true;
static bool whole_store;

static void did(char what)
{
    order[strlen(order)] = what;
}

static bool erase_ram(void)
{
    did('m');
    return ram_erased;
}

static bool erase_volume(bool whole)
{
    did('v');
    whole_store = whole;
    /* The start is in the record before anything is removed. */
    reset_record_t record;

    crux_framework_reset_get(&record);
    CHECK(record.state == RESET_STATE_STARTED || !record_works);
    CHECK(stages[stage_count - 1u] == CRUX_FRAMEWORK_RESET_INPUT_ERASING);
    return volume_erased;
}

static void restart(void)
{
    did('r');
    /* The result is stored and shown before the restart. */
    CHECK(stages[stage_count - 1u] == CRUX_FRAMEWORK_RESET_INPUT_DONE ||
          stages[stage_count - 1u] == CRUX_FRAMEWORK_RESET_INPUT_FAILED);
}

static const reset_input_port_t port = {false, erase_ram, erase_volume, restart};
static const reset_input_port_t port_prepared = {true, erase_ram, erase_volume, restart};

static reset_record_t recorded(void)
{
    reset_record_t record;
    bool repaired;

    record_works = true;
    CHECK(crux_framework_reset_check(&repaired) == RESET_VERDICT_CLOSED);
    crux_framework_reset_get(&record);
    return record;
}

/* The start of a device up to the storage step, with the input active until this uptime. */
static void start(uint32_t until)
{
    bool repaired;

    released_at = until;
    CHECK(crux_framework_reset_input_set(&input) == CRUX_FRAMEWORK_OK);
    CHECK(crux_framework_reset_check(&repaired) == RESET_VERDICT_CLOSED);
    record_writes = 0u;
    CHECK(crux_framework_reset_input_step() == 0);
}

/* What a copy holds. */
typedef struct {
    reset_state_t state;
    uint32_t sequence;
} slot_t;

static void place(unsigned copy, slot_t slot)
{
    const reset_record_t record = {.state = slot.state, .reported = true, .number = 3u};

    crux_framework_reset_encode(copy, &record, slot.sequence, medium[copy]);
}

static void case_set(void)
{
    crux_framework_reset_input_t wrong = input;

    CHECK(crux_framework_reset_input_set(NULL) == CRUX_FRAMEWORK_ERR_INVALID_DESCRIPTOR);
    wrong.active = NULL;
    CHECK(crux_framework_reset_input_set(&wrong) == CRUX_FRAMEWORK_ERR_INVALID_DESCRIPTOR);
    wrong = input;
    wrong.show = NULL;
    CHECK(crux_framework_reset_input_set(&wrong) == CRUX_FRAMEWORK_ERR_INVALID_DESCRIPTOR);
    CHECK(crux_framework_reset_input_set(&input) == CRUX_FRAMEWORK_OK);
    CHECK(crux_framework_reset_input_set(&input) == CRUX_FRAMEWORK_ERR_ALREADY_STARTED);
}

static void case_no_input(void)
{
    bool repaired;

    CHECK(crux_framework_reset_check(&repaired) == RESET_VERDICT_CLOSED);
    CHECK(crux_framework_reset_input_step() == -1);
    CHECK(logged("no input"));
    CHECK(crux_framework_reset_input_store(&port, true));
    crux_framework_reset_input_close();
    CHECK(order[0] == '\0');
    CHECK(crux_framework_reset_input_set(&input) == CRUX_FRAMEWORK_ERR_ALREADY_STARTED);
}

/* Not pressed: a short look, no line on the console and nothing on the indicator. */
static void case_idle(void)
{
    start(0u);
    CHECK(uptime <= 100u);
    CHECK(stage_count == 0u);
    CHECK(log_text[0] == '\0');
    CHECK(crux_framework_reset_input_store(&port, true));
    crux_framework_reset_input_close();
    CHECK(order[0] == '\0' && record_writes == 0u);
}

static void case_reset(void)
{
    start(GOOD);
    CHECK(SHOWN(HOLDING, RELEASE, ERASING));
    CHECK(logged("release the reset input now"));
    CHECK(!crux_framework_reset_input_store(&port, true));
    CHECK(strcmp(order, "mvr") == 0);
    CHECK(!whole_store);
    CHECK(SHOWN(HOLDING, RELEASE, ERASING, DONE));
    /* The test's restart returned, as a refused one does. */
    CHECK(logged("restart refused"));
    crux_framework_reset_input_close();
    CHECK(strcmp(order, "mvr") == 0);
    const reset_record_t record = recorded();

    CHECK(record.state == RESET_STATE_ENDED && record.source == RESET_SOURCE_INPUT);
    CHECK(record.result == RESET_RESULT_DONE && record.method == RESET_METHOD_ACCOUNTS);
    CHECK(record.number == 1u && !record.reported);
}

/* Stuck, and released too early: nothing changes. */
static void not_wanted(uint32_t until)
{
    start(until);
    CHECK(crux_framework_reset_input_store(&port, true));
    crux_framework_reset_input_close();
    CHECK(order[0] == '\0' && record_writes == 0u);
    CHECK(stages[stage_count - 1u] == CRUX_FRAMEWORK_RESET_INPUT_CANCELLED);
    CHECK(logged("nothing changed"));
}

static void case_stuck(void)
{
    not_wanted(UINT32_MAX);
    CHECK(SHOWN(HOLDING, RELEASE, CANCELLED));
    CHECK(uptime <= HOLD_MS + 5100u);
}

static void case_early(void)
{
    not_wanted(HOLD_MS / 2u);
    CHECK(SHOWN(HOLDING, CANCELLED));
}

/* A read that takes longer than the hold rule allows. */
static void case_slow_read(void)
{
    read_takes = 1000u;
    not_wanted(UINT32_MAX);
    CHECK(SHOWN(HOLDING, CANCELLED));
}

/* An unusable store: the whole store goes in an image that makes its own identity. */
static void case_unusable_store(void)
{
    start(GOOD);
    CHECK(!crux_framework_reset_input_store(&port, false));
    CHECK(strcmp(order, "mvr") == 0);
    CHECK(whole_store);
    CHECK(recorded().method == RESET_METHOD_STORE);
}

/* With a prepared identity nothing is removed, and the start goes on as without the input. */
static void case_unusable_prepared_store(void)
{
    start(GOOD);
    CHECK(crux_framework_reset_input_store(&port_prepared, false));
    CHECK(order[0] == '\0');
    CHECK(SHOWN(HOLDING, RELEASE, ERASING, FAILED));
    CHECK(logged("nothing removed"));
    const reset_record_t record = recorded();

    CHECK(record.state == RESET_STATE_ENDED && record.result == RESET_RESULT_FAILED);
    CHECK(record.method == RESET_METHOD_NONE);
}

/* A usable store in such an image is reset, and the identity stays. */
static void case_usable_prepared_store(void)
{
    start(GOOD);
    CHECK(!crux_framework_reset_input_store(&port_prepared, true));
    CHECK(strcmp(order, "mvr") == 0 && !whole_store);
}

/* The volume did not mount, so the storage step never came to the store. */
static void case_no_volume(void)
{
    start(GOOD);
    crux_framework_reset_input_close();
    CHECK(order[0] == '\0');
    CHECK(SHOWN(HOLDING, RELEASE, ERASING, FAILED));
    CHECK(logged("nothing removed"));
    CHECK(recorded().result == RESET_RESULT_FAILED && recorded().method == RESET_METHOD_NONE);
}

static void case_erase_fails(void)
{
    volume_erased = false;
    start(GOOD);
    CHECK(!crux_framework_reset_input_store(&port, true));
    CHECK(strcmp(order, "mvr") == 0);
    CHECK(SHOWN(HOLDING, RELEASE, ERASING, FAILED));
    CHECK(logged("repeat it"));
    CHECK(recorded().result == RESET_RESULT_FAILED);
}

/* RAM that stays does not block the erase, but the reset ends as failed. */
static void case_ram_stays(void)
{
    ram_erased = false;
    start(GOOD);
    CHECK(!crux_framework_reset_input_store(&port, true));
    CHECK(strcmp(order, "mvr") == 0);
    CHECK(SHOWN(HOLDING, RELEASE, ERASING, FAILED));
    CHECK(recorded().result == RESET_RESULT_FAILED);
}

/* A record that cannot be written does not block the recovery. */
static void case_record_fails(void)
{
    bool repaired;

    CHECK(crux_framework_reset_input_set(&input) == CRUX_FRAMEWORK_OK);
    CHECK(crux_framework_reset_check(&repaired) == RESET_VERDICT_CLOSED);
    record_works = false;
    released_at = GOOD;
    CHECK(crux_framework_reset_input_step() == 0);
    CHECK(logged("not recorded"));
    CHECK(!crux_framework_reset_input_store(&port, true));
    CHECK(strcmp(order, "mvr") == 0);
    CHECK(SHOWN(HOLDING, RELEASE, ERASING, DONE));
}

/* Without a closed record the input is not even read. */
static void ignored(void)
{
    bool repaired;

    CHECK(crux_framework_reset_input_set(&input) == CRUX_FRAMEWORK_OK);
    CHECK(crux_framework_reset_check(&repaired) != RESET_VERDICT_CLOSED);
    released_at = GOOD;
    CHECK(crux_framework_reset_input_step() == 0);
    CHECK(samples == 0u && record_writes == 0u);
    CHECK(SHOWN(FAILED));
    CHECK(logged("reset input ignored"));
    CHECK(crux_framework_reset_input_store(&port, true));
    crux_framework_reset_input_close();
    CHECK(order[0] == '\0' && stage_count == 1u);
}

static void case_open_erase(void)
{
    place(0u, (slot_t){RESET_STATE_REQUESTED, 4u});
    place(1u, (slot_t){RESET_STATE_REQUESTED, 4u});
    ignored();
}

static void case_damaged_record(void)
{
    memset(medium, 0x33, sizeof medium);
    ignored();
}

static void case_unsettled_record(void)
{
    place(0u, (slot_t){RESET_STATE_ERASED, 5u});
    place(1u, (slot_t){RESET_STATE_REQUESTED, 4u});
    record_works = false;
    ignored();
}

static void case_unread_record(void)
{
    CHECK(crux_framework_reset_input_set(&input) == CRUX_FRAMEWORK_OK);
    released_at = GOOD;
    CHECK(crux_framework_reset_input_step() == 0);
    CHECK(samples == 0u && SHOWN(FAILED));
}

/* The input works with every closed record. */
static void case_other_closed_records(void)
{
    place(0u, (slot_t){RESET_STATE_ERASED, 5u});
    place(1u, (slot_t){RESET_STATE_ERASED, 5u});
    start(GOOD);
    CHECK(!crux_framework_reset_input_store(&port, true));
    CHECK(strcmp(order, "mvr") == 0);
    CHECK(recorded().number == 4u);
}

static int run(void (*test)(void), const char *name)
{
    (void)fflush(stdout);
    const pid_t child = fork();

    if (child == 0) {
        test();
        (void)fflush(stdout);
        crux_test_child_exit(failures == 0 ? 0 : 1);
    }
    int status = 1;

    if (child < 0 || waitpid(child, &status, 0) != child || status != 0) {
        printf("FAIL case %s\n", name);
        return 1;
    }
    return 0;
}

#define RUN(name) run(case_##name, #name)

int main(void)
{
    const int failed = RUN(set) + RUN(no_input) + RUN(idle) + RUN(reset) + RUN(stuck) + RUN(early) +
                       RUN(slow_read) + RUN(unusable_store) + RUN(unusable_prepared_store) +
                       RUN(usable_prepared_store) + RUN(no_volume) + RUN(erase_fails) +
                       RUN(ram_stays) + RUN(record_fails) + RUN(open_erase) + RUN(damaged_record) +
                       RUN(unsettled_record) + RUN(unread_record) + RUN(other_closed_records);

    printf("reset input: 19 cases, %d failed\n", failed);
    return failed == 0 ? 0 : 1;
}
