#include <crux/file.h>
#include <zephyr/fs/fs.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_msg.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

/* Counts the error messages of the image. The log runs in immediate mode, so a message is counted
 * before the call that logs it returns. */
static atomic_t errors;

static void count_error(const struct log_backend *const backend, union log_msg_generic *msg)
{
    ARG_UNUSED(backend);
    if (log_msg_get_level(&msg->log) == LOG_LEVEL_ERR) {
        atomic_inc(&errors);
    }
}

static void ignore_panic(const struct log_backend *const backend)
{
    ARG_UNUSED(backend);
}

static const struct log_backend_api error_counter_api = {
    .process = count_error,
    .panic = ignore_panic,
};
LOG_BACKEND_DEFINE(error_counter, error_counter_api, true);

ZTEST(file_fatfs, test_open_of_an_absent_file_logs_no_error)
{
    crux_file_t *file = NULL;
    atomic_clear(&errors);
    zassert_equal(crux_file_open("nolog", CRUX_FILE_READ, &file), CRUX_FILE_ERR_NOT_FOUND);
    zassert_is_null(file);
    zassert_equal(crux_file_open("nolog", CRUX_FILE_READ_WRITE, &file), CRUX_FILE_ERR_NOT_FOUND);
    zassert_is_null(file);
    zassert_equal(atomic_get(&errors), 0);
}

ZTEST(file_fatfs, test_remove_of_an_absent_file_logs_no_error)
{
    atomic_clear(&errors);
    zassert_equal(crux_file_remove("nolog"), CRUX_FILE_ERR_NOT_FOUND);
    zassert_equal(atomic_get(&errors), 0);
}

/* A directory with an entry, under the stored name of the File name "dir": it exists, so the native
 * call runs, fails and logs. */
ZTEST(file_fatfs, test_native_open_and_remove_failures_still_log_an_error)
{
    crux_file_t *file = NULL;
    zassert_ok(fs_mkdir("/RAM:/files/f646972"));
    zassert_ok(fs_mkdir("/RAM:/files/f646972/entry"));

    atomic_clear(&errors);
    zassert_equal(crux_file_open("dir", CRUX_FILE_READ, &file), CRUX_FILE_ERR_NOT_FOUND);
    zassert_is_null(file);
    zassert_equal(atomic_get(&errors), 1);
    zassert_equal(crux_file_remove("dir"), CRUX_FILE_ERR_ACCESS);
    zassert_equal(atomic_get(&errors), 2);

    zassert_ok(fs_unlink("/RAM:/files/f646972/entry"));
    zassert_ok(fs_unlink("/RAM:/files/f646972"));
}
