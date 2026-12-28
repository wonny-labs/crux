/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name: what the adapter uses. */
#ifndef STAND_IN_FS_H
#define STAND_IN_FS_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define MAX_FILE_NAME 63
#define FS_TYPE_EXTERNAL_BASE 5
#define FS_MOUNT_FLAG_READ_ONLY 2
#define FS_MOUNT_FLAG_USE_DISK_ACCESS 8
#define STAND_IN_FSTAB_ENTRY(node) z_fsmp_##node
#define FS_FSTAB_ENTRY(node) STAND_IN_FSTAB_ENTRY(node)
#define FSTAB_ENTRY_DT_MOUNT_POINT(node) "/data"
#define FSTAB_ENTRY_DT_MOUNT_FLAGS(node) FS_MOUNT_FLAG_READ_ONLY
#define FS_O_READ 0x01
#define FS_O_WRITE 0x02
#define FS_O_RDWR (FS_O_READ | FS_O_WRITE)
#define FS_O_MODE_MASK 0x03
#define FS_O_CREATE 0x10
#define FS_O_APPEND 0x20
#define FS_O_TRUNC 0x40
#define FS_O_MASK 0x73
#define FS_SEEK_SET 0
#define FS_SEEK_CUR 1
#define FS_SEEK_END 2

typedef uint8_t fs_mode_t;
enum fs_dir_entry_type { FS_DIR_ENTRY_FILE, FS_DIR_ENTRY_DIR };
struct fs_dirent {
    enum fs_dir_entry_type type;
    char name[MAX_FILE_NAME + 1];
    size_t size;
};
struct fs_statvfs {
    unsigned long f_bsize, f_frsize, f_blocks, f_bfree;
};
struct fs_mount_t {
    int type;
    const char *mnt_point;
    void *fs_data;
    void *storage_dev;
    size_t mountp_len;
    uint8_t flags;
};
struct fs_file_t {
    void *filep;
    const struct fs_mount_t *mp;
};
struct fs_dir_t {
    void *dirp;
    const struct fs_mount_t *mp;
};

#endif
