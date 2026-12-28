/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name: the operations a file system registers. */
#ifndef STAND_IN_FS_SYS_H
#define STAND_IN_FS_SYS_H

#include <zephyr/fs/fs.h>

struct fs_file_system_t {
    int (*open)(struct fs_file_t *file, const char *path, fs_mode_t flags);
    ssize_t (*read)(struct fs_file_t *file, void *to, size_t size);
    ssize_t (*write)(struct fs_file_t *file, const void *from, size_t size);
    int (*lseek)(struct fs_file_t *file, off_t offset, int whence);
    off_t (*tell)(struct fs_file_t *file);
    int (*truncate)(struct fs_file_t *file, off_t length);
    int (*sync)(struct fs_file_t *file);
    int (*close)(struct fs_file_t *file);
    int (*opendir)(struct fs_dir_t *dir, const char *path);
    int (*readdir)(struct fs_dir_t *dir, struct fs_dirent *entry);
    int (*closedir)(struct fs_dir_t *dir);
    int (*mount)(struct fs_mount_t *mount);
    int (*unmount)(struct fs_mount_t *mount);
    int (*unlink)(struct fs_mount_t *mount, const char *name);
    int (*rename)(struct fs_mount_t *mount, const char *from, const char *to);
    int (*mkdir)(struct fs_mount_t *mount, const char *name);
    int (*stat)(struct fs_mount_t *mount, const char *path, struct fs_dirent *entry);
    int (*statvfs)(struct fs_mount_t *mount, const char *path, struct fs_statvfs *stat);
    int (*mkfs)(uintptr_t device, void *configuration, int flags);
};

int fs_register(int type, const struct fs_file_system_t *fs);

#endif
