/* SPDX-License-Identifier: Apache-2.0 */

/* The crash record as files (framework/src/crash_store.h), over the real crash_record.c and Crux
 * File's common layer on its in-memory fake (tests/file/fake_file.h). A start is a child process:
 * the volume and the RAM that a reset keeps are shared mappings, so a start can end at any change
 * of either, and the next one goes on with what is left. The program uses POSIX fork(). What a real
 * file system does is for the native_sim scenario tests/framework/crash_files. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../../support/child_exit/child_exit.h"
#include "crash_port.h"
#include "crash_store.h"
#include "fake_file.h"
#include "storage_port.h"
#include "storage_worker_port.h"

#include <crux/logging.h>

#define ROOT ((crux_file_root_t)STORAGE_PORT_CRASHES_ROOT)
#define AREA 2048u
#define UNIT 512u
#define NO_LIMIT UINT32_MAX
#define KEPT CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_FILES
/* The byte limit that the storage step gives the root (storage_mount.c). */
#define ROOT_BYTES ((uint64_t)CRASH_STORE_RECORDS_MAX * (AREA + CRASH_TEXT_SIZE))
#define STEPS_MAX 2000u

#ifdef CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP
#define KEEPS true
#else
#define KEEPS false
#endif

/* Shared by a start and by what checks it afterwards. */
static struct {
    uint8_t ram[AREA];
    uint32_t ram_writes;
    uint32_t ram_limit; /* writes of the RAM before the reset */
    bool ram_broken;
    size_t ram_readable; /* a read that ends behind this byte fails */
    int failures;
    int checks;
    char log[2048];
} *shared;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        shared->checks++;                                                                          \
        if (!(condition)) {                                                                        \
            shared->failures++;                                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

/* --- the ports --- */

static void reset_now(void)
{
    (void)fflush(stdout);
    crux_test_child_exit(0);
}

static bool ram_read(size_t offset, uint8_t *bytes, size_t size)
{
    CHECK(offset <= AREA && size <= AREA - offset);
    if (offset + size > shared->ram_readable) {
        return false;
    }
    memcpy(bytes, &shared->ram[offset], size);
    return true;
}

static bool ram_write(size_t offset, const uint8_t *bytes, size_t size)
{
    CHECK(offset <= AREA && size <= AREA - offset);
    if (shared->ram_broken) {
        return false;
    }
    if (shared->ram_writes == shared->ram_limit) {
        reset_now();
    }
    shared->ram_writes++;
    memcpy(&shared->ram[offset], bytes, size);
    return true;
}

static const crash_memory_t memory = {AREA, ram_read, ram_write};

const crash_memory_t *crux_framework_crash_port_memory(void)
{
    return &memory;
}

static uint32_t waited_ms;
static void (*during_wait)(void);

void crux_framework_worker_wait(uint32_t ms)
{
    waited_ms += ms;
    if (during_wait != NULL) {
        during_wait();
    }
}

crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    const size_t length = strlen(shared->log);

    (void)level;
    CHECK(strcmp(tag, "framework") == 0 && strlen(text) < CRUX_LOG_TEXT_MAX);
    (void)snprintf(&shared->log[length], sizeof shared->log - length, "%s\n", text);
    return CRUX_OK;
}

/* --- records and starts --- */

/* A crash of one kind: its place, its number and the bytes of its dump. */
typedef struct {
    uint32_t pc;
    uint32_t sequence;
    size_t dump;
} crash_t;

/* The link register of the next crashes: where the function that failed was called from. */
static uint32_t caller = 0x2001u;

static void crash(crash_t kind)
{
    crash_writer_t writer;
    crash_cause_t cause = {.reason = 25u,
                           .uptime_ms = 1000u * kind.sequence,
                           .sequence = kind.sequence,
                           .registers_valid = true,
                           .name = "worker",
                           .image = "commit-config"};
    uint8_t bytes[AREA];

    cause.registers[CRASH_REG_PC] = kind.pc;
    cause.registers[CRASH_REG_LR] = caller;
    for (size_t index = 0u; index < sizeof bytes; index++) {
        bytes[index] = (uint8_t)(index * 7u + kind.sequence);
    }
    (void)crux_framework_crash_begin(&writer, &memory);
    crux_framework_crash_put_cause(&writer, &cause);
    crux_framework_crash_put_dump(&writer, bytes, kind.dump);
    crux_framework_crash_end_dump(&writer);
}

static bool in_ram(crash_report_t *report)
{
    crux_framework_crash_read(&memory, report);
    return report->cause_valid;
}

static bool ram_is_blank(void)
{
    for (size_t at = 0u; at < AREA; at++) {
        if (shared->ram[at] != 0u) {
            return false;
        }
    }
    return true;
}

static void work_to_the_end(void)
{
    unsigned steps = 0u;

    while (crux_framework_crash_store_work()) {
        steps++;
        if (steps == STEPS_MAX) {
            CHECK(!"the work ends");
            return;
        }
    }
}

static void bind_root(void)
{
    crux_file_fake_unbind_all();
    CHECK(crux_file_fake_bind_root_limited(ROOT, "/vol/crashes", ROOT_BYTES, UNIT) == CRUX_FILE_OK);
}

/* One start of the device in a process of its own. */
static void start(void (*what)(void))
{
    shared->log[0] = '\0';
    (void)fflush(stdout);

    const pid_t child = fork();

    if (child == 0) {
        bind_root();
        what();
        reset_now();
    }
    int status = -1;
    /* Outside CHECK, which counts before it evaluates: the child counts in the same memory. */
    const bool ended = child > 0 && waitpid(child, &status, 0) == child;

    CHECK(ended && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    crux_file_fake_power_on();
    shared->ram_limit = NO_LIMIT;
}

static void blank_device(void)
{
    crux_file_fake_reset();
    memset(shared->ram, 0, sizeof shared->ram);
    shared->ram_writes = 0u;
    shared->ram_limit = NO_LIMIT;
    shared->ram_broken = false;
    shared->ram_readable = AREA;
    caller = 0x2001u;
    waited_ms = 0u;
}

static bool logged(const char *text)
{
    return strstr(shared->log, text) != NULL;
}

/* --- what is on the volume --- */

static const char *name_of(unsigned long number, const char *ending)
{
    static char name[32];

    (void)snprintf(name, sizeof name, "crash-%lu.%s", number, ending);
    return name;
}

static size_t read_file(const char *name, uint8_t *bytes, size_t size)
{
    crux_file_t *file = NULL;
    size_t length = 0u;

    if (crux_file_open_at(ROOT, name, CRUX_FILE_READ, &file) != CRUX_FILE_OK) {
        return 0u;
    }
    CHECK(crux_file_read(file, bytes, size, &length) == CRUX_FILE_OK);
    CHECK(crux_file_close(&file) == CRUX_FILE_OK);
    return length;
}

/* The record of that number is whole and is this crash. */
static bool holds(unsigned long number, crash_t kind)
{
    static uint8_t bytes[AREA];
    static uint8_t text[CRASH_TEXT_SIZE + 1u];
    crash_text_t wanted;
    crash_report_t report;
    const size_t length = read_file(name_of(number, "bin"), bytes, sizeof bytes);
    const size_t text_length = read_file(name_of(number, "txt"), text, CRASH_TEXT_SIZE);
    uint8_t ram[AREA];

    text[text_length] = '\0';
    if (length != CRASH_DUMP_AT + kind.dump || text_length == 0u) {
        return false;
    }
    /* The record reads from the file as it does from the RAM. */
    memcpy(ram, shared->ram, sizeof ram);
    memset(shared->ram, 0, sizeof shared->ram);
    memcpy(shared->ram, bytes, length);
    crux_framework_crash_read(&memory, &report);
    memcpy(shared->ram, ram, sizeof ram);
    if (!report.cause_valid) {
        return false;
    }
    crux_framework_crash_text(&report, &wanted);
    return report.cause.sequence == kind.sequence && report.dump_valid == (kind.dump > 0u) &&
           report.dump_stored == kind.dump && report.cause.registers[CRASH_REG_PC] == kind.pc &&
           strcmp((const char *)text, wanted.text) == 0;
}

static bool absent(unsigned long number)
{
    return !crux_file_fake_exists(ROOT, name_of(number, "bin")) &&
           !crux_file_fake_exists(ROOT, name_of(number, "txt"));
}

/* Each check of files runs in a process of its own too, so that the parent never opens one. */
static struct {
    unsigned long number;
    crash_t kind;
} asked;

static void check_holds(void)
{
    CHECK(holds(asked.number, asked.kind));
}

#define EXPECT_STORED(at, ...)                                                                     \
    do {                                                                                           \
        const int before = shared->failures;                                                       \
        asked.number = (at);                                                                       \
        asked.kind = (crash_t)__VA_ARGS__;                                                         \
        start(check_holds);                                                                        \
        if (shared->failures != before) {                                                          \
            printf("  from %s:%d\n", __FILE__, __LINE__);                                          \
        }                                                                                          \
    } while (0)

/* --- the cases --- */

static void a_record_becomes_two_files(void)
{
    blank_device();
    crash((crash_t){0x1000u, 1u, 700u});
    start(work_to_the_end);
    CHECK(logged("crash record stored as crash-1.bin"));
    CHECK(ram_is_blank() == KEEPS);
    CHECK(crux_framework_crash_attempts(&memory) == 0u);
    EXPECT_STORED(1u, {0x1000u, 1u, 700u});
    /* The next start has nothing to do, or finds what it has stored. */
    start(work_to_the_end);
    CHECK(!logged("stored as"));
    CHECK(absent(2u));
}

static void without_a_record_the_volume_is_only_read(void)
{
    blank_device();
    start(work_to_the_end);
    CHECK(crux_file_fake_mutations() == 0u && shared->ram_writes == 0u && shared->log[0] == '\0');
}

static void a_record_without_a_dump_is_stored_too(void)
{
    blank_device();
    crash((crash_t){0x1000u, 1u, 0u});
    shared->ram[28] = 0u; /* the mark of the dump */
    start(work_to_the_end);
    CHECK(logged("crash record stored as crash-1.bin"));
    EXPECT_STORED(1u, {0x1000u, 1u, 0u});
}

static void a_full_area_is_stored_whole(void)
{
    blank_device();
    crash((crash_t){0x1000u, 1u, AREA - CRASH_DUMP_AT});
    start(work_to_the_end);
    EXPECT_STORED(1u, {0x1000u, 1u, AREA - CRASH_DUMP_AT});
}

static void of_one_place_two_records_stay(void)
{
    crash_report_t report;

    blank_device();
    for (uint32_t sequence = 1u; sequence <= 3u; sequence++) {
        crash((crash_t){0x1000u, sequence, 100u});
        start(work_to_the_end);
    }
    CHECK(logged("crash record not stored: 2 of the same place are"));
    CHECK(in_ram(&report) && report.cause.sequence == 3u && report.dump_valid);
    CHECK(crux_framework_crash_attempts(&memory) == 0u);
    CHECK(absent(3u));
    /* Another place is stored. */
    crash((crash_t){0x2000u, 4u, 100u});
    start(work_to_the_end);
    EXPECT_STORED(1u, {0x1000u, 1u, 100u});
    EXPECT_STORED(2u, {0x1000u, 2u, 100u});
    EXPECT_STORED(3u, {0x2000u, 4u, 100u});
}

/* Every damaged stack canary has the program counter of one function of Zephyr, and its caller
 * tells which function failed. */
static void the_caller_is_part_of_the_place(void)
{
    blank_device();
    for (uint32_t sequence = 1u; sequence <= KEPT; sequence++) {
        caller = 0x2001u + 0x100u * sequence;
        crash((crash_t){0x1000u, sequence, 100u});
        start(work_to_the_end);
        CHECK(logged("crash record stored as crash-"));
        EXPECT_STORED(sequence, {0x1000u, sequence, 100u});
    }
    /* One caller still has two at most. */
    crash((crash_t){0x1000u, 8u, 100u});
    start(work_to_the_end);
    CHECK(logged("crash record stored as crash-"));
    crash((crash_t){0x1000u, 9u, 100u});
    start(work_to_the_end);
    CHECK(logged("crash record not stored: 2 of the same place are stored"));
}

static void the_newest_record_replaces_the_oldest(void)
{
    blank_device();
    for (uint32_t sequence = 1u; sequence <= KEPT + 2u; sequence++) {
        crash((crash_t){0x1000u * sequence, sequence, 100u});
        start(work_to_the_end);
        CHECK(logged("stored as"));
    }
    CHECK(absent(1u) && absent(2u));
    for (uint32_t sequence = 3u; sequence <= KEPT + 2u; sequence++) {
        EXPECT_STORED(sequence, {0x1000u * sequence, sequence, 100u});
    }
}

/* Records 1 to count, each of a place of its own. */
static void fill(uint32_t count)
{
    for (uint32_t sequence = 1u; sequence <= count; sequence++) {
        crash((crash_t){0x1000u * sequence, sequence, 100u});
        start(work_to_the_end);
    }
    memset(shared->ram, 0, sizeof shared->ram);
}

static void a_failed_write_costs_no_record(void)
{
    static const struct {
        crux_file_fake_op_t op;
        unsigned skip;
        crux_file_result_t result;
        const char *line;
    } faults[] = {
        {CRUX_FILE_FAKE_OPEN, KEPT, CRUX_FILE_ERR_IO, "result=-8"}, /* after the texts there are */
        {CRUX_FILE_FAKE_WRITE, 0u, CRUX_FILE_ERR_NO_SPACE, "volume full"},
        {CRUX_FILE_FAKE_WRITE, 1u, CRUX_FILE_ERR_IO, "result=-8"},
        {CRUX_FILE_FAKE_WRITE, 2u, CRUX_FILE_ERR_NO_SPACE, "volume full"}, /* the text */
        {CRUX_FILE_FAKE_SYNC, 0u, CRUX_FILE_ERR_IO, "result=-8"},
        {CRUX_FILE_FAKE_SYNC, 1u, CRUX_FILE_ERR_IO, "result=-8"},
        {CRUX_FILE_FAKE_CLOSE, KEPT, CRUX_FILE_ERR_IO, "result=-8"},
    };

    for (size_t index = 0u; index < sizeof faults / sizeof faults[0]; index++) {
        crash_report_t report;

        blank_device();
        fill(KEPT);
        crash((crash_t){0x9000u, 9u, 100u});
        crux_file_fake_fail(faults[index].op, faults[index].skip, faults[index].result);
        start(work_to_the_end);
        CHECK(logged("crash record not stored, it stays in RAM: "));
        CHECK(logged(faults[index].line));
        CHECK(in_ram(&report) && report.dump_valid);
        CHECK(crux_framework_crash_attempts(&memory) == 0u);
        CHECK(absent(KEPT + 1u));
        for (uint32_t sequence = 1u; sequence <= KEPT; sequence++) {
            EXPECT_STORED(sequence, {0x1000u * sequence, sequence, 100u});
        }
        /* The next start stores it. */
        start(work_to_the_end);
        EXPECT_STORED(KEPT + 1u, {0x9000u, 9u, 100u});
        CHECK(absent(1u));
    }
}

static void what_the_medium_lost_is_not_stored(void)
{
    crash_report_t report;

    blank_device();
    crash((crash_t){0x1000u, 1u, 700u});
    crux_file_fake_drop_writes(true);
    start(work_to_the_end);
    crux_file_fake_drop_writes(false);
    CHECK(logged("not stored"));
    CHECK(in_ram(&report) && report.dump_valid);
    CHECK(absent(1u));
}

/* One byte that differs between the file and the RAM. */
static void change_one_byte(void)
{
    shared->ram[CRASH_DUMP_AT + 600u] ^= 1u;
}

static void work_with_a_difference(void)
{
    crux_file_fake_on_call(CRUX_FILE_FAKE_SYNC, 0u, change_one_byte);
    work_to_the_end();
}

static void a_file_that_differs_from_the_ram_is_not_stored(void)
{
    blank_device();
    crash((crash_t){0x1000u, 1u, 700u});
    start(work_with_a_difference);
    CHECK(logged("crash record not stored, it stays in RAM: storage result=-8"));
    CHECK(absent(1u) && !ram_is_blank());
}

static void lose_what_follows(void)
{
    crux_file_fake_drop_writes(true);
}

static void work_with_a_lost_text(void)
{
    crux_file_fake_on_call(CRUX_FILE_FAKE_WRITE, 3u, lose_what_follows); /* after three pieces */
    work_to_the_end();
}

static void a_text_that_the_medium_lost_leaves_no_record(void)
{
    blank_device();
    crash((crash_t){0x1000u, 1u, 700u});
    start(work_with_a_lost_text);
    crux_file_fake_drop_writes(false);
    CHECK(logged("crash record not stored, it stays in RAM: storage result=-8"));
    CHECK(absent(1u) && !ram_is_blank());
}

static void make_the_ram_unreadable(void)
{
    shared->ram_readable = CRASH_DUMP_AT + 512u;
}

static void work_with_ram_that_fails(void)
{
    crux_file_fake_on_call(CRUX_FILE_FAKE_OPEN, 0u, make_the_ram_unreadable);
    work_to_the_end();
}

/* The part before is written and reads back well, but it is not the record. */
static void a_ram_that_reads_in_part_is_not_stored(void)
{
    blank_device();
    crash((crash_t){0x1000u, 1u, 700u});
    start(work_with_ram_that_fails);
    shared->ram_readable = AREA;
    CHECK(logged("crash record not stored, it stays in RAM: storage result=-8"));
    CHECK(absent(1u) && !ram_is_blank());
}

/* The volume cuts the record to what the RAM still reads: its file is short, and so is the RAM. */
static void cut_the_file(void)
{
    static uint8_t bytes[CRASH_DUMP_AT + 512u];
    crux_file_t *file = NULL;
    size_t length = 0u;

    memcpy(bytes, shared->ram, sizeof bytes);
    CHECK(crux_file_open_at(ROOT, "crash-1.bin", CRUX_FILE_CREATE_REPLACE, &file) == CRUX_FILE_OK);
    CHECK(crux_file_write(file, bytes, sizeof bytes, &length) == CRUX_FILE_OK);
    CHECK(crux_file_close(&file) == CRUX_FILE_OK);
    make_the_ram_unreadable();
}

static void work_with_two_faults(void)
{
    crux_file_fake_on_call(CRUX_FILE_FAKE_OPEN, 1u, cut_the_file); /* the open for the compare */
    work_to_the_end();
}

static void a_file_and_a_ram_that_end_together_are_not_the_record(void)
{
    blank_device();
    crash((crash_t){0x1000u, 1u, 700u});
    start(work_with_two_faults);
    shared->ram_readable = AREA;
    CHECK(logged("crash record not stored, it stays in RAM: storage result=-8"));
    CHECK(absent(1u) && !ram_is_blank());
}

static void work_without_a_root(void)
{
    crux_file_fake_unbind_all();
    work_to_the_end();
}

static void without_the_volume_the_ram_keeps_it(void)
{
    crash_report_t report;

    blank_device();
    crash((crash_t){0x1000u, 1u, 100u});
    start(work_without_a_root);
    CHECK(logged("crash record not stored, it stays in RAM: no storage"));
    CHECK(in_ram(&report) && report.dump_valid);
    CHECK(crux_framework_crash_attempts(&memory) == 0u);
}

/* The state after any reset: every record on the volume with a text is whole, and none is lost. */
static void check_after_a_reset(uint32_t point)
{
    const int before = shared->failures;
    crash_report_t report;

    start(work_to_the_end);
    CHECK(in_ram(&report) != KEEPS);
    CHECK(crux_framework_crash_attempts(&memory) == 0u);
    CHECK(absent(1u));
    for (uint32_t sequence = 2u; sequence <= KEPT; sequence++) {
        EXPECT_STORED(sequence, {0x1000u * sequence, sequence, 100u});
    }
    /* The number depends on whether the first try left something behind. */
    const bool first = crux_file_fake_exists(ROOT, name_of(KEPT + 1u, "txt"));
    const unsigned long number = first ? KEPT + 1u : KEPT + 2u;

    EXPECT_STORED(number, {0x9000u, 9u, 700u});
    CHECK(absent(first ? KEPT + 2u : KEPT + 1u));
    if (shared->failures != before) {
        printf("  after the reset at change %lu\n", (unsigned long)point);
    }
}

static void a_reset_at_any_change_loses_nothing(void)
{
    /* On a medium that keeps a file at a sync, and on one that takes each sector at once. */
    for (size_t unit = 0u; unit <= UNIT; unit += UNIT) {
        uint32_t changes = 0u;
        uint32_t ram_changes = 0u;

        for (uint32_t point = 0u; point == 0u || point <= changes + ram_changes; point++) {
            blank_device();
            fill(KEPT);
            crash((crash_t){0x9000u, 9u, 700u});
            crux_file_fake_write_through(unit);

            const uint32_t files_before = crux_file_fake_mutations();
            const uint32_t ram_before = shared->ram_writes;

            if (point > 0u && point <= changes) {
                crux_file_fake_cut_after(point - 1u, reset_now);
            } else if (point > changes) {
                shared->ram_limit = ram_before + point - changes - 1u;
            }
            start(work_to_the_end);
            if (point == 0u) {
                changes = crux_file_fake_mutations() - files_before;
                ram_changes = shared->ram_writes - ram_before;
                CHECK(changes > 5u && ram_changes >= 2u);
            }
            check_after_a_reset(point);
        }
    }
}

static void crash_in_the_store(void)
{
    const unsigned writes = crux_file_fake_calls(CRUX_FILE_FAKE_WRITE);

    while (crux_framework_crash_store_work()) {
        if (crux_file_fake_calls(CRUX_FILE_FAKE_WRITE) > writes) {
            crash((crash_t){0x5000u, 20u, 300u});
            reset_now();
        }
    }
}

static void a_store_that_crashes_ends(void)
{
    crash_report_t report;

    blank_device();
    crash((crash_t){0x1000u, 1u, 300u});
    for (unsigned attempt = 1u; attempt <= CRASH_STORE_ATTEMPTS; attempt++) {
        start(crash_in_the_store);
        CHECK(crux_framework_crash_attempts(&memory) == attempt);
    }
    start(crash_in_the_store);
    CHECK(logged("crash record not stored after 2 attempts, dump erased"));
    CHECK(in_ram(&report) && !report.dump_valid && report.cause.registers[CRASH_REG_PC] == 0x5000u);
    CHECK(crux_framework_crash_attempts(&memory) == 0u);
    CHECK(absent(1u));

    /* The cause alone is tried again, and then goes too. */
    for (unsigned attempt = 1u; attempt <= CRASH_STORE_ATTEMPTS; attempt++) {
        CHECK(crux_framework_crash_set_attempts(&memory, attempt));
    }
    start(work_to_the_end);
    CHECK(logged("crash record not stored after 2 attempts, erased"));
    CHECK(ram_is_blank());
}

static void what_cannot_be_counted_is_not_tried(void)
{
    blank_device();
    crash((crash_t){0x1000u, 1u, 100u});
    shared->ram_broken = true;
    start(work_to_the_end);
    CHECK(logged("crash record not stored, it stays in RAM: "));
    CHECK(crux_file_fake_mutations() == 0u);
}

typedef struct {
    const char *name;
    const char *text;
} strange_t;

static void add_file(strange_t strange)
{
    crux_file_t *file = NULL;
    size_t written = 0u;

    CHECK(crux_file_open_at(ROOT, strange.name, CRUX_FILE_CREATE_REPLACE, &file) == CRUX_FILE_OK);
    CHECK(crux_file_write(file, strange.text, strlen(strange.text), &written) == CRUX_FILE_OK);
    CHECK(crux_file_close(&file) == CRUX_FILE_OK);
}

static void leave_strange_files(void)
{
    add_file((strange_t){"crash-3.bin", "no text"});
    add_file((strange_t){"crash-4.bin", "cut text"});
    add_file((strange_t){"crash-4.txt", "crux crash record 1\nreason=1"});
    add_file((strange_t){"crash-5.txt", "crux crash record 1\nend\n"}); /* no record beside it */
    add_file((strange_t){"notes.txt", "of someone"});
    add_file((strange_t){"crash-.bin", "no number"});
    add_file((strange_t){"crash-07.bin", "not a number of ours"});
    add_file((strange_t){"crash-6.bin.old", "another ending"});
    add_file((strange_t){"crash-1234567890.bin", "too large"});
}

static void only_unfinished_records_are_removed(void)
{
    static const char *const stay[] = {"notes.txt", "crash-.bin", "crash-07.bin", "crash-6.bin.old",
                                       "crash-1234567890.bin"};

    blank_device();
    start(leave_strange_files);
    crash((crash_t){0x1000u, 1u, 100u});
    start(work_to_the_end);
    CHECK(absent(3u) && absent(4u) && absent(5u));
    for (size_t index = 0u; index < sizeof stay / sizeof stay[0]; index++) {
        CHECK(crux_file_fake_exists(ROOT, stay[index]));
    }
    /* The numbers go on from the highest one that is left. */
    EXPECT_STORED(1u, {0x1000u, 1u, 100u});
}

static void leave_the_last_number(void)
{
    add_file((strange_t){"crash-999999999.bin", "a record"});
    add_file((strange_t){"crash-999999999.txt", "crux crash record 1\nend\n"});
}

static void after_the_last_number_nothing_is_stored(void)
{
    crash_report_t report;

    blank_device();
    start(leave_the_last_number);
    crash((crash_t){0x1000u, 1u, 100u});
    start(work_to_the_end);
    CHECK(logged("crash record not stored, it stays in RAM: no number is left"));
    CHECK(!absent(999999999u) && in_ram(&report) && report.dump_valid);
    CHECK(crux_framework_crash_attempts(&memory) == 0u);
}

static void store_while_the_oldest_is_read(void)
{
    crux_file_t *reader = NULL;

    CHECK(crux_file_open_at(ROOT, "crash-1.bin", CRUX_FILE_READ, &reader) == CRUX_FILE_OK);
    work_to_the_end();
    CHECK(logged("stored as"));
    CHECK(crux_file_fake_exists(ROOT, "crash-1.bin"));
    CHECK(crux_file_close(&reader) == CRUX_FILE_OK);
}

static void a_reader_delays_only_the_removal(void)
{
    blank_device();
    fill(KEPT);
    crash((crash_t){0x9000u, 9u, 100u});
    start(store_while_the_oldest_is_read);
    EXPECT_STORED(KEPT + 1u, {0x9000u, 9u, 100u});
    start(work_to_the_end);
    CHECK(absent(1u) && !absent(2u));
}

/* --- the operator --- */

static void clear_everything(void)
{
    crash_store_cleared_t cleared = {9u, 9u};

    CHECK(crux_framework_crash_store_clear(&cleared) == CRASH_STORE_DONE);
    CHECK(cleared.removed == 5u && cleared.left == 0u);
    /* The worker has nothing left to store. */
    work_to_the_end();
    CHECK(!logged("stored as"));
}

static void a_clear_removes_the_files_and_the_ram(void)
{
    blank_device();
    fill(2u);
    crux_file_fake_add_file(ROOT, "notes.txt", 10u);
    crash((crash_t){0x9000u, 9u, 100u});
    start(clear_everything);
    CHECK(absent(1u) && absent(2u) && !crux_file_fake_exists(ROOT, "notes.txt"));
    CHECK(ram_is_blank());
}

static void clear_while_one_is_read(void)
{
    crash_store_cleared_t cleared;
    crux_file_t *reader = NULL;

    CHECK(crux_file_open_at(ROOT, "crash-1.bin", CRUX_FILE_READ, &reader) == CRUX_FILE_OK);
    CHECK(crux_framework_crash_store_clear(&cleared) == CRASH_STORE_INCOMPLETE);
    CHECK(cleared.removed == 3u && cleared.left == 1u);
    CHECK(crux_file_close(&reader) == CRUX_FILE_OK);
    CHECK(crux_framework_crash_store_clear(&cleared) == CRASH_STORE_DONE);
    CHECK(cleared.removed == 1u && cleared.left == 0u);
}

static void clear_with_faults(void)
{
    crash_store_cleared_t cleared;

    shared->ram_broken = true;
    CHECK(crux_framework_crash_store_clear(&cleared) == CRASH_STORE_FAILED);
    CHECK(cleared.removed == 4u); /* the files go although the RAM did not answer */
    shared->ram_broken = false;
    crux_file_fake_fail(CRUX_FILE_FAKE_DIR_OPEN, 0u, CRUX_FILE_ERR_IO);
    CHECK(crux_framework_crash_store_clear(&cleared) == CRASH_STORE_FAILED);
    CHECK(ram_is_blank());
}

static void a_clear_says_what_it_left(void)
{
    blank_device();
    fill(2u);
    start(clear_while_one_is_read);
    blank_device();
    fill(2u);
    crash((crash_t){0x9000u, 9u, 100u});
    start(clear_with_faults);
}

static void list_the_records(void)
{
    static crash_store_entry_t entry;

    CHECK(crux_framework_crash_store_next(0u, &entry) == CRASH_STORE_DONE);
    CHECK(entry.number == 1u && entry.bytes == CRASH_DUMP_AT + 100u);
    CHECK(strncmp(entry.text, "crux crash record 1\nreason=25 pc=0x00001000 lr=0x00002001\n",
                  58u) == 0);
    CHECK(crux_framework_crash_store_next(1u, &entry) == CRASH_STORE_DONE && entry.number == 2u);
    CHECK(crux_framework_crash_store_next(2u, &entry) == CRASH_STORE_DONE && entry.number == 0u);
    crux_file_fake_fail(CRUX_FILE_FAKE_DIR_READ, 1u, CRUX_FILE_ERR_IO);
    CHECK(crux_framework_crash_store_next(0u, &entry) == CRASH_STORE_FAILED);
    crux_file_fake_unbind_all();
    CHECK(crux_framework_crash_store_next(0u, &entry) == CRASH_STORE_FAILED);
}

static void the_records_can_be_listed(void)
{
    blank_device();
    fill(2u);
    crux_file_fake_add_file(ROOT, "crash-3.bin", 10u); /* no text: not whole */
    start(list_the_records);
}

/* Up to the first write of a record. */
static void work_into_the_store(void)
{
    const unsigned writes = crux_file_fake_calls(CRUX_FILE_FAKE_WRITE);

    while (crux_file_fake_calls(CRUX_FILE_FAKE_WRITE) == writes) {
        if (!crux_framework_crash_store_work()) {
            CHECK(!"a record is being written");
            return;
        }
    }
}

static void commands_during_the_store(void)
{
    static crash_store_entry_t entry;
    crash_store_cleared_t cleared;

    work_into_the_store();
    CHECK(crux_framework_crash_store_clear(&cleared) == CRASH_STORE_BUSY);
    CHECK(cleared.removed == 0u && cleared.left == 0u);
    CHECK(crux_framework_crash_store_next(0u, &entry) == CRASH_STORE_BUSY && entry.number == 0u);
    work_to_the_end();
    CHECK(crux_framework_crash_store_next(0u, &entry) == CRASH_STORE_DONE && entry.number == 1u);
}

static void a_command_waits_for_no_store(void)
{
    blank_device();
    crash((crash_t){0x1000u, 1u, 700u});
    start(commands_during_the_store);
}

/* --- the end before a reset --- */

static void worker_goes_on(void)
{
    (void)crux_framework_crash_store_work();
}

static void close_during_the_store(void)
{
    crash_store_cleared_t cleared;

    work_into_the_store();
    during_wait = worker_goes_on;
    CHECK(crux_framework_crash_store_close());
    CHECK(waited_ms > 0u && waited_ms < CRASH_STORE_CLOSE_MS);
    CHECK(!crux_framework_crash_store_work());
    CHECK(crux_framework_crash_store_clear(&cleared) == CRASH_STORE_BUSY);
    CHECK(crux_framework_crash_store_close());
}

static void a_planned_reset_is_no_attempt(void)
{
    crash_report_t report;

    blank_device();
    crash((crash_t){0x1000u, 1u, 700u});
    start(close_during_the_store);
    CHECK(absent(1u) && in_ram(&report) && report.dump_valid);
    CHECK(crux_framework_crash_attempts(&memory) == 0u);
    start(work_to_the_end);
    EXPECT_STORED(1u, {0x1000u, 1u, 700u});
}

static void close_while_the_volume_hangs(void)
{
    work_into_the_store();
    CHECK(!crux_framework_crash_store_close());
    CHECK(waited_ms == CRASH_STORE_CLOSE_MS);
    /* A second call does not wait again. */
    CHECK(!crux_framework_crash_store_close());
    CHECK(waited_ms == CRASH_STORE_CLOSE_MS);
}

static void a_close_does_not_wait_for_ever(void)
{
    blank_device();
    crash((crash_t){0x1000u, 1u, 700u});
    start(close_while_the_volume_hangs);
    /* The reset follows, and counts as an attempt. */
    CHECK(crux_framework_crash_attempts(&memory) == 1u);
}

static void close_first(void)
{
    CHECK(crux_framework_crash_store_close() && waited_ms == 0u);
    work_to_the_end();
    CHECK(!logged("stored as"));
}

static void nothing_starts_after_the_close(void)
{
    blank_device();
    crash((crash_t){0x1000u, 1u, 100u});
    start(close_first);
    CHECK(crux_file_fake_mutations() == 0u);
}

int main(void)
{
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (shared == MAP_FAILED) {
        return 1;
    }
    a_record_becomes_two_files();
    without_a_record_the_volume_is_only_read();
    a_record_without_a_dump_is_stored_too();
    a_full_area_is_stored_whole();
    of_one_place_two_records_stay();
    the_caller_is_part_of_the_place();
    the_newest_record_replaces_the_oldest();
    a_failed_write_costs_no_record();
    what_the_medium_lost_is_not_stored();
    a_file_that_differs_from_the_ram_is_not_stored();
    a_text_that_the_medium_lost_leaves_no_record();
    a_ram_that_reads_in_part_is_not_stored();
    a_file_and_a_ram_that_end_together_are_not_the_record();
    without_the_volume_the_ram_keeps_it();
    a_reset_at_any_change_loses_nothing();
    a_store_that_crashes_ends();
    what_cannot_be_counted_is_not_tried();
    only_unfinished_records_are_removed();
    after_the_last_number_nothing_is_stored();
    a_reader_delays_only_the_removal();
    a_clear_removes_the_files_and_the_ram();
    a_clear_says_what_it_left();
    the_records_can_be_listed();
    a_command_waits_for_no_store();
    a_planned_reset_is_no_attempt();
    a_close_does_not_wait_for_ever();
    nothing_starts_after_the_close();
    printf("%d checks, %d failures\n", shared->checks, shared->failures);
    return shared->failures == 0 ? 0 : 1;
}
