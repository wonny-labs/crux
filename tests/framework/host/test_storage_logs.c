/* SPDX-License-Identifier: Apache-2.0 */

/* The directories of the storage step (framework/compose/storage_mount.c) against a fake file
 * system: their names, the roots and byte limits of the file log and of the crash records, the
 * question whether the volume holds what the image may write, and the directories that a factory
 * reset empties. How Crux File counts against the limit is for its own tests, and what a real file
 * system answers for the native_sim scenarios. */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "storage_port.h"

#include <crux/file.h>
#include <crux/file_zephyr.h>
#include <zephyr/fs/fs.h>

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

struct fs_mount_t stand_in_entry_crux_framework_storage = {.mnt_point = "/VOL:"};

static int mkdir_result;
static int statvfs_result;
static int statvfs_calls;
static struct fs_statvfs volume_info;
static crux_file_result_t bind_result;
static crux_file_root_t bound_root;
static char bound_path[64];
static uint64_t bound_limit;
static char removed[64];

int fs_mount(struct fs_mount_t *mount)
{
    (void)mount;
    return 0;
}

int fs_mkdir(const char *path)
{
    (void)path;
    return mkdir_result;
}

int fs_unlink(const char *path)
{
    (void)snprintf(removed, sizeof removed, "%s", path);
    return 0;
}

int fs_statvfs(const char *path, struct fs_statvfs *info)
{
    CHECK(strcmp(path, "/VOL:") == 0);
    statvfs_calls++;
    *info = volume_info;
    return statvfs_result;
}

int fs_stat(const char *path, struct fs_dirent *entry)
{
    (void)path;
    (void)entry;
    return -EIO;
}

void fs_dir_t_init(struct fs_dir_t *dir)
{
    (void)dir;
}

int fs_opendir(struct fs_dir_t *dir, const char *path)
{
    (void)dir;
    (void)path;
    return -EIO;
}

int fs_readdir(struct fs_dir_t *dir, struct fs_dirent *entry)
{
    (void)dir;
    (void)entry;
    return -EIO;
}

int fs_closedir(struct fs_dir_t *dir)
{
    (void)dir;
    return 0;
}

crux_file_result_t crux_file_dir_open(crux_file_root_t root, crux_file_dir_t **out)
{
    (void)root;
    (void)out;
    return CRUX_FILE_ERR_IO;
}

crux_file_result_t crux_file_dir_read(crux_file_dir_t *dir, char *name, size_t size,
                                      crux_file_info_t *info, bool *end)
{
    (void)dir;
    (void)name;
    (void)size;
    (void)info;
    (void)end;
    return CRUX_FILE_ERR_IO;
}

crux_file_result_t crux_file_dir_close(crux_file_dir_t **dir)
{
    (void)dir;
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_zephyr_bind(const char *root)
{
    (void)root;
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_zephyr_bind_root(crux_file_root_t root, const char *path)
{
    bound_root = root;
    (void)snprintf(bound_path, sizeof bound_path, "%s", path);
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_zephyr_bind_root_limited(crux_file_root_t root, const char *path,
                                                      uint64_t max_bytes)
{
    bound_root = root;
    (void)snprintf(bound_path, sizeof bound_path, "%s", path);
    bound_limit = max_bytes;
    return bind_result;
}

static void volume_of(unsigned long unit, unsigned long blocks)
{
    mkdir_result = 0;
    statvfs_result = 0;
    volume_info = (struct fs_statvfs){.f_frsize = unit, .f_blocks = blocks};
    bind_result = CRUX_FILE_OK;
    bound_limit = 0u;
}

static void the_root_has_a_directory_and_a_limit_of_its_own(void)
{
    volume_of(4096u, 1024u);
    CHECK(crux_framework_storage_port_logs_bind(8u, 65536u) == STORAGE_PORT_OK);
    CHECK(bound_root == STORAGE_PORT_LOGS_ROOT);
    CHECK(strcmp(bound_path, "/VOL:/log") == 0);
    CHECK(bound_limit == (uint64_t)8u * 65536u);
}

/* Crux File counts each file in whole units, so a limit of the plain product would refuse the last
 * bytes of the last file. */
static void the_limit_counts_each_file_in_whole_units(void)
{
    volume_of(4096u, 1024u);
    CHECK(crux_framework_storage_port_logs_bind(3u, 10000u) == STORAGE_PORT_OK);
    CHECK(bound_limit == (uint64_t)3u * 12288u);
}

static void a_root_that_cannot_be_bound_says_why(void)
{
    volume_of(4096u, 1024u);
    mkdir_result = -EIO;
    CHECK(crux_framework_storage_port_logs_bind(8u, 65536u) == STORAGE_PORT_ERR_LAYOUT);
    CHECK(bound_limit == 0u);
    mkdir_result = -EEXIST;
    CHECK(crux_framework_storage_port_logs_bind(8u, 65536u) == STORAGE_PORT_OK);
    bind_result = CRUX_FILE_ERR_INVALID_STATE;
    CHECK(crux_framework_storage_port_logs_bind(8u, 65536u) == STORAGE_PORT_ERR_ALREADY_BOUND);
    bind_result = CRUX_FILE_ERR_NOT_FOUND;
    CHECK(crux_framework_storage_port_logs_bind(8u, 65536u) == STORAGE_PORT_ERR_BIND);
    volume_of(0u, 1024u);
    CHECK(crux_framework_storage_port_logs_bind(8u, 65536u) == STORAGE_PORT_ERR_BIND);
    volume_of(4096u, 1024u);
    statvfs_result = -EIO;
    CHECK(crux_framework_storage_port_logs_bind(8u, 65536u) == STORAGE_PORT_ERR_BIND);
}

/* The limit is 524288 bytes in these volumes of 1 MiB, of 8 GiB, which is more than 32 bits hold,
 * and of one unit too few. */
static void the_volume_holds_up_to_its_own_size(void)
{
    bool fit = false;

    volume_of(4096u, 256u);
    CHECK(crux_framework_storage_port_logs_bind(8u, 65536u) == STORAGE_PORT_OK);
    statvfs_calls = 0;
    CHECK(crux_framework_storage_port_volume_fits(524288u, &fit) == STORAGE_PORT_OK && fit);
    CHECK(crux_framework_storage_port_volume_fits(524289u, &fit) == STORAGE_PORT_OK && !fit);
    volume_of(4096u, 2097152u);
    CHECK(crux_framework_storage_port_logs_bind(8u, 65536u) == STORAGE_PORT_OK);
    CHECK(crux_framework_storage_port_volume_fits(8589410304u, &fit) == STORAGE_PORT_OK && fit);
    CHECK(crux_framework_storage_port_volume_fits(8589410305u, &fit) == STORAGE_PORT_OK && !fit);
    volume_of(4096u, 127u);
    CHECK(crux_framework_storage_port_logs_bind(8u, 65536u) == STORAGE_PORT_OK);
    CHECK(crux_framework_storage_port_volume_fits(0u, &fit) == STORAGE_PORT_OK && !fit);
    /* Only the bindings asked the volume. */
    CHECK(statvfs_calls == 2);
}

static void without_the_root_nothing_is_said_about_the_size(void)
{
    bool fit = true;

    volume_of(4096u, 256u);
    bind_result = CRUX_FILE_ERR_NOT_FOUND;
    CHECK(crux_framework_storage_port_logs_bind(8u, 65536u) == STORAGE_PORT_ERR_BIND);
    CHECK(crux_framework_storage_port_volume_fits(0u, &fit) == STORAGE_PORT_ERR_BIND && fit);
}

/* Files of 10000 bytes take 12288 each on this volume, and one block is for the others. */
static void the_logs_fit_as_the_limit_counts_them(void)
{
    bool fit = true;

    volume_of(4096u, 9u);
    CHECK(crux_framework_storage_port_logs_bind(3u, 10000u) == STORAGE_PORT_OK);
    CHECK(crux_framework_storage_port_volume_fits(4096u, &fit) == STORAGE_PORT_OK && !fit);
    volume_of(4096u, 10u);
    CHECK(crux_framework_storage_port_logs_bind(3u, 10000u) == STORAGE_PORT_OK);
    CHECK(crux_framework_storage_port_volume_fits(4096u, &fit) == STORAGE_PORT_OK && fit);
}

static void a_factory_reset_reaches_the_log_files(void)
{
    CHECK(crux_framework_storage_port_remove_entry(STORAGE_PORT_LOGS_ROOT, "log-0000000001.log") ==
          STORAGE_PORT_OK);
    CHECK(strcmp(removed, "/VOL:/log/log-0000000001.log") == 0);
    CHECK(crux_framework_storage_port_remove_entry(STORAGE_PORT_LOGS_ROOT, "") ==
          STORAGE_PORT_ERR_IO);
}

/* Each record is two files, and Crux File counts each of them in whole units. */
static void the_crash_records_have_a_root_of_their_own(void)
{
    volume_of(4096u, 1024u);
    bind_result = CRUX_FILE_ERR_NOT_FOUND;
    CHECK(crux_framework_storage_port_crashes_bind(6u, 32768u, 512u) == STORAGE_PORT_ERR_BIND);
    CHECK(crux_framework_crashes_limit() == 0u);
    mkdir_result = -EIO;
    CHECK(crux_framework_storage_port_crashes_bind(6u, 32768u, 512u) == STORAGE_PORT_ERR_LAYOUT);
    volume_of(0u, 1024u);
    CHECK(crux_framework_storage_port_crashes_bind(6u, 32768u, 512u) == STORAGE_PORT_ERR_BIND);

    volume_of(4096u, 1024u);
    CHECK(crux_framework_storage_port_crashes_bind(6u, 32768u, 512u) == STORAGE_PORT_OK);
    CHECK(bound_root == STORAGE_PORT_CRASHES_ROOT);
    CHECK(strcmp(bound_path, "/VOL:/crash") == 0);
    CHECK(bound_limit == (uint64_t)6u * (32768u + 4096u));
    CHECK(crux_framework_crashes_limit() == bound_limit);
    bind_result = CRUX_FILE_ERR_INVALID_STATE;
    CHECK(crux_framework_storage_port_crashes_bind(6u, 32768u, 512u) ==
          STORAGE_PORT_ERR_ALREADY_BOUND);
    CHECK(crux_framework_crashes_limit() == (uint64_t)6u * (32768u + 4096u));
}

static void a_factory_reset_reaches_the_crash_records(void)
{
    CHECK(crux_framework_storage_port_remove_entry(STORAGE_PORT_CRASHES_ROOT, "crash-1.bin") ==
          STORAGE_PORT_OK);
    CHECK(strcmp(removed, "/VOL:/crash/crash-1.bin") == 0);
}

static void the_application_and_the_file_area_have_directories_of_their_own(void)
{
    volume_of(4096u, 1024u);
    CHECK(crux_framework_storage_port_app_bind(65536u) == STORAGE_PORT_OK);
    CHECK(bound_root == STORAGE_PORT_APP_ROOT);
    CHECK(strcmp(bound_path, "/VOL:/state") == 0);
    CHECK(crux_framework_storage_port_files_bind() == STORAGE_PORT_OK);
    CHECK(bound_root == STORAGE_PORT_FILES_ROOT);
    CHECK(strcmp(bound_path, "/VOL:/update") == 0);
}

/* The credential store keeps its directories: a device that is updated finds its accounts. */
static void the_credential_store_keeps_its_directories(void)
{
    volume_of(4096u, 1024u);
    CHECK(crux_framework_storage_port_store_bind() == STORAGE_PORT_OK);
    CHECK(bound_root == STORAGE_PORT_STORE_ROOT_B);
    CHECK(strcmp(bound_path, "/VOL:/secure-b") == 0);
}

/* Also the directories of an image from before the names changed, which no root has any more. */
static void a_factory_reset_reaches_each_directory(void)
{
    static const struct {
        int directory;
        const char *path;
    } directories[] = {
        {STORAGE_PORT_APP_ROOT, "/VOL:/state/entry"},
        {STORAGE_PORT_FILES_ROOT, "/VOL:/update/entry"},
        {STORAGE_PORT_LOGS_ROOT, "/VOL:/log/entry"},
        {STORAGE_PORT_CRASHES_ROOT, "/VOL:/crash/entry"},
        {STORAGE_PORT_OLD_APP, "/VOL:/app/entry"},
        {STORAGE_PORT_OLD_SFTP, "/VOL:/sftp/entry"},
        {STORAGE_PORT_OLD_LOGS, "/VOL:/logs/entry"},
        {STORAGE_PORT_OLD_CRASHES, "/VOL:/crashes/entry"},
    };

    for (size_t i = 0; i < sizeof directories / sizeof directories[0]; i++) {
        removed[0] = '\0';
        CHECK(crux_framework_storage_port_remove_entry(directories[i].directory, "entry") ==
              STORAGE_PORT_OK);
        CHECK(strcmp(removed, directories[i].path) == 0);
        CHECK(crux_framework_storage_port_remove_entry(directories[i].directory, "") ==
              STORAGE_PORT_ERR_IO);
    }
    /* Never the credential store, and no other number. */
    removed[0] = '\0';
    CHECK(crux_framework_storage_port_remove_entry(STORAGE_PORT_STORE_ROOT_A, "entry") ==
          STORAGE_PORT_ERR_IO);
    CHECK(crux_framework_storage_port_remove_entry(STORAGE_PORT_STORE_ROOT_B, "entry") ==
          STORAGE_PORT_ERR_IO);
    CHECK(crux_framework_storage_port_remove_entry(0, "entry") == STORAGE_PORT_ERR_IO);
    CHECK(crux_framework_storage_port_remove_entry(-1, "entry") == STORAGE_PORT_ERR_IO);
    CHECK(removed[0] == '\0');
}

int main(void)
{
    the_root_has_a_directory_and_a_limit_of_its_own();
    the_limit_counts_each_file_in_whole_units();
    a_root_that_cannot_be_bound_says_why();
    the_volume_holds_up_to_its_own_size();
    without_the_root_nothing_is_said_about_the_size();
    the_logs_fit_as_the_limit_counts_them();
    a_factory_reset_reaches_the_log_files();
    the_crash_records_have_a_root_of_their_own();
    a_factory_reset_reaches_the_crash_records();
    the_application_and_the_file_area_have_directories_of_their_own();
    the_credential_store_keeps_its_directories();
    a_factory_reset_reaches_each_directory();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
