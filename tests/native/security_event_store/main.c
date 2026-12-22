/* SPDX-License-Identifier: Apache-2.0 */
/* The security event store on LittleFS over a RAM disk, with the real drain thread and the real
 * Zephyr Thread, Sync, Time and File providers. A run emits, stops, unmounts and mounts the volume
 * again, starts the component again, and finds the earlier lines with the new ones after them. This
 * is one process and one RAM disk: it is not evidence of a power cut or a reset of the board. */
#include <crux/file_zephyr.h>
#include <crux/logging.h>
#include <crux/security_event.h>
#include <crux/security_event_store.h>
#include <crux/thread.h>

#include "security_event_test.h"

#include <stdio.h>
#include <string.h>
#include <zephyr/fs/fs.h>
#include <zephyr/fs/littlefs.h>
#include <zephyr/ztest.h>

#define ROOT_REMOUNT ((crux_file_root_t)1)
#define ROOT_TORN ((crux_file_root_t)2)

FS_LITTLEFS_DECLARE_DEFAULT_CONFIG(storage);
static struct fs_mount_t mount = {
    .type = FS_LITTLEFS,
    .mnt_point = "/lfs",
    .fs_data = &storage,
    .storage_dev = (void *)"SD",
    .flags = FS_MOUNT_FLAG_USE_DISK_ACCESS | FS_MOUNT_FLAG_NO_FORMAT,
};

/* Logging is not in this image: the drain's log writes are counted here. */
static atomic_t log_lines;

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the stubbed library signature.
crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    (void)level;
    (void)tag;
    (void)text;
    atomic_inc(&log_lines);
    return CRUX_OK;
}

/* The read path is not used here. */
crux_access_result_t crux_access_check(crux_access_session_t session, const char *permission)
{
    (void)session;
    (void)permission;
    return CRUX_ACCESS_ERR_DENIED;
}

static char content[8192];

static size_t read_file(crux_file_root_t root, const char *name)
{
    crux_file_t *file = NULL;
    size_t count = 0;
    zassert_equal(crux_file_open_at(root, name, CRUX_FILE_READ, &file), CRUX_FILE_OK);
    zassert_equal(crux_file_read(file, content, sizeof(content) - 1u, &count), CRUX_FILE_OK);
    content[count] = '\0';
    zassert_equal(crux_file_close(&file), CRUX_FILE_OK);
    return count;
}

static void emit(const char *user)
{
    const crux_security_event_t event = {
        .id = CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED,
        .result = CRUX_SECURITY_EVENT_DENIED,
        .channel = 2, /* Web. */
        .user = user,
        .subject = "config.save",
    };
    crux_security_event_emit(&event);
}

/* As a program that starts: the component from nothing, the store attached, the drain started. */
static void start_component(crux_file_root_t root)
{
    crux_security_event_test_reset();
    zassert_equal(crux_security_event_init(NULL, 0), CRUX_OK);
    zassert_equal(crux_security_event_store_attach(root), CRUX_OK);
    zassert_equal(crux_security_event_start(), CRUX_OK);
}

/* Until every line has been handed on, then the drain stops, which closes the file. */
static void stop_component(uint32_t lines)
{
    crux_security_event_stats_t stats = {0};
    for (unsigned wait = 0; wait < 5000u; ++wait) {
        zassert_equal(crux_security_event_get_stats(&stats), CRUX_OK);
        if (stats.delivered + stats.log_errors >= lines) {
            break;
        }
        (void)crux_thread_sleep_for(crux_duration_from_ms(1));
    }
    zassert_equal(stats.delivered, lines, "delivered %u of %u", stats.delivered, lines);
    zassert_equal(stats.sink_errors, 0u, "%u lines did not reach the store", stats.sink_errors);
    zassert_equal(crux_security_event_test_stop_drain(), CRUX_OK);
}

static void *setup(void)
{
    zassert_ok(fs_mkfs(FS_LITTLEFS, (uintptr_t) "SD", &storage, FS_MOUNT_FLAG_USE_DISK_ACCESS));
    zassert_ok(fs_mount(&mount));
    /* One root for each case, so that neither depends on the order of the cases. */
    zassert_ok(fs_mkdir("/lfs/remount"));
    zassert_ok(fs_mkdir("/lfs/torn"));
    zassert_equal(crux_file_zephyr_bind_root(ROOT_REMOUNT, "/lfs/remount"), CRUX_FILE_OK);
    zassert_equal(crux_file_zephyr_bind_root(ROOT_TORN, "/lfs/torn"), CRUX_FILE_OK);
    return NULL;
}

/* Criterion 4: the earlier lines are found after the restart, and the new ones follow them. */
ZTEST(security_event_store, test_lines_survive_a_remount_and_the_next_ones_follow)
{
    start_component(ROOT_REMOUNT);
    emit("first");
    emit("second");
    stop_component(2);

    /* The same in-process RAM disk, so this is not persistence evidence. */
    zassert_ok(fs_unmount(&mount));
    zassert_ok(fs_mount(&mount));

    start_component(ROOT_REMOUNT);
    emit("third");
    stop_component(1);

    read_file(ROOT_REMOUNT, "events-0000000001.log");
    const char *first = strstr(content, " user=first ");
    const char *second = strstr(content, " user=second ");
    const char *third = strstr(content, " user=third ");
    zassert_not_null(first, "%s", content);
    zassert_not_null(second);
    zassert_not_null(third);
    zassert_true(first < second && second < third);
    /* The new run numbers from 1 again: two runs, three whole lines. */
    unsigned lines = 0;
    for (const char *at = content; *at != '\0'; ++at) {
        lines += *at == '\n' ? 1u : 0u;
    }
    zassert_equal(lines, 3u, "%s", content);
    zassert_equal(content[strlen(content) - 1u], '\n');
    zassert_equal(strncmp(content, "evt=access.login_failed seq=1 ", 30), 0, "%s", content);
}

/* Criterion 5 on the real file system: a file that ends in a part of a line opens, the part is
 * closed and marked, and the next event is whole. */
ZTEST(security_event_store, test_a_torn_last_line_is_closed_before_the_next)
{
    static const char old[] = "evt=access.login_ok seq=1 up=5 clock=none res=ok\n";
    static const char torn[] = "evt=access.login_ok seq=9 up=12";
    crux_file_t *file = NULL;
    size_t count = 0;
    zassert_equal(
        crux_file_open_at(ROOT_TORN, "events-0000000001.log", CRUX_FILE_CREATE_REPLACE, &file),
        CRUX_FILE_OK);
    zassert_equal(crux_file_write(file, old, strlen(old), &count), CRUX_FILE_OK);
    zassert_equal(crux_file_close(&file), CRUX_FILE_OK);
    zassert_equal(
        crux_file_open_at(ROOT_TORN, "events-0000000100.log", CRUX_FILE_CREATE_REPLACE, &file),
        CRUX_FILE_OK);
    zassert_equal(crux_file_write(file, torn, strlen(torn), &count), CRUX_FILE_OK);
    zassert_equal(crux_file_close(&file), CRUX_FILE_OK);

    start_component(ROOT_TORN);
    emit("after");
    stop_component(1);

    read_file(ROOT_TORN, "events-0000000100.log");
    zassert_equal(
        strncmp(content, "#vt=access.login_ok seq=9 up=12\nevt=access.login_failed seq=1 ", 62), 0,
        "%s", content);
    zassert_not_null(strstr(content, " user=after "));
    zassert_equal(content[strlen(content) - 1u], '\n');
    /* The newest is 100, so file 1 is outside the window of four and went. */
    crux_file_info_t info;
    zassert_equal(crux_file_stat(ROOT_TORN, "events-0000000001.log", &info),
                  CRUX_FILE_ERR_NOT_FOUND);
}

ZTEST_SUITE(security_event_store, NULL, setup, NULL, NULL, NULL);
