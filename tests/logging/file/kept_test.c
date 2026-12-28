/* SPDX-License-Identifier: Apache-2.0 */
/* The lines that a reset keeps, from the ring to the files: the file log's portable core, its queue
 * and the ring over the in-memory File fake and a memory in a shared mapping. A start is a child
 * process, so that a reset can stop it at any change of the storage. The ring itself is covered in
 * ring_test.c, and the core without kept lines in core_test.c. */
#include "check.h"
#include "fake_file.h"
#include "log_file_core.h"
#include "log_file_ring.h"

#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define ROOT ((crux_file_root_t)2)
#define FILE_BYTES 1024u
#define FILES 4u
#define SIZE 2048u

/* What outlives a start: the memory, and the counts of the checks. */
typedef struct {
    uint8_t memory[SIZE];
    unsigned checks;
    unsigned failures;
} shared_t;
static shared_t *shared;

static bool read_memory(size_t offset, void *data, size_t length)
{
    memcpy(data, &shared->memory[offset], length);
    return true;
}

static bool write_memory(size_t offset, const void *data, size_t length)
{
    memcpy(&shared->memory[offset], data, length);
    return true;
}

static const crux_log_file_memory_t memory = {SIZE, read_memory, write_memory};
static crux_log_file_ring_t ring;
static crux_log_file_kept_t kept;
static uint8_t copy[SIZE];

static char line_text[CRUX_LOG_FILE_LINE_MAX + 1u];
static const crux_file_lines_config_t config = {
    .prefix = "log-",
    .file_bytes = FILE_BYTES,
    .files = FILES,
    .text = line_text,
    .line_max = CRUX_LOG_FILE_LINE_MAX,
    .sync_each_line = false,
};
static uint8_t storage[4096];
static crux_log_file_inbox_t inbox;
static crux_log_file_core_t core;
static uint64_t now_ms;
static int64_t wall_now; /* 0: the clock is not set. */

static uint64_t up_ms(void)
{
    return now_ms;
}

static bool wall_ms(int64_t *wall)
{
    *wall = wall_now;
    return wall_now != 0;
}

static bool take(crux_log_record_t *record, char *text, size_t capacity, size_t *length)
{
    return crux_log_file_inbox_take(&inbox, record, text, capacity, length);
}

static bool halted(void)
{
    return false;
}

static void saved(uint32_t seq)
{
    crux_log_file_ring_saved(&ring, seq);
}

static const crux_log_file_ports_t ports = {
    .up_ms = up_ms,
    .wall_ms = wall_ms,
    .to_utc = crux_realtime_to_utc,
    .take = take,
    .halted = halted,
    .saved = saved,
};

/* As the backend does it. */
static void log_line(crux_log_level_t level, const char *text)
{
    crux_log_record_t record = {.up_ms = now_ms, .source = "app", .level = (uint8_t)level};
    record.seq = crux_log_file_ring_put(&ring, &record, wall_now != 0 ? &wall_now : NULL, text,
                                        strlen(text));
    (void)crux_log_file_inbox_put(&inbox, &record, text, strlen(text));
}

static void begin(const char *start_text)
{
    crux_log_file_ring_describe(&ring, start_text);
    crux_log_file_core_start(&core, &ports, &config, ROOT, start_text);
}

static void run_until(uint64_t end_ms)
{
    for (unsigned pass = 0; pass < 50u; ++pass) {
        uint64_t due = crux_log_file_core_due(&core, &inbox);
        if (due > end_ms) {
            break;
        }
        now_ms = due > now_ms ? due : now_ms;
        crux_log_file_inbox_begin(&inbox, now_ms);
        crux_log_file_core_pass(&core);
    }
    now_ms = end_ms > now_ms ? end_ms : now_ms;
}

static void end_child(void)
{
    shared->checks += checks;
    shared->failures += failures;
    (void)fflush(stdout);
    _exit(0);
}

/* One start of the device: it ends in a reset when body returns, or at the cut. */
static void start_that_does(void (*body)(void))
{
    (void)fflush(stdout);
    pid_t child = fork();
    if (child == 0) {
        checks = 0;
        failures = 0;
        now_ms = 0;
        wall_now = 0;
        CHECK(crux_log_file_ring_open(&ring, &memory, copy, &kept));
        CHECK(crux_log_file_inbox_init(&inbox, storage, sizeof(storage)));
        core.kept = &kept;
        body();
        end_child();
    }
    int status = -1;
    CHECK(child > 0 && waitpid(child, &status, 0) == child && status == 0);
    crux_file_fake_power_on();
}

/* A device that never ran: no files, and no ring in the memory. */
static void new_device(void)
{
    crux_file_fake_reset();
    CHECK(crux_file_fake_bind_root(ROOT, "/volume/log") == CRUX_FILE_OK);
    memset(shared->memory, 0x3C, SIZE);
}

static char content[FILES * FILE_BYTES + 1u];

static const char *read_files(void)
{
    size_t used = 0;
    memset(content, 0, sizeof(content));
    for (unsigned number = 0; number < 100u; ++number) {
        char name[32];
        size_t length = 0;
        crux_file_t *file = NULL;
        (void)snprintf(name, sizeof(name), "log-%010u.log", number);
        if (crux_file_fake_exists(ROOT, name)) {
            CHECK(crux_file_open_at(ROOT, name, CRUX_FILE_READ, &file) == CRUX_FILE_OK);
            CHECK(crux_file_read(file, &content[used], sizeof(content) - 1u - used, &length) ==
                  CRUX_FILE_OK);
            used += length;
            CHECK(crux_file_close(&file) == CRUX_FILE_OK);
        }
    }
    return content;
}

static bool content_is(const char *expected)
{
    if (strcmp(read_files(), expected) != 0) {
        printf("content:\n%s", content);
        return false;
    }
    return true;
}

static unsigned count_of(const char *part)
{
    unsigned count = 0;
    for (const char *at = strstr(content, part); at != NULL; at = strstr(at + 1, part)) {
        ++count;
    }
    return count;
}

/* Tests. */

static void writes_and_fails(void)
{
    log_line(CRUX_LOG_INFO, "early");
    begin("boot 7");
    run_until(30000u);
    log_line(CRUX_LOG_INFO, "one");
    now_ms = 40000u;
    log_line(CRUX_LOG_WARN, "two");
    now_ms = 45000u; /* The reset: the next pass would come at 60000. */
}

static void only_starts(void)
{
    now_ms = 500u;
    log_line(CRUX_LOG_INFO, "again");
    begin("boot 8");
    /* At once for lines of an earlier start, else after the usual delay. */
    const uint64_t due = crux_log_file_kept_waits(&kept) ? 500u : 500u + CRUX_LOG_FILE_DELAY_MS;
    CHECK(crux_log_file_core_due(&core, &inbox) == due);
    run_until(due);
    CHECK(core.state == CRUX_LOG_FILE_RUNNING);
    CHECK(core.written == 1u); /* Of this start. */
    CHECK(crux_log_file_core_due(&core, &inbox) == UINT64_MAX);
}

static void lines_that_no_file_holds_come_first_and_at_once(void)
{
    new_device();
    start_that_does(writes_and_fails);
    CHECK(content_is("up=30000 inf crux_log_file: start: boot 7\n"
                     "up=0 inf app: early\n"));
    start_that_does(only_starts);
    CHECK(content_is("up=30000 inf crux_log_file: start: boot 7\n"
                     "up=0 inf app: early\n"
                     "up=30000 inf app: one\n"
                     "up=40000 wrn app: two\n"
                     "up=500 --- 2 lines above kept in RAM over a reset, start: boot 7 ---\n"
                     "up=500 inf crux_log_file: start: boot 8\n"
                     "up=500 inf app: again\n"));
    /* And only once. */
    start_that_does(only_starts);
    CHECK(strstr(read_files(), "boot 8\nup=500 inf app: again\n"
                               "up=30500 inf crux_log_file: start: boot 8\n") != NULL);
    CHECK(count_of("two") == 1u && count_of("over a reset") == 1u);
}

static void fails_at_once(void)
{
    log_line(CRUX_LOG_INFO, "first");
    begin("boot 1");
    now_ms = 2000u;
    log_line(CRUX_LOG_INFO, "last");
}

static void fails_before_its_start(void)
{
    now_ms = 100u;
    log_line(CRUX_LOG_INFO, "very early");
}

static void says_nothing(void)
{
}

static void a_device_that_fails_again_and_again_leaves_its_lines(void)
{
    new_device();
    start_that_does(fails_at_once);
    start_that_does(says_nothing); /* It logged no line, so nothing is said about it. */
    start_that_does(fails_before_its_start);
    CHECK(content_is(""));
    start_that_does(only_starts);
    CHECK(content_is("up=0 inf app: first\n"
                     "up=2000 inf app: last\n"
                     "up=500 --- 2 lines above kept in RAM over a reset, start: boot 1 ---\n"
                     "up=100 inf app: very early\n"
                     "up=500 --- 1 lines above kept in RAM over a reset ---\n"
                     "up=500 inf crux_log_file: start: boot 8\n"
                     "up=500 inf app: again\n"));
}

static void floods(void)
{
    char text[64];
    begin("boot 1");
    for (unsigned index = 0; index < 200u; ++index) {
        (void)snprintf(text, sizeof(text), "line %03u of a flood", index);
        log_line(CRUX_LOG_INFO, text);
    }
}

static void lines_that_made_room_are_counted(void)
{
    unsigned dropped = 0;
    unsigned number = 0;
    unsigned above = 0;
    new_device();
    start_that_does(floods);
    start_that_does(only_starts);
    CHECK(sscanf(read_files(), "up=500 --- %u log messages dropped ---\nup=0 inf app: line %u",
                 &dropped, &number) == 2);
    CHECK(dropped == number && number > 100u && number < 199u);
    const char *marker = strstr(content + 1, "up=500 --- ");
    CHECK(marker != NULL && sscanf(marker, "up=500 --- %u lines above", &above) == 1);
    CHECK(above == 200u - number);
}

static void fails_with_a_clock(void)
{
    wall_now = INT64_C(1798068000123);
    log_line(CRUX_LOG_INFO, "dated");
}

/* The next start may not know the time, or know another one. */
static void a_kept_line_has_the_time_when_it_was_logged(void)
{
    new_device();
    start_that_does(fails_with_a_clock);
    start_that_does(only_starts);
    CHECK(strstr(read_files(), "up=0 wall=2026-12-23T23:20:00.123Z inf app: dated\n") == content);
}

/* An image without Crux Time after one with it. */
static void starts_without_crux_time(void)
{
    static crux_log_file_ports_t no_time;
    no_time = ports;
    no_time.to_utc = NULL;
    crux_log_file_core_start(&core, &no_time, &config, ROOT, "boot 8");
    run_until(0u);
    CHECK(core.state == CRUX_LOG_FILE_RUNNING);
}

static void a_kept_time_is_left_out_where_the_image_cannot_write_it(void)
{
    new_device();
    start_that_does(fails_with_a_clock);
    start_that_does(starts_without_crux_time);
    CHECK(content_is("up=0 inf app: dated\n"
                     "up=0 --- 1 lines above kept in RAM over a reset ---\n"
                     "up=0 inf crux_log_file: start: boot 8\n"));
}

static void logs_line_ends(void)
{
    begin("boot\n1\x7f");
    log_line(CRUX_LOG_INFO, "of\nanother\x1b image"); /* This image takes them out before. */
}

/* A line that a file refuses would be tried again for ever. */
static void a_line_end_in_a_kept_line_does_not_stop_the_file_log(void)
{
    new_device();
    start_that_does(logs_line_ends);
    start_that_does(only_starts);
    CHECK(content_is("up=0 inf app: of?another? image\n"
                     "up=500 --- 1 lines above kept in RAM over a reset, start: boot?1? ---\n"
                     "up=500 inf crux_log_file: start: boot 8\n"
                     "up=500 inf app: again\n"));
}

static void fails_after_a_failed_write(void)
{
    begin("boot 1");
    log_line(CRUX_LOG_ERROR, "one");
    log_line(CRUX_LOG_ERROR, "two");
    crux_file_fake_fail(CRUX_FILE_FAKE_WRITE, 2u, CRUX_FILE_ERR_IO); /* The line "two". */
    run_until(0u);
    CHECK(core.state == CRUX_LOG_FILE_FAILED);
}

static void fails_after_a_failed_sync(void)
{
    begin("boot 1");
    log_line(CRUX_LOG_ERROR, "one");
    crux_file_fake_fail(CRUX_FILE_FAKE_SYNC, 0u, CRUX_FILE_ERR_IO);
    run_until(0u);
    CHECK(core.lost == 1u);
}

static void a_failed_write_is_no_reason_to_lose_or_repeat_a_line(void)
{
    new_device();
    start_that_does(fails_after_a_failed_write);
    start_that_does(only_starts);
    (void)read_files();
    CHECK(count_of("app: one\n") == 1u && count_of("app: two\n") == 1u);
    CHECK(strstr(content, "--- 1 lines above") != NULL);

    new_device();
    start_that_does(fails_after_a_failed_sync);
    start_that_does(only_starts);
    (void)read_files();
    CHECK(strstr(content, "app: one\nup=500 --- 1 lines above") != NULL);
}

static void stops_and_goes_on(void)
{
    begin("boot 8");
    crux_file_fake_fail(CRUX_FILE_FAKE_WRITE, 1u, CRUX_FILE_ERR_IO);
    run_until(0u);
    CHECK(core.state == CRUX_LOG_FILE_FAILED);
    crux_log_file_core_stop(&core);
    log_line(CRUX_LOG_INFO, "meanwhile");
    begin("boot 8");
    run_until(1000u);
}

static void a_stop_between_kept_lines_changes_nothing(void)
{
    new_device();
    start_that_does(fails_at_once);
    start_that_does(stops_and_goes_on);
    CHECK(content_is("up=0 inf app: first\n"
                     "up=2000 inf app: last\n"
                     "up=0 --- 2 lines above kept in RAM over a reset, start: boot 1 ---\n"
                     "up=0 inf crux_log_file: start: boot 8\n"
                     "up=0 inf app: meanwhile\n"));
}

static void erases_between_kept_lines(void)
{
    begin("boot 8");
    crux_file_fake_fail(CRUX_FILE_FAKE_WRITE, 1u, CRUX_FILE_ERR_IO);
    run_until(0u);
    CHECK(core.state == CRUX_LOG_FILE_FAILED); /* It holds the line "last". */
    crux_log_file_core_stop(&core);
    CHECK(crux_log_file_ring_erase(&ring));
    crux_log_file_core_forget_kept(&core);
    CHECK(crux_log_file_core_due(&core, &inbox) == UINT64_MAX);
    log_line(CRUX_LOG_INFO, "after");
    begin("boot 8");
    CHECK(crux_log_file_core_due(&core, &inbox) == CRUX_LOG_FILE_DELAY_MS);
    run_until(CRUX_LOG_FILE_DELAY_MS);
}

/* The files stay here, only the lines in RAM go. */
static void erased_lines_do_not_come_back(void)
{
    new_device();
    start_that_does(fails_at_once);
    start_that_does(erases_between_kept_lines);
    CHECK(content_is("up=0 inf app: first\n"
                     "up=30000 inf crux_log_file: start: boot 8\n"
                     "up=0 inf app: after\n"));
    start_that_does(only_starts);
    CHECK(strstr(read_files(), "last") == NULL && strstr(content, "over a reset") == NULL);
}

/* A reset at every change of the storage, also inside a change to a new file, with the storage as
 * FatFs has it and as LittleFS does. Afterwards each line is in the files once. */
static uint32_t cut;

static void logs_for_two_files(void)
{
    char text[64];
    crux_file_fake_cut_after(cut, end_child);
    begin("boot 1");
    for (unsigned index = 0; index < 24u; ++index) {
        (void)snprintf(text, sizeof(text), "line %02u with some more text", index);
        log_line(index % 6u == 5u ? CRUX_LOG_ERROR : CRUX_LOG_INFO, text);
        run_until((uint64_t)index * 5000u);
    }
    run_until(300000u);
}

static void is_cut_as_well(void)
{
    crux_file_fake_cut_after(cut % 7u, end_child);
    begin("boot 2");
    run_until(1000u);
}

static void every_line_is_there_once_wherever_the_reset_comes(void)
{
    for (size_t unit = 0; unit <= 512u; unit += 512u) {
        bool finished = false;
        for (cut = 0; cut < 400u && !finished; ++cut) {
            new_device();
            crux_file_fake_write_through(unit);
            start_that_does(logs_for_two_files);
            finished = crux_file_fake_mutations() < cut;
            start_that_does(is_cut_as_well);
            start_that_does(only_starts);
            (void)read_files();
            bool gap = false;
            for (unsigned index = 0; index < 24u; ++index) {
                char text[64];
                (void)snprintf(text, sizeof(text), "line %02u with some more text\n", index);
                unsigned count = count_of(text);
                CHECK(count <= 1u);
                /* Lines are missing only at the end, because the reset came before them. */
                CHECK(count == 1u ? !gap : true);
                gap = gap || count == 0u;
            }
        }
        CHECK(finished);
        crux_file_fake_write_through(0u);
    }
}

int main(void)
{
    shared = mmap(NULL, sizeof(*shared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (shared == MAP_FAILED) {
        return 1;
    }
    lines_that_no_file_holds_come_first_and_at_once();
    a_device_that_fails_again_and_again_leaves_its_lines();
    lines_that_made_room_are_counted();
    a_kept_line_has_the_time_when_it_was_logged();
    a_kept_time_is_left_out_where_the_image_cannot_write_it();
    a_line_end_in_a_kept_line_does_not_stop_the_file_log();
    a_failed_write_is_no_reason_to_lose_or_repeat_a_line();
    a_stop_between_kept_lines_changes_nothing();
    erased_lines_do_not_come_back();
    every_line_is_there_once_wherever_the_reset_comes();
    checks += shared->checks;
    failures += shared->failures;
    printf("log_file_kept: %u checks, %u failures\n", checks, failures);
    return failures == 0u ? 0 : 1;
}
