/* SPDX-License-Identifier: Apache-2.0 */
/* The file log on Zephyr: its backend, thread and public functions, over a real file system on a
 * RAM disk. What a line says and when it is written is covered on the Host (tests/logging/file).
 * This is one process and one RAM disk: it is not evidence of a power cut on a device. */
#include <crux/file_zephyr.h>
#include <crux/log_file.h>
#include <crux/logging_zephyr.h>
#include <crux/time_authority.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/fs/fs.h>
#include <zephyr/irq_offload.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/ztest.h>

LOG_MODULE_REGISTER(log_file_test, LOG_LEVEL_DBG);
/* The longest tag, so that the longest source reaches the file whole. */
CRUX_LOG_SOURCE_DEFINE(abcdefghijklmnopqrstuvwx);

#define ROOT ((crux_file_root_t)1)
#define DISK "SD"
#define START "boot 7"
#define PATIENCE_MS 5000u

#if defined(CONFIG_CRUX_FILE_FATFS_RAM_DISK)
#include <ff.h>
#define MOUNT "/SD:"
static FATFS volume;
static struct fs_mount_t mount = {.type = FS_FATFS, .mnt_point = MOUNT, .fs_data = &volume};
static int format(void)
{
    return fs_mkfs(FS_FATFS, (uintptr_t)DISK ":", NULL, 0);
}
#else
#include <zephyr/fs/littlefs.h>
#define MOUNT "/lfs"
FS_LITTLEFS_DECLARE_DEFAULT_CONFIG(volume);
static struct fs_mount_t mount = {
    .type = FS_LITTLEFS,
    .mnt_point = MOUNT,
    .fs_data = &volume,
    .storage_dev = (void *)DISK,
    .flags = FS_MOUNT_FLAG_USE_DISK_ACCESS | FS_MOUNT_FLAG_NO_FORMAT,
};
static int format(void)
{
    return fs_mkfs(FS_LITTLEFS, (uintptr_t)DISK, &volume, FS_MOUNT_FLAG_USE_DISK_ACCESS);
}
#endif

/* The storage: passes writes on, holds them until told, or fails them. */
enum { DISK_WORKS, DISK_HOLDS, DISK_HOLDS_THEN_FAILS, DISK_FAILS };
static atomic_t disk_mode;
static atomic_t disk_writes_left; /* Before the next one fails, with DISK_FAILS. */
static K_SEM_DEFINE(disk_reached, 0, 1);
static K_SEM_DEFINE(disk_release, 0, 1);

/* NOLINTBEGIN(bugprone-reserved-identifier): the linker's names for a wrapped function. */
int __real_disk_access_write(const char *disk, const uint8_t *data, uint32_t start, uint32_t count);
int __wrap_disk_access_write(const char *disk, const uint8_t *data, uint32_t start, uint32_t count);
int __wrap_disk_access_write(const char *disk, const uint8_t *data, uint32_t start, uint32_t count)
{
    if (atomic_cas(&disk_mode, DISK_HOLDS, DISK_WORKS)) {
        k_sem_give(&disk_reached);
        (void)k_sem_take(&disk_release, K_FOREVER);
    }
    if (atomic_cas(&disk_mode, DISK_HOLDS_THEN_FAILS, DISK_WORKS)) {
        k_sem_give(&disk_reached);
        (void)k_sem_take(&disk_release, K_FOREVER);
        return -EIO;
    }
    if (atomic_get(&disk_mode) == DISK_FAILS && atomic_dec(&disk_writes_left) <= 0) {
        return -EIO;
    }
    return __real_disk_access_write(disk, data, start, count);
}

/* Counts the File calls that can change the volume. */
static atomic_t file_calls;
crux_file_result_t __real_crux_file_write(crux_file_t *file, const void *data, size_t length,
                                          size_t *written);
crux_file_result_t __wrap_crux_file_write(crux_file_t *file, const void *data, size_t length,
                                          size_t *written);
crux_file_result_t __wrap_crux_file_write(crux_file_t *file, const void *data, size_t length,
                                          size_t *written)
{
    (void)atomic_inc(&file_calls);
    return __real_crux_file_write(file, data, length, written);
}
crux_file_result_t __real_crux_file_sync(crux_file_t *file);
crux_file_result_t __wrap_crux_file_sync(crux_file_t *file);
crux_file_result_t __wrap_crux_file_sync(crux_file_t *file)
{
    (void)atomic_inc(&file_calls);
    return __real_crux_file_sync(file);
}
crux_file_result_t __real_crux_file_close(crux_file_t **file);
crux_file_result_t __wrap_crux_file_close(crux_file_t **file);
crux_file_result_t __wrap_crux_file_close(crux_file_t **file)
{
    (void)atomic_inc(&file_calls);
    return __real_crux_file_close(file);
}
/* As if this many threads were interrupted after they stored a message and before they counted it.
 */
static atomic_t uncounted;
uint32_t __real_z_impl_log_buffered_cnt(void);
uint32_t __wrap_z_impl_log_buffered_cnt(void);
uint32_t __wrap_z_impl_log_buffered_cnt(void)
{
    uint32_t count = __real_z_impl_log_buffered_cnt();
    uint32_t missing = (uint32_t)atomic_get(&uncounted);
    return count > missing ? count - missing : 0u;
}
/* NOLINTEND(bugprone-reserved-identifier) */

/* A second output beside the files, as the UART is in a product. It can hold Zephyr's log thread
 * at a message, or take its time for each. */
enum { LOG_WORKS, LOG_HOLDS, LOG_IS_SLOW };
static atomic_t other_output;
static atomic_t log_mode;
static K_SEM_DEFINE(log_reached, 0, 1);
static K_SEM_DEFINE(log_release, 0, 1);

static void count_message(const struct log_backend *const backend, union log_msg_generic *message)
{
    ARG_UNUSED(backend);
    ARG_UNUSED(message);
    (void)atomic_inc(&other_output);
    if (atomic_cas(&log_mode, LOG_HOLDS, LOG_WORKS)) {
        k_sem_give(&log_reached);
        (void)k_sem_take(&log_release, K_FOREVER);
    }
    if (atomic_get(&log_mode) == LOG_IS_SLOW) {
        (void)k_msleep(1);
    }
}

static void ignore_panic(const struct log_backend *const backend)
{
    ARG_UNUSED(backend);
}

static const struct log_backend_api counting_api = {.process = count_message,
                                                    .panic = ignore_panic};
LOG_BACKEND_DEFINE(counting_backend, counting_api, true);

static char content[3 * CONFIG_CRUX_LOG_FILE_FILE_BYTES + 1];

/* All files, the oldest first. Returns their number. */
static unsigned read_files(void)
{
    size_t used = 0;
    unsigned files = 0;
    for (unsigned number = 1; number < 200u; ++number) {
        char name[32];
        size_t count = 0;
        crux_file_t *file = NULL;
        (void)snprintf(name, sizeof(name), "log-%010u.log", number);
        crux_file_result_t result = crux_file_open_at(ROOT, name, CRUX_FILE_READ, &file);
        if (result == CRUX_FILE_ERR_NOT_FOUND) {
            continue;
        }
        zassert_equal(result, CRUX_FILE_OK, "%s: %d", name, (int)result);
        zassert_equal(crux_file_read(file, &content[used], sizeof(content) - 1u - used, &count),
                      CRUX_FILE_OK);
        zassert_equal(crux_file_close(&file), CRUX_FILE_OK);
        used += count;
        ++files;
    }
    content[used] = '\0';
    return files;
}

static bool wrote(const char *text)
{
    (void)read_files();
    return strstr(content, text) != NULL;
}

static crux_log_file_status_t status_now(void)
{
    crux_log_file_status_t status;
    zassert_equal(crux_log_file_get_status(&status), CRUX_OK);
    return status;
}

/* Until Zephyr's log thread has handed over every message. */
static void hand_over(void)
{
    for (unsigned wait = 0; wait < PATIENCE_MS && log_buffered_cnt() > 0u; ++wait) {
        (void)k_msleep(1);
    }
    zassert_equal(log_buffered_cnt(), 0u);
}

static crux_status_t unbound_sync;
static crux_log_file_status_t unbound_status;
static crux_status_t bound_sync;

/* Before the test runner, and before anything that a file needs. */
static int log_early(void)
{
    LOG_INF("before the mount");
    return 0;
}
SYS_INIT(log_early, APPLICATION, 0);

static void *setup(void)
{
    /* Started before the volume is there, as after a slow mount. */
    zassert_equal(crux_log_file_sync(10u), CRUX_ERR_NOT_READY);
    zassert_equal(crux_log_file_start(ROOT, START), CRUX_OK);
    unbound_sync = crux_log_file_sync(PATIENCE_MS);
    unbound_status = status_now();
    zassert_ok(format());
    zassert_ok(fs_mount(&mount));
    zassert_ok(fs_mkdir(MOUNT "/log"));
    zassert_equal(crux_file_zephyr_bind_root(ROOT, MOUNT "/log"), CRUX_FILE_OK);
    bound_sync = crux_log_file_sync(PATIENCE_MS);
    (void)read_files();
    return NULL;
}

/* Runs first: the runner sorts the cases by name. */
ZTEST(log_file, test_a_messages_from_before_the_mount_are_written)
{
    zassert_equal(unbound_sync, CRUX_ERR_IO);
    zassert_equal(unbound_status.state, CRUX_LOG_FILE_WAITING);
    zassert_equal(unbound_status.error, CRUX_FILE_ERR_NOT_READY);
    zassert_equal(bound_sync, CRUX_OK);
    const char *start = strstr(content, " inf crux_log_file: start: " START "\n");
    const char *early = strstr(content, " inf log_file_test: before the mount\n");
    zassert_not_null(start, "%s", content);
    zassert_not_null(early, "%s", content);
    zassert_true(start < early);
    crux_log_file_status_t status = status_now();
    zassert_equal(status.state, CRUX_LOG_FILE_RUNNING);
    zassert_equal(status.messages_dropped, 0u);
}

/* Each case starts with no files and an empty queue. */
static void start_again(void)
{
    (void)crux_log_file_sync(PATIENCE_MS);
    zassert_equal(crux_log_file_stop(), CRUX_OK);
    zassert_equal(status_now().state, CRUX_LOG_FILE_OFF);
    for (unsigned number = 1; number < 200u; ++number) {
        char name[32];
        (void)snprintf(name, sizeof(name), "log-%010u.log", number);
        (void)crux_file_remove_at(ROOT, name);
    }
    zassert_equal(crux_log_file_start(ROOT, START), CRUX_OK);
    zassert_equal(crux_log_file_set_level(CRUX_LOG_INFO), CRUX_OK);
}

/* The first case is about what setup() left. */
static void before(void *unused)
{
    static bool later;
    ARG_UNUSED(unused);
    if (later) {
        start_again();
    }
    later = true;
}

ZTEST(log_file, test_b_a_line_has_the_time_level_and_source_of_its_message)
{
    int64_t from = k_uptime_get();
    LOG_WRN("answer %d", 42);
    (void)k_msleep(20);
    zassert_equal(crux_log_write(CRUX_LOG_ERROR, "time", "from Crux"), CRUX_OK);
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "other", "from a product"), CRUX_OK);
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "abcdefghijklmnopqrstuvwx", "declared"), CRUX_OK);
    LOG_PRINTK("printed %s\n", "text");
    LOG_PRINTK("\n");
    LOG_INF("two\nup=1 err crux.access: lines");
    int64_t to = k_uptime_get();
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);

    zassert_true(wrote(" wrn log_file_test: answer 42\n"), "%s", content);
    zassert_true(wrote(" err crux.time: from Crux\n"), "%s", content);
    zassert_true(wrote(" inf crux_logging: other: from a product\n"), "%s", content);
    zassert_true(wrote(" inf app.abcdefghijklmnopqrstuvwx: declared\n"), "%s", content);
    zassert_true(wrote(" inf printk: printed text\n"), "%s", content);
    zassert_false(wrote(" inf printk: \n"), "%s", content);
    zassert_true(wrote(" inf log_file_test: two up=1 err crux.access: lines\n"), "%s", content);
    const char *line = strstr(content, " wrn log_file_test: answer");
    while (line > content && line[-1] != '\n') {
        --line;
    }
    zassert_equal(strncmp(line, "up=", 3), 0, "%s", line);
    long long up = strtoll(&line[3], NULL, 10);
    /* The message's own time, although it was written later. */
    zassert_true(up >= from && up <= to - 19, "%lld not in %lld to %lld", up, (long long)from,
                 (long long)to);
}

ZTEST(log_file, test_c_the_level_is_for_the_files_only)
{
    zassert_equal(crux_log_file_set_level(CRUX_LOG_ERROR), CRUX_OK);
    hand_over();
    atomic_val_t seen = atomic_get(&other_output);
    LOG_INF("not for the files");
    LOG_ERR("for the files");
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    zassert_equal(atomic_get(&other_output) - seen, 2);
    zassert_true(wrote(" err log_file_test: for the files\n"));
    zassert_false(wrote("not for the files"), "%s", content);
}

ZTEST(log_file, test_d_an_error_is_written_without_a_request)
{
    LOG_ERR("at once");
    for (unsigned wait = 0; wait < 12000u && !wrote("at once\n"); wait += 100u) {
        (void)k_msleep(100);
    }
    zassert_true(wrote("at once\n"), "%s", content);
}

/* The storage hangs in the middle of a pass. The log thread, and with it every other output, goes
 * on, and the messages of that time are written when the storage is back. */
ZTEST(log_file, test_e_a_file_call_that_hangs_does_not_stop_the_log)
{
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    (void)k_sem_reset(&disk_reached);
    (void)k_sem_reset(&disk_release);
    atomic_set(&disk_mode, DISK_HOLDS);
    LOG_INF("first");
    zassert_equal(crux_log_file_sync(200u), CRUX_ERR_TIMEOUT);
    zassert_ok(k_sem_take(&disk_reached, K_MSEC(PATIENCE_MS)));
    atomic_val_t seen = atomic_get(&other_output);
    for (unsigned index = 0; index < 20u; ++index) {
        LOG_INF("meanwhile %u", index);
    }
    hand_over();
    zassert_equal(atomic_get(&other_output) - seen, 20);
    (void)k_msleep(300);
    crux_log_file_status_t status = status_now();
    zassert_true(status.progress_age_ms >= 300u, "%u", status.progress_age_ms);
    zassert_true(status.queued_bytes > 0u);
    k_sem_give(&disk_release);
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    zassert_true(wrote("first\n"));
    zassert_true(wrote("meanwhile 0\n"));
    zassert_true(wrote("meanwhile 19\n"), "%s", content);
    zassert_equal(status_now().queued_bytes, 0u);
}

ZTEST(log_file, test_f_a_reader_only_delays)
{
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    crux_file_t *reader = NULL;
    /* The first of the files, which is the only one after start_again(). */
    zassert_equal(crux_file_open_at(ROOT, "log-0000000001.log", CRUX_FILE_READ, &reader),
                  CRUX_FILE_OK);
    LOG_INF("while it is read");
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_ERR_IO);
    zassert_equal(status_now().state, CRUX_LOG_FILE_WAITING);
    zassert_equal(status_now().error, CRUX_FILE_ERR_INVALID_STATE);
    zassert_equal(crux_file_close(&reader), CRUX_FILE_OK);
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    zassert_equal(read_files(), 1u);
    zassert_not_null(strstr(content, "while it is read\n"), "%s", content);
}

ZTEST(log_file, test_g_what_does_not_fit_the_queue_is_counted)
{
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    zassert_equal(crux_log_file_stop(), CRUX_OK);
    uint32_t before_drops = status_now().messages_dropped;
    for (unsigned index = 0; index < 200u; ++index) {
        LOG_INF("a message that waits for the files");
        if (index % 10u == 9u) {
            hand_over();
        }
    }
    uint32_t dropped = status_now().messages_dropped - before_drops;
    zassert_true(dropped > 50u && dropped < 200u, "%u", dropped);
    zassert_equal(crux_log_file_start(ROOT, START), CRUX_OK);
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    char expected[64];
    (void)snprintf(expected, sizeof(expected), " --- %u log messages dropped ---\n", dropped);
    zassert_true(wrote(expected), "%s: %s", expected, content);
    zassert_true(read_files() <= (unsigned)CONFIG_CRUX_LOG_FILE_FILES);
}

/* The storage stops at each write of a pass in turn. Then the volume mounts again, it holds whole
 * lines or a closed one, and the messages that a failed write kept are written. */
ZTEST(log_file, test_h_storage_that_fails_inside_a_pass_leaves_a_usable_volume)
{
    bool finished = false;
    unsigned failures = 0;
    for (int writes = 0; !finished && writes < 60; ++writes) {
        start_again();
        LOG_INF("kept");
        zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
        LOG_INF("one");
        LOG_INF("two");
        atomic_set(&disk_writes_left, writes);
        atomic_set(&disk_mode, DISK_FAILS);
        finished = crux_log_file_sync(PATIENCE_MS) == CRUX_OK;
        if (!finished) {
            ++failures;
            zassert_equal(status_now().state, CRUX_LOG_FILE_FAILED, "write %d", writes);
        }
        zassert_equal(crux_log_file_stop(), CRUX_OK);
        (void)fs_unmount(&mount);
        atomic_set(&disk_mode, DISK_WORKS);
        zassert_ok(fs_mount(&mount), "write %d", writes);
        zassert_true(wrote("kept\n"), "write %d: %s", writes, content);
        zassert_equal(crux_log_file_start(ROOT, START), CRUX_OK);
        LOG_INF("after");
        zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK, "write %d", writes);
        zassert_true(wrote("after\n"), "write %d", writes);
        for (const char *line = content; *line != '\0';) {
            const char *end = strchr(line, '\n');
            zassert_not_null(end, "write %d: %s", writes, line);
            zassert_true(line[0] == '#' || strncmp(line, "up=", 3) == 0, "write %d: %s", writes,
                         line);
            line = end + 1;
        }
    }
    zassert_true(finished);
    zassert_true(failures > 1u, "%u", failures);
}

static void set_clock(int64_t seconds, uint32_t nanoseconds)
{
    const crux_realtime_t time = {.seconds = seconds, .nanoseconds = nanoseconds};
    zassert_equal(crux_realtime_set(&time, CRUX_REALTIME_SOURCE_MANUAL, false), CRUX_OK);
}

/* The start of the line with this text. */
static const char *line_with(const char *text)
{
    (void)read_files();
    const char *line = strstr(content, text);
    zassert_not_null(line, "%s: %s", text, content);
    while (line > content && line[-1] != '\n') {
        --line;
    }
    return line;
}

static bool has_wall_time(const char *text)
{
    const char *line = line_with(text);
    zassert_equal(strncmp(line, "up=", 3), 0, "%s", line);
    char *end = NULL;
    (void)strtoll(&line[3], &end, 10);
    return strncmp(end, " wall=", 6) == 0;
}

/* The up time of the line with this text and its wall time, both in milliseconds, the second since
 * midnight. The date must be this one. */
/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the text and date, then the two results */
static void times_of(const char *text, const char *date, int64_t *up, int64_t *wall)
{
    static const char form[] = "Tdd:dd:dd.dddZ inf ";
    zassert_true(has_wall_time(text), "%s", content);
    const char *line = line_with(text);
    char *end = NULL;
    *up = strtoll(&line[3], &end, 10);
    const char *time = &end[6];
    zassert_equal(strncmp(time, date, strlen(date)), 0, "%s", line);
    time += strlen(date);
    for (size_t index = 0; index < sizeof(form) - 1u; ++index) {
        bool digit = time[index] >= '0' && time[index] <= '9';
        zassert_true(form[index] == 'd' ? digit : time[index] == form[index], "%s", line);
    }
    *wall = ((strtoll(&time[1], NULL, 10) * 60 + strtoll(&time[4], NULL, 10)) * 60 +
             strtoll(&time[7], NULL, 10)) *
                1000 +
            strtoll(&time[10], NULL, 10);
}

ZTEST(log_file, test_i_the_wall_time_is_added_when_the_clock_is_set)
{
    int64_t up[2];
    int64_t wall[2];
    LOG_INF("without a clock");
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    zassert_false(wrote(" wall="), "%s", content);
    zassert_equal(crux_realtime_init(), CRUX_OK);

    /* 2028-02-29T12:34:56.250Z. The milliseconds are those of the clock, so they move with the up
     * time. The two are rounded down apart from each other, so they can differ by one. */
    set_clock(INT64_C(1835440496), 250000000u);
    LOG_INF("with a clock");
    (void)k_msleep(100);
    LOG_INF("a little later");
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    zassert_true(wrote(" inf crux_log_file: clock set\n"), "%s", content);
    times_of("with a clock", "2028-02-29", &up[0], &wall[0]);
    times_of("a little later", "2028-02-29", &up[1], &wall[1]);
    zassert_within(wall[0], ((12 * 60 + 34) * 60 + 56) * 1000 + 250, 50, "%s", content);
    zassert_true(up[1] - up[0] >= 50, "%s", content);
    zassert_within(wall[1] - wall[0], up[1] - up[0], 1, "%s", content);

    /* A clock that is no longer valid. */
    zassert_equal(crux_realtime_invalidate(), CRUX_OK);
    LOG_INF("no clock again");
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    zassert_false(has_wall_time("no clock again"), "%s", content);

    /* The last hour of Crux Time. */
    set_clock(CRUX_TIME_MAX_UNIX_SECONDS_EXCLUSIVE - 3600, 0u);
    (void)k_msleep(100);
    LOG_INF("at the end");
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    times_of("at the end", "2099-12-31", &up[0], &wall[0]);

    /* A message from before the first moment of Crux Time, written after it. */
    LOG_INF("too early");
    (void)k_msleep(100);
    set_clock(CRUX_TIME_MIN_UNIX_SECONDS, 0u);
    (void)k_msleep(100);
    LOG_INF("at the start");
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    times_of("at the start", "2000-01-01", &up[0], &wall[0]);
    zassert_false(has_wall_time("too early"), "%s", content);

    set_clock(INT64_C(1798068665), 0u); /* For the cases after this one. */
}

static crux_status_t from_interrupt[3];

static void call_from_interrupt(const void *unused)
{
    ARG_UNUSED(unused);
    from_interrupt[0] = crux_log_file_start(ROOT, START);
    from_interrupt[1] = crux_log_file_sync(0u);
    from_interrupt[2] = crux_log_file_stop();
}

ZTEST(log_file, test_j_wrong_calls_are_refused)
{
    char text[CRUX_LOG_FILE_START_TEXT_MAX + 2];
    memset(text, 'x', sizeof(text));
    text[sizeof(text) - 1u] = '\0';
    zassert_equal(crux_log_file_start(ROOT, START), CRUX_ERR_INVALID_STATE);
    zassert_equal(crux_log_file_start(ROOT, NULL), CRUX_ERR_INVALID_ARGUMENT);
    zassert_equal(crux_log_file_start(ROOT, text), CRUX_ERR_INVALID_ARGUMENT);
    zassert_equal(crux_log_file_set_level((crux_log_level_t)5), CRUX_ERR_INVALID_ARGUMENT);
    zassert_equal(crux_log_file_get_status(NULL), CRUX_ERR_INVALID_ARGUMENT);
    irq_offload(call_from_interrupt, NULL);
    for (size_t index = 0; index < ARRAY_SIZE(from_interrupt); ++index) {
        zassert_equal(from_interrupt[index], CRUX_ERR_NOT_SUPPORTED);
    }
    zassert_equal(crux_log_file_stop(), CRUX_OK);
    zassert_equal(crux_log_file_stop(), CRUX_OK);
    zassert_equal(crux_log_file_sync(10u), CRUX_ERR_NOT_READY);
}

/* A message is not in the files while Zephyr's log thread still has it. */
ZTEST(log_file, test_k_a_sync_waits_for_the_log_thread)
{
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    atomic_set(&log_mode, LOG_HOLDS);
    LOG_INF("held back");
    zassert_ok(k_sem_take(&log_reached, K_MSEC(PATIENCE_MS)));
    crux_status_t held = crux_log_file_sync(400u);
    k_sem_give(&log_release);
    zassert_equal(held, CRUX_ERR_TIMEOUT, "%d", (int)held);
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    zassert_true(wrote("held back\n"), "%s", content);
}

static K_THREAD_STACK_DEFINE(helper_stack, 2048);
static struct k_thread helper;
static atomic_t helper_stops;
static crux_status_t helper_result;

static void keep_logging(void *first, void *second, void *third)
{
    ARG_UNUSED(first);
    ARG_UNUSED(second);
    ARG_UNUSED(third);
    while (atomic_get(&helper_stops) == 0) {
        LOG_INF("another thread");
        LOG_INF("another thread");
        LOG_INF("another thread");
        (void)k_msleep(1);
    }
}

static void sync_once(void *first, void *second, void *third)
{
    ARG_UNUSED(first);
    ARG_UNUSED(second);
    ARG_UNUSED(third);
    helper_result = crux_log_file_sync(PATIENCE_MS);
}

static k_tid_t start_helper(k_thread_entry_t entry)
{
    return k_thread_create(&helper, helper_stack, K_THREAD_STACK_SIZEOF(helper_stack), entry, NULL,
                           NULL, NULL, K_LOWEST_APPLICATION_THREAD_PRIO, 0, K_NO_WAIT);
}

/* Messages come faster than the outputs take them, so the log thread always has some. */
ZTEST(log_file, test_l_a_sync_ends_while_others_keep_logging)
{
    atomic_set(&helper_stops, 0);
    atomic_set(&log_mode, LOG_IS_SLOW);
    (void)start_helper(keep_logging);
    (void)k_msleep(200);
    LOG_INF("mine");
    uint32_t dropped = status_now().messages_dropped;
    crux_status_t result = crux_log_file_sync(4u * PATIENCE_MS);
    /* This thread runs before the two that count, so nothing is counted after the answer. */
    bool more_dropped = status_now().messages_dropped != dropped;
    uint32_t left = log_buffered_cnt();
    atomic_set(&helper_stops, 1);
    atomic_set(&log_mode, LOG_WORKS);
    zassert_ok(k_thread_join(&helper, K_MSEC(PATIENCE_MS)));
    /* IO when messages were dropped meanwhile, which this many can cause. The status can show a
     * drop later than the sync does, so IO without a higher count is no error. */
    zassert_true(result == CRUX_ERR_IO || (result == CRUX_OK && !more_dropped), "%d", (int)result);
    zassert_true(left > 0u);
    hand_over();
}

/* The waiter learns of its own write, although a later one has ended before it runs. */
ZTEST(log_file, test_m_a_sync_gets_the_result_of_its_own_write)
{
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    k_sem_reset(&disk_reached);
    k_sem_reset(&disk_release);
    atomic_set(&disk_mode, DISK_HOLDS_THEN_FAILS);
    LOG_INF("for the write that fails");
    k_tid_t waiter = start_helper(sync_once);
    zassert_ok(k_sem_take(&disk_reached, K_MSEC(PATIENCE_MS)));
    k_thread_suspend(waiter);
    k_sem_give(&disk_release);
    for (unsigned wait = 0; wait < 100u && status_now().state != CRUX_LOG_FILE_FAILED; ++wait) {
        (void)k_msleep(10);
    }
    zassert_equal(status_now().state, CRUX_LOG_FILE_FAILED);
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    k_thread_resume(waiter);
    zassert_ok(k_thread_join(&helper, K_MSEC(PATIENCE_MS)));
    zassert_equal(helper_result, CRUX_ERR_IO, "%d", (int)helper_result);
}

ZTEST(log_file, test_n_a_sync_does_not_cross_a_restart)
{
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    atomic_set(&log_mode, LOG_HOLDS);
    LOG_INF("of the first start");
    zassert_ok(k_sem_take(&log_reached, K_MSEC(PATIENCE_MS)));
    (void)start_helper(sync_once);
    (void)k_msleep(50);
    zassert_equal(crux_log_file_stop(), CRUX_OK);
    zassert_equal(crux_log_file_start(ROOT, START), CRUX_OK);
    k_sem_give(&log_release);
    zassert_ok(k_thread_join(&helper, K_MSEC(PATIENCE_MS)));
    zassert_equal(helper_result, CRUX_ERR_NOT_READY, "%d", (int)helper_result);
}

/* Zephyr's count of waiting messages can be too low. The buffer does not run empty before the last
 * message, so only the count could end the wait. */
ZTEST(log_file, test_o_a_sync_does_not_trust_the_count_of_messages)
{
    enum { MESSAGES = 40 };
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    atomic_set(&log_mode, LOG_HOLDS);
    for (unsigned index = 0; index < MESSAGES; ++index) {
        LOG_INF("before mine %u", index);
    }
    LOG_INF("mine, the last");
    zassert_ok(k_sem_take(&log_reached, K_MSEC(PATIENCE_MS)));
    atomic_set(&uncounted, MESSAGES);
    atomic_set(&log_mode, LOG_IS_SLOW);
    k_sem_give(&log_release);
    crux_status_t result = crux_log_file_sync(PATIENCE_MS);
    bool in_file = wrote("mine, the last\n");
    atomic_set(&uncounted, 0);
    atomic_set(&log_mode, LOG_WORKS);
    hand_over();
    zassert_equal(result, CRUX_OK, "%d", (int)result);
    zassert_true(in_file, "%s", content);
}

static K_THREAD_STACK_DEFINE(second_stack, 2048);
static struct k_thread second;
static crux_status_t second_result;

static void sync_too(void *first, void *next, void *third)
{
    ARG_UNUSED(first);
    ARG_UNUSED(next);
    ARG_UNUSED(third);
    second_result = crux_log_file_sync(PATIENCE_MS);
}

static void start_late(void *first, void *next, void *third)
{
    ARG_UNUSED(first);
    ARG_UNUSED(next);
    ARG_UNUSED(third);
    second_result = crux_log_file_start(ROOT, START);
}

static void start_second(k_thread_entry_t entry)
{
    (void)k_thread_create(&second, second_stack, K_THREAD_STACK_SIZEOF(second_stack), entry, NULL,
                          NULL, NULL, K_LOWEST_APPLICATION_THREAD_PRIO, 0, K_NO_WAIT);
    (void)k_msleep(50);
}

/* The second caller comes while a write runs that then loses its message. The write after that one
 * succeeds, and the message is still lost. */
ZTEST(log_file, test_p_a_sync_reports_a_loss_in_the_write_before_its_own)
{
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    uint32_t dropped = status_now().messages_dropped;
    k_sem_reset(&disk_reached);
    k_sem_reset(&disk_release);
    atomic_set(&disk_mode, DISK_HOLDS_THEN_FAILS);
    LOG_INF("lost on the way");
    (void)start_helper(sync_once);
    zassert_ok(k_sem_take(&disk_reached, K_MSEC(PATIENCE_MS)));
    start_second(sync_too);
    k_sem_give(&disk_release);
    zassert_ok(k_thread_join(&helper, K_MSEC(PATIENCE_MS)));
    zassert_ok(k_thread_join(&second, K_MSEC(PATIENCE_MS)));
    zassert_equal(helper_result, CRUX_ERR_IO, "%d", (int)helper_result);
    zassert_true(status_now().messages_dropped > dropped);
    zassert_equal(second_result, CRUX_ERR_IO, "%d", (int)second_result);
}

/* Last, because a panic is for good. It comes in the middle of a pass, and while a sync waits for
 * the log thread and a start waits for the pass. */
ZTEST(log_file, test_z_after_a_panic_nothing_is_written)
{
    zassert_equal(crux_log_file_sync(PATIENCE_MS), CRUX_OK);
    k_sem_reset(&disk_reached);
    k_sem_reset(&disk_release);
    atomic_set(&disk_mode, DISK_HOLDS);
    /* More than a sector, so that the storage holds one of the writes and not the sync. */
    for (unsigned index = 0; index < 20u; ++index) {
        LOG_INF("a message that is long enough to fill a sector %u", index);
    }
    zassert_equal(crux_log_file_sync(200u), CRUX_ERR_TIMEOUT);
    zassert_ok(k_sem_take(&disk_reached, K_MSEC(PATIENCE_MS)));
    atomic_set(&log_mode, LOG_HOLDS);
    LOG_INF("held back");
    zassert_ok(k_sem_take(&log_reached, K_MSEC(PATIENCE_MS)));
    (void)start_helper(sync_once);
    start_second(start_late);
    atomic_val_t calls = atomic_get(&file_calls);
    log_panic();
    LOG_ERR("after the panic");
    k_sem_give(&disk_release);
    (void)k_msleep(300);
    /* Also while the log thread never ends its message. */
    zassert_ok(k_thread_join(&helper, K_MSEC(1000)), "the sync waits on after the panic");
    k_sem_give(&log_release);
    zassert_equal(helper_result, CRUX_ERR_NOT_READY, "%d", (int)helper_result);
    zassert_ok(k_thread_join(&second, K_MSEC(1000)));
    zassert_equal(second_result, CRUX_ERR_NOT_READY, "%d", (int)second_result);
    zassert_equal(status_now().state, CRUX_LOG_FILE_OFF);
    zassert_equal(crux_log_file_sync(100u), CRUX_ERR_NOT_READY);
    zassert_equal(crux_log_file_stop(), CRUX_OK);
    zassert_equal(crux_log_file_start(ROOT, START), CRUX_ERR_NOT_READY);
    zassert_equal(atomic_get(&file_calls), calls, "%ld more File calls",
                  (long)(atomic_get(&file_calls) - calls));
}

ZTEST_SUITE(log_file, NULL, setup, before, NULL, NULL);
