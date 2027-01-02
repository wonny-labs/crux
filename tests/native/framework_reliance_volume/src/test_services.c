/* SPDX-License-Identifier: Apache-2.0 */

/* What a product does with the volume, through the services that it uses: accounts in the
 * credential store, an upload through the File service, the log files, a volume that is full, and
 * the calls of a factory reset. It also counts the threads that use the file system in this image.
 *
 * The image starts from the medium that it finds. On a blank one it prepares the volume first. On
 * the medium of an earlier run it checks that the account, the upload and the log are there, and
 * only the log grows: run_restart.py starts it twice on one medium, in processes of their own,
 * which the case for a restart needs because the start of the framework runs once per program.
 *
 * What this scenario cannot show: SFTP and its threads, anything on a board, stack use or timing.
 */

#include "volume_disk.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/access.h>
#include <crux/app.h>
#include <crux/file.h>
#include <crux/file_service.h>
#include <crux/log_file.h>
#include <crux/logging.h>
#include <crux_access_adapter.h>
#include <storage_port.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#define VOLUME DT_PROP(DT_NODELABEL(crux_framework_storage), mount_point)

#define USER "operator"
#define PASSWORD "quokka vexillum zymurgy"
#define READER "reader"
#define READER_PASSWORD "jackdaw wyvern xylophone"
#define AREA "update"
#define UPLOAD "update.bin"
#define UPLOAD_SIZE (300u * 1024u + 77u)
#define LOG_STORED "a line of the first start"
#define LOG_AFTER_FULL "a line after the volume was full"
/* Longer than the longest wait of the file log after an error. */
#define LOG_SYNC_MS 70000u

static const crux_access_origin_t origin = {CRUX_ACCESS_CHANNEL_SERIAL, {0}, 0u};
static uint8_t image[UPLOAD_SIZE];
static uint8_t found[UPLOAD_SIZE];
static bool second_start;

/* The threads that Reliance Edge has asked about. */
uint32_t __real_RedOsTaskId(void);
uint32_t __wrap_RedOsTaskId(void);

static struct k_spinlock users_lock;
static k_tid_t users[CONFIG_CRUX_FS_RELIANCE_EDGE_TASK_COUNT + 1];
static size_t user_count;

uint32_t __wrap_RedOsTaskId(void)
{
    const k_tid_t self = k_current_get();
    const k_spinlock_key_t key = k_spin_lock(&users_lock);
    size_t i = 0;

    while (i < user_count && users[i] != self) {
        i++;
    }
    if (i == user_count && user_count < ARRAY_SIZE(users)) {
        users[user_count++] = self;
    }
    k_spin_unlock(&users_lock, key);
    return __real_RedOsTaskId();
}

static crux_access_session_t login(const char *user, const char *password)
{
    crux_access_session_t session = {0u};
    uint32_t retry_after_ms = 0u;

    zassert_equal(crux_access_login_password(user, password, strlen(password), &origin, &session,
                                             &retry_after_ms),
                  CRUX_ACCESS_OK, "login of %s", user);
    return session;
}

static void upload(crux_access_session_t session)
{
    crux_file_service_transfer_t *transfer = NULL;

    zassert_equal(crux_file_service_open(session, AREA, UPLOAD, CRUX_FILE_SERVICE_OPEN_MANAGED,
                                         sizeof image, &transfer),
                  CRUX_FILE_SERVICE_OK);
    for (size_t offset = 0; offset < sizeof image;) {
        size_t moved = 0u;

        /* Not a multiple of the block, as a network transfer is not. */
        zassert_equal(crux_file_service_write(session, transfer, offset, image + offset,
                                              MIN(1400u, sizeof image - offset), &moved),
                      CRUX_FILE_SERVICE_OK, "at %zu", offset);
        zassert_true(moved > 0u);
        offset += moved;
    }
    zassert_equal(crux_file_service_commit(session, &transfer), CRUX_FILE_SERVICE_OK);
}

static void check_upload(crux_access_session_t session)
{
    crux_file_service_transfer_t *transfer = NULL;
    uint64_t size = 0u;

    zassert_equal(
        crux_file_service_open(session, AREA, UPLOAD, CRUX_FILE_SERVICE_OPEN_READ, 0u, &transfer),
        CRUX_FILE_SERVICE_OK);
    zassert_equal(crux_file_service_size(session, transfer, &size), CRUX_FILE_SERVICE_OK);
    zassert_equal(size, sizeof image);
    for (size_t offset = 0; offset < sizeof found;) {
        size_t moved = 0u;

        zassert_equal(crux_file_service_read(session, transfer, offset, found + offset,
                                             sizeof found - offset, &moved),
                      CRUX_FILE_SERVICE_OK, "at %zu", offset);
        zassert_true(moved > 0u);
        offset += moved;
    }
    zassert_mem_equal(found, image, sizeof image);
    zassert_equal(crux_file_service_close(&transfer), CRUX_FILE_SERVICE_OK);
}

static void log_and_sync(const char *text)
{
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "services", text), CRUX_OK);
    zassert_equal(crux_log_file_sync(LOG_SYNC_MS), CRUX_OK, "%s", text);
}

/* Whether one of the log files holds the text. */
static bool logged(const char *text)
{
    static char content[CONFIG_CRUX_LOG_FILE_FILE_BYTES + 1];
    crux_file_dir_t *dir = NULL;
    bool found_text = false;
    bool end = false;

    zassert_equal(crux_file_dir_open(STORAGE_PORT_LOGS_ROOT, &dir), CRUX_FILE_OK);
    while (!found_text) {
        char name[64];
        crux_file_info_t info = {0};
        crux_file_t *file = NULL;
        size_t got = 0u;

        zassert_equal(crux_file_dir_read(dir, name, sizeof name, &info, &end), CRUX_FILE_OK);
        if (end) {
            break;
        }
        zassert_equal(crux_file_open_at(STORAGE_PORT_LOGS_ROOT, name, CRUX_FILE_READ, &file),
                      CRUX_FILE_OK, "%s", name);

        const crux_file_result_t read = crux_file_read(file, content, sizeof content - 1u, &got);

        zassert_true(read == CRUX_FILE_OK || read == CRUX_FILE_PARTIAL, "%s: %d", name, (int)read);
        zassert_equal(crux_file_close(&file), CRUX_FILE_OK);
        content[got] = '\0';
        found_text = strstr(content, text) != NULL;
    }
    zassert_equal(crux_file_dir_close(&dir), CRUX_FILE_OK);
    return found_text;
}

/* The suite has the name of the shared cases, because Twister expects the names that it finds in
 * this folder from every scenario of the folder. */
ZTEST_SUITE(persistent_volume, NULL, NULL, NULL, NULL, NULL);

ZTEST(persistent_volume, test_01_the_framework_mounts_the_volume_itself)
{
    for (size_t i = 0; i < sizeof image; i++) {
        image[i] = (uint8_t)(i * 31u + i / 251u + 1u);
    }
    /* Only a medium of an earlier run mounts here. The framework then mounts it on its own. */
    second_start = fs_mount(volume()) == 0;
    if (second_start) {
        zassert_ok(fs_unmount(volume()));
    } else {
        volume_format();
    }
    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);

    const char *log = volume_log();

    zassert_not_null(strstr(log, "phase storage access ok"), "%s", log);
    zassert_is_null(strstr(log, "file area not bound"), "%s", log);
    zassert_not_null(strstr(log, "file log on level=info"), "%s", log);
    TC_PRINT("start on a volume that %s\n", second_start ? "an earlier run left" : "is new");
}

ZTEST(persistent_volume, test_02_an_account_and_an_upload_are_stored)
{
    if (second_start) {
        ztest_test_skip();
    }
    zassert_equal(crux_access_provision_first_account(USER, PASSWORD, strlen(PASSWORD),
                                                      "administrator", &origin),
                  CRUX_ACCESS_OK);
    crux_access_session_t session = login(USER, PASSWORD);

    upload(session);
    /* A replacement, as the second update of a device is. */
    image[0] ^= 0xffu;
    upload(session);
    check_upload(session);
    image[0] ^= 0xffu;
    upload(session);
    check_upload(session);
    crux_access_logout(&session);
    log_and_sync(LOG_STORED);
    zassert_true(logged(LOG_STORED));
}

ZTEST(persistent_volume, test_03_the_account_and_the_upload_survive_a_restart)
{
    if (!second_start) {
        ztest_test_skip();
    }
    /* The store holds an account, so nobody can make a first one. */
    zassert_equal(crux_access_provision_first_account("intruder", PASSWORD, strlen(PASSWORD),
                                                      "administrator", &origin),
                  CRUX_ACCESS_ERR_DENIED);
    crux_access_session_t session = login(USER, PASSWORD);

    check_upload(session);
    crux_access_logout(&session);
    zassert_true(logged(LOG_STORED), "the log of the first start");
    zassert_true(logged(LOG_AFTER_FULL), "the log of the first start");
}

/* Fill the volume to the last block that a file can have. */
static void fill_the_volume(void)
{
    static uint8_t block[4096];
    struct fs_file_t file;
    ssize_t written;

    memset(block, 0x5a, sizeof block);
    fs_file_t_init(&file);
    zassert_ok(fs_open(&file, VOLUME "/filler", FS_O_CREATE | FS_O_WRITE));
    do {
        written = fs_write(&file, block, sizeof block);
    } while (written > 0);
    zassert_equal(written, -ENOSPC);
    zassert_ok(fs_close(&file));
}

/* A full volume must not lock out the people who can empty it, and a change of the accounts either
 * takes effect or answers an error and changes nothing. */
ZTEST(persistent_volume, test_04_a_full_volume_keeps_the_accounts)
{
    if (second_start) {
        ztest_test_skip();
    }
    fill_the_volume();

    crux_access_session_t session = login(USER, PASSWORD);
    crux_access_result_t created = crux_access_account_create(
        session, READER, "read-only", READER_PASSWORD, strlen(READER_PASSWORD));

    /* The file log may find no room now. It must go on by itself once there is some. */
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "services", "a line on the full volume"), CRUX_OK);
    (void)crux_log_file_sync(1000u);

    TC_PRINT("an account on a full volume: result %d\n", (int)created);
    zassert_true(created == CRUX_ACCESS_OK || created == CRUX_ACCESS_ERR_STORE, "%d", (int)created);
    check_upload(session);

    zassert_ok(fs_unlink(VOLUME "/filler"), "a full volume cannot be emptied");
    log_and_sync(LOG_AFTER_FULL);
    zassert_true(logged(LOG_AFTER_FULL));
    if (created != CRUX_ACCESS_OK) {
        zassert_equal(crux_access_account_create(session, READER, "read-only", READER_PASSWORD,
                                                 strlen(READER_PASSWORD)),
                      CRUX_ACCESS_OK);
    }
    crux_access_session_t reader = login(READER, READER_PASSWORD);

    check_upload(reader);
    zassert_equal(crux_file_service_remove(reader, AREA, UPLOAD), CRUX_FILE_SERVICE_ERR_DENIED);
    crux_access_logout(&reader);

    zassert_equal(crux_access_account_remove(session, READER), CRUX_ACCESS_OK);
    crux_access_logout(&session);
}

/* The factory reset empties a root with these calls. Another listing of the volume stays open
 * meanwhile, as the listing of an SFTP client does. */
ZTEST(persistent_volume, test_05_the_calls_of_a_factory_reset_empty_the_file_area)
{
    char name[64];
    bool directory = false;
    bool end = false;
    unsigned int removed = 0u;
    struct fs_dir_t listing;

    if (second_start) {
        ztest_test_skip();
    }
    fs_dir_t_init(&listing);
    zassert_ok(fs_opendir(&listing, VOLUME));
    for (;;) {
        zassert_equal(crux_framework_storage_port_first_entry(STORAGE_PORT_FILES_ROOT, "", name,
                                                              sizeof name, &directory, &end),
                      STORAGE_PORT_OK);
        if (end) {
            break;
        }
        zassert_false(directory);
        zassert_equal(crux_framework_storage_port_remove_entry(STORAGE_PORT_FILES_ROOT, name),
                      STORAGE_PORT_OK, "%s", name);
        removed++;
    }
    zassert_ok(fs_closedir(&listing));
    zassert_equal(removed, 1u);

    /* The device goes on with the same accounts, and leaves the upload for the next start. */
    crux_access_session_t session = login(USER, PASSWORD);

    upload(session);
    check_upload(session);
    crux_access_logout(&session);
}

ZTEST(persistent_volume, test_06_the_threads_that_use_the_volume_are_counted)
{
    for (size_t i = 0; i < user_count; i++) {
        TC_PRINT("thread %zu of the volume: %s\n", i + 1u, k_thread_name_get(users[i]));
    }
    TC_PRINT("threads that use the volume: %zu of %d\n", user_count,
             CONFIG_CRUX_FS_RELIANCE_EDGE_TASK_COUNT);
    zassert_true(user_count >= 1u);
    zassert_true(user_count <= CONFIG_CRUX_FS_RELIANCE_EDGE_TASK_COUNT);
}
