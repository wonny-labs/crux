/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the file system header of this name, for host tests of the adapter: the calls that
 * zephyr/fs/reliance_edge/fs_reliance_edge.c makes, written for these tests, and the configuration
 * that it checks. A test build sets one configuration value to see the build refuse it. */
#ifndef STAND_IN_REDPOSIX_H
#define STAND_IN_REDPOSIX_H

#include <redfs.h>

#define RED_TRANSACT_CREAT 0x001
#define RED_TRANSACT_MKDIR 0x002
#define RED_TRANSACT_RENAME 0x004
#define RED_TRANSACT_UNLINK 0x008
#define RED_TRANSACT_FSYNC 0x010
#define RED_TRANSACT_CLOSE 0x020
#define STAND_IN_TRANSACT 0x03F
#ifndef STAND_IN_TRANSACT_WITHOUT
#define STAND_IN_TRANSACT_WITHOUT 0
#endif

#define REDCONF_TRANSACT_DEFAULT (STAND_IN_TRANSACT & ~STAND_IN_TRANSACT_WITHOUT)
#define REDCONF_HANDLE_COUNT CONFIG_CRUX_FS_RELIANCE_EDGE_HANDLE_COUNT
#define REDCONF_NAME_MAX 63
#define REDCONF_VOLUME_COUNT 1
#define REDCONF_API_POSIX 1
#define REDCONF_READ_ONLY 0
#define REDCONF_API_POSIX_FORMAT 1
#ifndef REDCONF_API_POSIX_RENAME
#define REDCONF_API_POSIX_RENAME 1
#endif
#ifndef REDCONF_RENAME_ATOMIC
#define REDCONF_RENAME_ATOMIC 1
#endif
#ifndef REDCONF_BLOCK_SIZE
#define REDCONF_BLOCK_SIZE 4096U
#endif

/* Not the host's errno values, so that a missing translation shows. */
enum {
    RED_EPERM = 2001,
    RED_ENOENT,
    RED_EBADF,
    RED_ENOMEM,
    RED_EACCES,
    RED_EBUSY,
    RED_EEXIST,
    RED_EXDEV,
    RED_ENOTDIR,
    RED_EISDIR,
    RED_ENFILE,
    RED_EMFILE,
    RED_EFBIG,
    RED_ENOSPC,
    RED_EROFS,
    RED_EMLINK,
    RED_ERANGE,
    RED_ENAMETOOLONG,
    RED_ENOSYS,
    RED_ENOTEMPTY,
    RED_ELOOP,
    RED_ENODATA,
    RED_ENOTSUPP,
    RED_EUSERS
};
extern REDSTATUS red_errno;

#define RED_O_RDONLY 0x01
#define RED_O_WRONLY 0x02
#define RED_O_RDWR 0x04
#define RED_O_APPEND 0x08
#define RED_O_CREAT 0x10
#define RED_O_TRUNC 0x20
#define RED_MOUNT_READONLY 1
#define RED_S_ISDIR(mode) ((mode) == 1)
typedef enum { RED_SEEK_SET, RED_SEEK_CUR, RED_SEEK_END } REDWHENCE;
typedef struct {
    uint16_t st_mode;
    uint64_t st_size;
} REDSTAT;
typedef struct {
    uint32_t f_bsize, f_frsize, f_blocks, f_bfree;
} REDSTATFS;
typedef struct {
    char d_name[REDCONF_NAME_MAX + 1];
    REDSTAT d_stat;
} REDDIRENT;
typedef struct {
    int unused;
} REDDIR;

int32_t red_init(void);
int32_t red_mount2(const char *volume, uint32_t flags);
int32_t red_umount(const char *volume);
int32_t red_format(const char *volume);
int32_t red_statvfs(const char *volume, REDSTATFS *stat);
int32_t red_open(const char *path, uint32_t mode);
int32_t red_close(int32_t fd);
int32_t red_fsync(int32_t fd);
int32_t red_read(int32_t fd, void *to, uint32_t size);
int32_t red_write(int32_t fd, const void *from, uint32_t size);
int64_t red_lseek(int32_t fd, int64_t offset, REDWHENCE whence);
int32_t red_ftruncate(int32_t fd, uint64_t size);
int32_t red_unlink(const char *path);
int32_t red_rename(const char *from, const char *to);
int32_t red_mkdir(const char *path);
int32_t red_stat(const char *path, REDSTAT *stat);
REDDIR *red_opendir(const char *path);
REDDIRENT *red_readdir(REDDIR *dir);
int32_t red_closedir(REDDIR *dir);

#endif
