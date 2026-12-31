/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for the host test of the storage step only: the
 * types and calls that framework/compose/storage_mount.c uses. The test implements the calls. */
#ifndef STAND_IN_FS_H
#define STAND_IN_FS_H

#include <stddef.h>
#include <stdint.h>

struct fs_mount_t {
    int type;
    const char *mnt_point;
    void *fs_data;
    void *storage_dev;
    uint8_t flags;
};
/* The bit is not the one of Zephyr: the sources use the name only. */
#define FS_MOUNT_FLAG_USE_DISK_ACCESS 0x40
struct fs_statvfs {
    unsigned long f_frsize;
    unsigned long f_blocks;
};
enum fs_dir_entry_type { FS_DIR_ENTRY_FILE, FS_DIR_ENTRY_DIR };
struct fs_dirent {
    enum fs_dir_entry_type type;
    char name[256];
    size_t size;
};
struct fs_dir_t {
    int unused;
};

/* Two steps, so that a macro given as the node is expanded first. */
#define STAND_IN_ENTRY(node) stand_in_entry_##node
#define FS_FSTAB_ENTRY(node) STAND_IN_ENTRY(node)
#define FS_FSTAB_DECLARE_ENTRY(node) extern struct fs_mount_t FS_FSTAB_ENTRY(node)

int fs_mount(struct fs_mount_t *mount);
int fs_mkfs(int type, uintptr_t device, void *config, int flags);
int fs_mkdir(const char *path);
int fs_unlink(const char *path);
int fs_stat(const char *path, struct fs_dirent *entry);
int fs_statvfs(const char *path, struct fs_statvfs *info);
void fs_dir_t_init(struct fs_dir_t *dir);
int fs_opendir(struct fs_dir_t *dir, const char *path);
int fs_readdir(struct fs_dir_t *dir, struct fs_dirent *entry);
int fs_closedir(struct fs_dir_t *dir);

#endif
