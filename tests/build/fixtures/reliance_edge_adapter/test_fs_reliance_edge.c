/* SPDX-License-Identifier: Apache-2.0 */
/* The file system operations of the Reliance Edge adapter (zephyr/fs/reliance_edge/
 * fs_reliance_edge.c) over a file system of three descriptors. The test asks what a close leaves
 * behind when its commit fails, and what a mount and a format do with a disk that the block device
 * service refuses. */
#include "fs_reliance_edge.h"
#include "fs_reliance_edge_priv.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>

#include <redposix.h>
#include <zephyr/fs/fs_sys.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>

#define DESCRIPTORS 3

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

/* The kernel and the VFS. */
static int held;
static const struct fs_file_system_t *fs;

int k_mutex_lock(struct k_mutex *mutex, int timeout)
{
    (void)timeout;
    mutex->holds++;
    held++;
    return 0;
}

int k_mutex_unlock(struct k_mutex *mutex)
{
    mutex->holds--;
    held--;
    return 0;
}

int fs_register(int type, const struct fs_file_system_t *operations)
{
    CHECK(type == CRUX_FS_RELIANCE_EDGE);
    fs = operations;
    return 0;
}

bool crux_red_task_enter(void)
{
    return true;
}

bool crux_red_spare_take(void)
{
    return false;
}

void crux_red_spare_release(void)
{
}

/* The block device service: what the next select returns. */
static int select_result;
static const char *selected;

int crux_red_bdev_select(const char *disk_name)
{
    selected = disk_name;
    return select_result;
}

/* The file system: descriptors, and commits that can fail. As the real one, a failed commit makes
 * the volume read-only, and a close whose commit failed keeps its descriptor. */
REDSTATUS red_errno;
static bool used[DESCRIPTORS];
static bool commits_fail;
static bool closes_fail;
static bool read_only;
static unsigned int mounts;
static unsigned int formats;
static unsigned int unlocked_table_uses;

static int32_t fail(REDSTATUS error)
{
    red_errno = error;
    return -1;
}

static int32_t commit(void)
{
    if (commits_fail) {
        read_only = true;
        return fail(RED_EIO);
    }
    return 0;
}

/* Every use of the descriptor table has to be inside the lock of the adapter. */
static void table_use(void)
{
    unlocked_table_uses += (held == 0) ? 1U : 0U;
}

int32_t red_open(const char *path, uint32_t mode)
{
    (void)path;
    (void)mode;
    table_use();
    for (int32_t fd = 0; fd < DESCRIPTORS; fd++) {
        if (!used[fd]) {
            used[fd] = true;
            return fd;
        }
    }
    return fail(RED_EMFILE);
}

int32_t red_close(int32_t fd)
{
    table_use();
    if (fd < 0 || fd >= DESCRIPTORS || !used[fd]) {
        return fail(RED_EBADF);
    }
    if (closes_fail || (!read_only && commit() != 0)) {
        return fail(RED_EIO);
    }
    used[fd] = false;
    return 0;
}

int32_t red_fsync(int32_t fd)
{
    (void)fd;
    return read_only ? fail(RED_EROFS) : commit();
}

REDDIR *red_opendir(const char *path)
{
    static REDDIR dir;

    return (red_open(path, 0u) < 0) ? NULL : &dir;
}

int32_t red_closedir(REDDIR *dir)
{
    (void)dir;
    return 0;
}

int32_t red_init(void)
{
    return 0;
}

int32_t red_mount2(const char *volume, uint32_t flags)
{
    (void)volume;
    (void)flags;
    mounts++;
    return 0;
}

int32_t red_umount(const char *volume)
{
    (void)volume;
    for (int i = 0; i < DESCRIPTORS; i++) {
        if (used[i]) {
            return fail(RED_EBUSY);
        }
    }
    return 0;
}

int32_t red_format(const char *volume)
{
    (void)volume;
    formats++;
    return 0;
}

int32_t red_write(int32_t fd, const void *from, uint32_t size)
{
    (void)fd;
    (void)from;
    return (int32_t)size;
}

/* Not reached by these tests. */
int32_t red_statvfs(const char *volume, REDSTATFS *stat)
{
    (void)volume;
    (void)stat;
    return -1;
}
int32_t red_read(int32_t fd, void *to, uint32_t size)
{
    (void)fd;
    (void)to;
    (void)size;
    return -1;
}
int64_t red_lseek(int32_t fd, int64_t offset, REDWHENCE whence)
{
    (void)fd;
    (void)offset;
    (void)whence;
    return -1;
}
int32_t red_ftruncate(int32_t fd, uint64_t size)
{
    (void)fd;
    (void)size;
    return -1;
}
int32_t red_unlink(const char *path)
{
    (void)path;
    return -1;
}
int32_t red_rename(const char *from, const char *to)
{
    (void)from;
    (void)to;
    return -1;
}
int32_t red_mkdir(const char *path)
{
    (void)path;
    return -1;
}
int32_t red_stat(const char *path, REDSTAT *stat)
{
    (void)path;
    (void)stat;
    return -1;
}
REDDIRENT *red_readdir(REDDIR *dir)
{
    (void)dir;
    return NULL;
}

static struct fs_mount_t mount = {.mnt_point = "/data", .mountp_len = 5u, .storage_dev = "MMC"};
static struct fs_file_t file = {.mp = &mount};

static void start_with_a_mounted_volume(void)
{
    select_result = 0;
    commits_fail = false;
    closes_fail = false;
    read_only = false;
    CHECK(fs->mount(&mount) == 0);
}

/* Another handle has unsaved data, so the close of this one commits, and that commit fails. */
static void a_close_whose_commit_fails_releases_the_file(void)
{
    start_with_a_mounted_volume();
    CHECK(fs->open(&file, "/data/a", FS_O_READ) == 0);
    commits_fail = true;
    CHECK(fs->close(&file) == -EIO);
    CHECK(file.filep == NULL);
    CHECK(!used[0]);
    CHECK(fs->close(&file) == -EBADF);
    CHECK(fs->unmount(&mount) == 0);
}

/* The first error is the one reported, also when the close itself fails twice. */
static void a_close_reports_its_first_error(void)
{
    start_with_a_mounted_volume();
    CHECK(fs->open(&file, "/data/a", FS_O_WRITE) == 0);
    CHECK(fs->write(&file, "a", 1u) == 1);
    commits_fail = true;
    CHECK(fs->close(&file) == -EIO);
    CHECK(fs->unmount(&mount) == 0);

    start_with_a_mounted_volume();
    CHECK(fs->open(&file, "/data/a", FS_O_READ) == 0);
    closes_fail = true;
    CHECK(fs->close(&file) == -EIO);
    CHECK(fs->close(&file) == -EBADF);
    used[0] = false;
    CHECK(fs->unmount(&mount) == 0);
}

/* The second close names a number. A directory or a file opened between the two must not get it. */
static void the_descriptors_are_used_under_one_lock(void)
{
    struct fs_dir_t dir = {.mp = &mount};

    start_with_a_mounted_volume();
    CHECK(fs->open(&file, "/data/a", FS_O_READ) == 0);
    CHECK(fs->opendir(&dir, "/data") == 0);
    CHECK(fs->close(&file) == 0);
    CHECK(unlocked_table_uses == 0u);
    CHECK(held == 0);
    CHECK(fs->closedir(&dir) == 0);
    used[1] = false;
    CHECK(fs->unmount(&mount) == 0);
}

static void a_refused_disk_is_neither_mounted_nor_formatted(void)
{
    mounts = 0u;
    formats = 0u;
    select_result = -ENODEV;
    CHECK(fs->mount(&mount) == -ENODEV);
    CHECK(fs->mkfs((uintptr_t) "MMC", NULL, 0) == -ENODEV);
    CHECK(mounts == 0u && formats == 0u && held == 0);
    /* The refusal leaves nothing mounted. */
    select_result = 0;
    CHECK(fs->mkfs((uintptr_t) "MMC", NULL, 0) == 0);
    CHECK(formats == 1u);
}

int main(void)
{
    CHECK(stand_in_start() == 0);
    a_close_whose_commit_fails_releases_the_file();
    a_close_reports_its_first_error();
    the_descriptors_are_used_under_one_lock();
    a_refused_disk_is_neither_mounted_nor_formatted();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
