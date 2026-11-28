/* SPDX-License-Identifier: Apache-2.0 */

/* The storage start of the base composition when the volume cannot be used, built as a product
 * builds it: the framework comes from the Zephyr module of this repository and the Kconfig symbol
 * CONFIG_CRUX_CONTROLLER_FRAMEWORK, the test calls the start function of <controller/framework.h>,
 * and the CMake file of this scenario names no source or include directory of this repository. The
 * framework mounts the volume of the devicetree entry controller_storage, formats it only when it
 * does not mount and the image has the formatting service, and binds the two directories of the
 * credential store as Crux File roots; this scenario shows the two failures of that path that a
 * product can meet, one per image (testcase.yaml):
 *
 *   no_format           the blank RAM disk does not mount, and the image has no formatting service
 *                       (CONFIG_FILE_SYSTEM_MKFS=n): the storage step fails, nothing is formatted,
 *                       File stays not ready, and the start goes on without web management.
 *   store_root_refused  the volume mounts, and a regular file stands where the store directory
 *                       "secure-a" goes: the binding of the store roots fails, the storage step
 *                       fails, the volume is not formatted and the file keeps its bytes, the store
 *                       roots stay unbound, and the start goes on without web management. The
 *                       framework creates the directory "secure-b" before it binds, so that
 *                       directory is on the volume afterwards; nothing else is added.
 *
 * Both images start the framework in their first case, so a failed step leaves the controller
 * running, and the start function still returns CONTROLLER_FRAMEWORK_OK (<controller/framework.h>).
 *
 * What this scenario cannot show: a volume on a real medium, a damaged file system on one, or a
 * retry: the framework mounts and binds once per boot. The test uses Zephyr's file system API
 * directly to prepare and read the volume; the framework is reached only through its start
 * function. */

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <controller/framework.h>
#include <crux/file.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/ztest.h>

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))
#define STORAGE_NODE DT_NODELABEL(controller_storage)

/* The File roots of the credential store, as framework/src/storage_port.h numbers them. */
#define STORE_ROOT_A 1
#define STORE_ROOT_B 2

/* The volume object that Zephyr declares for the fstab entry; the framework mounts the same one. */
FS_FSTAB_DECLARE_ENTRY(STORAGE_NODE);

static char log_text[16384];
static size_t log_length;

static struct fs_mount_t *volume(void)
{
    return &FS_FSTAB_ENTRY(STORAGE_NODE);
}

/* Everything that Crux Logging wrote since the last call, appended to what was read before. */
static const char *drain_log(void)
{
    log_flush();
    log_length += uart_emul_get_tx_data(LOG_UART, (uint8_t *)log_text + log_length,
                                        sizeof log_text - 1u - log_length);
    log_text[log_length] = '\0';
    return log_text;
}

/* Every File root that the framework binds for its store and the default root stay not ready. */
static void expect_file_is_not_ready(void)
{
    static const crux_file_root_t roots[] = {CRUX_FILE_ROOT_DEFAULT, STORE_ROOT_A, STORE_ROOT_B};

    for (size_t i = 0; i < ARRAY_SIZE(roots); i++) {
        crux_file_t *file = NULL;

        zassert_equal(crux_file_open_at(roots[i], "probe", CRUX_FILE_CREATE_REPLACE, &file),
                      CRUX_FILE_ERR_NOT_READY, "root %u", (unsigned)roots[i]);
        zassert_is_null(file);
    }
}

/* The start went on past the failed storage step, without web management and its listener. */
static void expect_start_without_web_management(const char *log, const char *refused_at)
{
    zassert_not_null(strstr(log, refused_at), "%s", log);
    zassert_not_null(strstr(log, "phase storage access failed"), "%s", log);
    zassert_not_null(strstr(log, "phase web management failed"), "%s", log);
    zassert_is_null(strstr(log, "https management started"), "%s", log);
    zassert_not_null(strstr(log, "startup done"), "%s", log);
}

ZTEST_SUITE(storage_port, NULL, NULL, NULL, NULL, NULL);

#ifndef CONFIG_FILE_SYSTEM_MKFS

/* A blank volume that does not mount, in an image without the formatting service: the storage step
 * fails and the start goes on. */
ZTEST(storage_port, test_01_a_volume_that_does_not_mount_fails_the_storage_step)
{
    zassert_true(device_is_ready(LOG_UART));
    zassert_equal(controller_framework_start(NULL), CONTROLLER_FRAMEWORK_OK);
    expect_start_without_web_management(drain_log(), "management start refused at medium");
}

/* The failed mount formatted nothing: the volume still does not mount (and is not mounted already),
 * and File is not ready. */
ZTEST(storage_port, test_02_a_failed_mount_formats_nothing_and_leaves_file_not_ready)
{
    const int mounted = fs_mount(volume());

    zassert_not_equal(mounted, 0, "the volume mounts: something formatted it");
    zassert_not_equal(mounted, -EBUSY, "the volume is mounted already");
    expect_file_is_not_ready();
}

#else /* CONFIG_FILE_SYSTEM_MKFS */

#define FILE_IN_THE_WAY "secure-a"
#define FILE_TEXT "a file where a store directory goes"

static void path_of(char *path, size_t capacity, const char *name)
{
    zassert_true(snprintf(path, capacity, "%s/%s", volume()->mnt_point, name) < (int)capacity);
}

/* The volume mounts, and a regular file stands where the framework puts the store directory
 * "secure-a": the binding of the store roots fails (the log names the step "store roots"), the
 * storage step fails and the start goes on. That File is what refuses the root is inferred, not
 * observed: Crux's contract (<crux/file_zephyr.h>) answers CRUX_FILE_ERR_NOT_SUPPORTED for a path
 * that is not a directory, and the zone's mkdir accepts an existing entry. The test formats the
 * blank RAM disk itself, as FatFs names it (the mount point without its leading slash), writes the
 * file and unmounts before the start. */
ZTEST(storage_port, test_01_a_store_root_that_file_refuses_fails_the_storage_step)
{
    char path[64];
    struct fs_file_t file;

    zassert_true(device_is_ready(LOG_UART));
    zassert_equal(fs_mkfs(volume()->type, (uintptr_t)(volume()->mnt_point + 1), NULL, 0), 0);
    zassert_equal(fs_mount(volume()), 0);
    path_of(path, sizeof path, FILE_IN_THE_WAY);
    fs_file_t_init(&file);
    zassert_equal(fs_open(&file, path, FS_O_CREATE | FS_O_WRITE), 0);
    zassert_equal(fs_write(&file, FILE_TEXT, sizeof FILE_TEXT - 1u),
                  (ssize_t)(sizeof FILE_TEXT - 1u));
    zassert_equal(fs_close(&file), 0);
    zassert_equal(fs_unmount(volume()), 0);

    zassert_equal(controller_framework_start(NULL), CONTROLLER_FRAMEWORK_OK);
    expect_start_without_web_management(drain_log(), "management start refused at store roots");
}

/* The refused bind left the file with its bytes and the store roots unbound; the only addition is
 * the directory "secure-b", which the framework creates before it binds. The framework keeps the
 * volume mounted, so it is read in place. */
ZTEST(storage_port, test_02_a_refused_bind_leaves_the_volume_and_file_not_ready)
{
    char path[64];
    char text[sizeof FILE_TEXT];
    struct fs_dirent entry;
    struct fs_file_t file;

    path_of(path, sizeof path, FILE_IN_THE_WAY);
    zassert_equal(fs_stat(path, &entry), 0, "the file is gone");
    zassert_equal(entry.type, FS_DIR_ENTRY_FILE, "the file became something else");
    zassert_equal(entry.size, sizeof FILE_TEXT - 1u);
    fs_file_t_init(&file);
    zassert_equal(fs_open(&file, path, FS_O_READ), 0);
    zassert_equal(fs_read(&file, text, sizeof text - 1u), (ssize_t)(sizeof text - 1u));
    zassert_equal(fs_close(&file), 0);
    text[sizeof text - 1u] = '\0';
    zassert_str_equal(text, FILE_TEXT);
    path_of(path, sizeof path, "secure-b");
    zassert_equal(fs_stat(path, &entry), 0, "the framework made no directory secure-b");
    zassert_equal(entry.type, FS_DIR_ENTRY_DIR);
    expect_file_is_not_ready();
}

#endif /* CONFIG_FILE_SYSTEM_MKFS */
