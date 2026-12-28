/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Reliance Edge as an external Zephyr VFS file system. The VFS passes full paths; the volume has an
 * empty prefix, so the adapter passes what follows the mount point, and the root when nothing does.
 * Reliance Edge error numbers are translated explicitly, because the two number spaces are not
 * assumed to be equal.
 */
#include "fs_reliance_edge.h"
#include "fs_reliance_edge_priv.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/devicetree.h>
#include <zephyr/fs/fs_sys.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include <redposix.h>

/* The File provider's build checks the handle count through the Kconfig value, so a replaced
 * configuration must keep the two equal. */
BUILD_ASSERT(REDCONF_HANDLE_COUNT == CONFIG_CRUX_FS_RELIANCE_EDGE_HANDLE_COUNT,
             "REDCONF_HANDLE_COUNT must equal CONFIG_CRUX_FS_RELIANCE_EDGE_HANDLE_COUNT");

/* With only an external file system, Zephyr's name limit falls back to 12. */
BUILD_ASSERT(MAX_FILE_NAME >= REDCONF_NAME_MAX,
             "set CONFIG_FILE_SYSTEM_MAX_FILE_NAME to at least the Reliance Edge name limit");

#if REDCONF_VOLUME_COUNT != 1
#error "The adapter serves exactly one Reliance Edge volume"
#endif
#if REDCONF_API_POSIX != 1 || REDCONF_READ_ONLY != 0
#error "The adapter needs the read-write POSIX-like Reliance Edge API"
#endif
/* Without an automatic transaction on fsync, a sync commits nothing and still reports success. The
 * same holds for the others: a caller takes the success of a create, a rename, a removal or a close
 * to mean that a power cut no longer undoes it. */
#if (REDCONF_TRANSACT_DEFAULT & RED_TRANSACT_FSYNC) == 0
#error "REDCONF_TRANSACT_DEFAULT must include RED_TRANSACT_FSYNC"
#endif
#if (REDCONF_TRANSACT_DEFAULT & RED_TRANSACT_CLOSE) == 0
#error "REDCONF_TRANSACT_DEFAULT must include RED_TRANSACT_CLOSE"
#endif
#if (REDCONF_TRANSACT_DEFAULT & RED_TRANSACT_CREAT) == 0
#error "REDCONF_TRANSACT_DEFAULT must include RED_TRANSACT_CREAT"
#endif
#if (REDCONF_TRANSACT_DEFAULT & RED_TRANSACT_MKDIR) == 0
#error "REDCONF_TRANSACT_DEFAULT must include RED_TRANSACT_MKDIR"
#endif
#if (REDCONF_TRANSACT_DEFAULT & RED_TRANSACT_RENAME) == 0
#error "REDCONF_TRANSACT_DEFAULT must include RED_TRANSACT_RENAME"
#endif
#if (REDCONF_TRANSACT_DEFAULT & RED_TRANSACT_UNLINK) == 0
#error "REDCONF_TRANSACT_DEFAULT must include RED_TRANSACT_UNLINK"
#endif
/* A settings file is replaced by a rename over the old one. */
#if REDCONF_API_POSIX_RENAME != 1
#error "The adapter needs REDCONF_API_POSIX_RENAME"
#endif
#if REDCONF_RENAME_ATOMIC != 1
#error "REDCONF_RENAME_ATOMIC must be 1, or a rename refuses an existing destination"
#endif
/* The file system keeps two copies of its root record, each in a block of its own. A block smaller
 * than the unit that a power cut can damage would let one cut reach both copies. */
#if REDCONF_BLOCK_SIZE < 4096
#error "REDCONF_BLOCK_SIZE must be at least 4096"
#endif
#if DT_HAS_COMPAT_STATUS_OKAY(crux_fstab_reliance_edge)
BUILD_ASSERT(
    REDCONF_BLOCK_SIZE %
            DT_PROP(DT_GPARENT(DT_PHANDLE(DT_COMPAT_GET_ANY_STATUS_OKAY(crux_fstab_reliance_edge),
                                          partition)),
                    erase_block_size) ==
        0U,
    "REDCONF_BLOCK_SIZE must be a multiple of the erase-block-size of the flash disk");
#endif
/* Block buffers go straight to the disk, so they must satisfy the SD host's DMA alignment. */
#if defined(CONFIG_SDHC) && (REDCONF_BUFFER_ALIGNMENT < CONFIG_SDHC_BUFFER_ALIGNMENT)
#error "REDCONF_BUFFER_ALIGNMENT must be at least CONFIG_SDHC_BUFFER_ALIGNMENT"
#endif
#if defined(CONFIG_CRUX_FS_RELIANCE_EDGE_FORMAT) != (REDCONF_API_POSIX_FORMAT == 1)
#error "The formatter must be compiled exactly when CONFIG_CRUX_FS_RELIANCE_EDGE_FORMAT is set"
#endif

/* The name of the only volume, given its empty path prefix. */
#define CRUX_RED_VOLUME ""
#define CRUX_RED_FD_FREE (-1)

/* An open file: the Reliance Edge descriptor, and whether it has writes not yet synced. */
struct crux_red_file {
    int32_t fd;
    bool dirty;
};

/* Directories take no slot, so a full table means that Reliance Edge is out of handles too. */
static struct crux_red_file crux_red_files[REDCONF_HANDLE_COUNT];

/* Protects the mount state, the initialisation flag, the slot table and the numbers of Reliance
 * Edge's descriptors. Reliance Edge takes its own mutex inside each call, never the other way
 * round. */
static K_MUTEX_DEFINE(crux_red_state_lock);
static bool crux_red_initialised;
static const struct fs_mount_t *crux_red_mounted;

static void crux_red_lock(void)
{
    if (k_mutex_lock(&crux_red_state_lock, K_FOREVER) != 0) {
        k_panic();
    }
}

static void crux_red_unlock(void)
{
    if (k_mutex_unlock(&crux_red_state_lock) != 0) {
        k_panic();
    }
}

/* Every call into Reliance Edge starts here, except close and closedir. A thread that cannot have a
 * slot is refused before the call, so that Reliance Edge never sees its identifier: its own table
 * registers an identifier in a separate step after asking for it, so a thread without a slot could
 * otherwise take the last registration from one that has a slot. The same refusal covers a handle
 * that another thread opened, because the calling thread is what counts. Close and closedir use
 * crux_red_spare_take instead, because a handle that is never closed keeps the volume mounted. */
#define CRUX_RED_ENTER()                                                                           \
    do {                                                                                           \
        if (!crux_red_task_enter()) {                                                              \
            return -ENOMEM;                                                                        \
        }                                                                                          \
    } while (0)

static int crux_red_to_errno(REDSTATUS status)
{
    switch (status) {
    case RED_EPERM:
        return -EPERM;
    case RED_ENOENT:
        return -ENOENT;
    case RED_EIO:
        return -EIO;
    case RED_EBADF:
        return -EBADF;
    case RED_ENOMEM:
        return -ENOMEM;
    case RED_EACCES:
        return -EACCES;
    case RED_EBUSY:
        return -EBUSY;
    case RED_EEXIST:
        return -EEXIST;
    case RED_EXDEV:
        return -EXDEV;
    case RED_ENOTDIR:
        return -ENOTDIR;
    case RED_EISDIR:
        return -EISDIR;
    case RED_EINVAL:
        return -EINVAL;
    /* No inode left, although blocks may be free: to a caller that is a volume without room, and
     * the File provider reports it as no space. */
    case RED_ENFILE:
        return -ENOSPC;
    case RED_EMFILE:
        return -EMFILE;
    case RED_EFBIG:
        return -EFBIG;
    case RED_ENOSPC:
        return -ENOSPC;
    case RED_EROFS:
        return -EROFS;
    case RED_EMLINK:
        return -EMLINK;
    case RED_ERANGE:
        return -ERANGE;
    case RED_ENAMETOOLONG:
        return -ENAMETOOLONG;
    case RED_ENOSYS:
        return -ENOSYS;
    case RED_ENOTEMPTY:
        return -ENOTEMPTY;
    case RED_ELOOP:
        return -ELOOP;
    case RED_ENODATA:
        return -ENODATA;
    case RED_ENOTSUPP:
        return -ENOTSUP;
    /* No thread slot left: the File provider reports this as NO_RESOURCES. */
    case RED_EUSERS:
        return -ENOMEM;
    default:
        return -EIO;
    }
}

/* The error of the Reliance Edge call that just failed in this thread. */
static int crux_red_error(void)
{
    return crux_red_to_errno(red_errno);
}

static const char *crux_red_path(const struct fs_mount_t *mountp, const char *path)
{
    const char *rest = path + mountp->mountp_len;
    return (rest[0] == '\0') ? "/" : rest;
}

/* Called with the state lock held. */
static int crux_red_ready(void)
{
    if (!crux_red_initialised) {
        if (red_init() != 0) {
            return crux_red_error();
        }
        crux_red_initialised = true;
    }
    return 0;
}

static int crux_red_fill_entry(struct fs_dirent *entry, const char *name, size_t length,
                               const REDSTAT *stat)
{
    if (length > MAX_FILE_NAME) {
        return -ENAMETOOLONG;
    }
    memcpy(entry->name, name, length);
    entry->name[length] = '\0';
    if (RED_S_ISDIR(stat->st_mode)) {
        entry->type = FS_DIR_ENTRY_DIR;
        entry->size = 0;
        return 0;
    }
#if SIZE_MAX < UINT64_MAX
    if (stat->st_size > SIZE_MAX) {
        return -EOVERFLOW;
    }
#endif
    entry->type = FS_DIR_ENTRY_FILE;
    entry->size = (size_t)stat->st_size;
    return 0;
}

static struct crux_red_file *crux_red_file_of(struct fs_file_t *zfp)
{
    return (struct crux_red_file *)zfp->filep;
}

static int crux_red_open(struct fs_file_t *zfp, const char *path, fs_mode_t flags)
{
    uint32_t mode;

    CRUX_RED_ENTER();
    if ((flags & ~FS_O_MASK) != 0) {
        return -EINVAL;
    }
    switch (flags & FS_O_MODE_MASK) {
    case FS_O_READ:
        mode = RED_O_RDONLY;
        break;
    case FS_O_WRITE:
        mode = RED_O_WRONLY;
        break;
    case FS_O_RDWR:
        mode = RED_O_RDWR;
        break;
    default:
        return -EINVAL;
    }
    if ((flags & FS_O_CREATE) != 0) {
        mode |= RED_O_CREAT;
    }
    if ((flags & FS_O_APPEND) != 0) {
        mode |= RED_O_APPEND;
    }
    /* The truncation happens inside the open, so a failure of it leaves no descriptor and no slot
     * behind, whatever the VFS does after a failed truncate of its own. The VFS still truncates
     * once more after a successful open, which finds an empty file. */
    if ((flags & FS_O_TRUNC) != 0) {
        mode |= RED_O_TRUNC;
    }

    int rc = -EMFILE;
    crux_red_lock();
    for (size_t i = 0; i < ARRAY_SIZE(crux_red_files); ++i) {
        struct crux_red_file *slot = &crux_red_files[i];
        if (slot->fd != CRUX_RED_FD_FREE) {
            continue;
        }
        int32_t fd = red_open(crux_red_path(zfp->mp, path), mode);
        if (fd < 0) {
            rc = crux_red_error();
        } else {
            slot->fd = fd;
            /* A truncation is a change that a later commit has to save. */
            slot->dirty = (flags & FS_O_TRUNC) != 0;
            zfp->filep = slot;
            rc = 0;
        }
        break;
    }
    crux_red_unlock();
    return rc;
}

static int crux_red_close(struct fs_file_t *zfp)
{
    struct crux_red_file *slot = crux_red_file_of(zfp);
    int rc = 0;

    if (slot == NULL) {
        return -EBADF;
    }
    /* Any thread may close, one without a slot through the spare identifier, which it holds until
     * it has read the error of its last call. */
    bool spare = crux_red_spare_take();
    /* A volume made read-only by an earlier error makes red_close skip the commit and succeed, so a
     * handle with unsaved changes asks for the commit itself, to learn that they were lost. The
     * descriptor is closed whatever the result, and the first failure is the one reported. */
    if (slot->dirty && red_fsync(slot->fd) != 0) {
        rc = crux_red_error();
    }
    /* The lock keeps an open in another thread from getting the number of this descriptor between
     * the two closes below. */
    crux_red_lock();
    if (red_close(slot->fd) != 0) {
        if (rc == 0) {
            rc = crux_red_error();
        }
        /* A close whose own commit failed can leave the descriptor open, and an open descriptor
         * keeps the volume mounted. The failed commit has made the volume read-only, so a second
         * close has nothing to commit. If the first one did release it, this one is refused. */
        (void)red_close(slot->fd);
    }
    slot->fd = CRUX_RED_FD_FREE;
    slot->dirty = false;
    crux_red_unlock();
    if (spare) {
        crux_red_spare_release();
    }
    zfp->filep = NULL;
    return rc;
}

static ssize_t crux_red_read(struct fs_file_t *zfp, void *dest, size_t nbytes)
{
    struct crux_red_file *slot = crux_red_file_of(zfp);

    if (slot == NULL) {
        return -EBADF;
    }
    CRUX_RED_ENTER();
    if (nbytes > INT32_MAX) {
        return -EINVAL;
    }
    int32_t count = red_read(slot->fd, dest, (uint32_t)nbytes);
    return (count < 0) ? crux_red_error() : count;
}

static ssize_t crux_red_write(struct fs_file_t *zfp, const void *src, size_t nbytes)
{
    struct crux_red_file *slot = crux_red_file_of(zfp);

    if (slot == NULL) {
        return -EBADF;
    }
    CRUX_RED_ENTER();
    if (nbytes > INT32_MAX) {
        return -EINVAL;
    }
    int32_t count = red_write(slot->fd, src, (uint32_t)nbytes);
    if (count < 0) {
        return crux_red_error();
    }
    /* Only a write that took data leaves something unsaved. */
    if (count > 0) {
        slot->dirty = true;
    }
    return count;
}

static int crux_red_lseek(struct fs_file_t *zfp, off_t off, int whence)
{
    struct crux_red_file *slot = crux_red_file_of(zfp);
    REDWHENCE from;

    if (slot == NULL) {
        return -EBADF;
    }
    CRUX_RED_ENTER();
    switch (whence) {
    case FS_SEEK_SET:
        from = RED_SEEK_SET;
        break;
    case FS_SEEK_CUR:
        from = RED_SEEK_CUR;
        break;
    case FS_SEEK_END:
        from = RED_SEEK_END;
        break;
    default:
        return -EINVAL;
    }
    return (red_lseek(slot->fd, (int64_t)off, from) < 0) ? crux_red_error() : 0;
}

static off_t crux_red_tell(struct fs_file_t *zfp)
{
    struct crux_red_file *slot = crux_red_file_of(zfp);

    if (slot == NULL) {
        return -EBADF;
    }
    CRUX_RED_ENTER();
    int64_t position = red_lseek(slot->fd, 0, RED_SEEK_CUR);
    if (position < 0) {
        return crux_red_error();
    }
    if ((int64_t)(off_t)position != position) {
        return -EOVERFLOW;
    }
    return (off_t)position;
}

static int crux_red_truncate(struct fs_file_t *zfp, off_t length)
{
    struct crux_red_file *slot = crux_red_file_of(zfp);

    if (slot == NULL) {
        return -EBADF;
    }
    CRUX_RED_ENTER();
    if (length < 0) {
        return -EINVAL;
    }
    if (red_ftruncate(slot->fd, (uint64_t)length) != 0) {
        return crux_red_error();
    }
    slot->dirty = true;
    return 0;
}

static int crux_red_sync(struct fs_file_t *zfp)
{
    struct crux_red_file *slot = crux_red_file_of(zfp);

    if (slot == NULL) {
        return -EBADF;
    }
    CRUX_RED_ENTER();
    if (red_fsync(slot->fd) != 0) {
        return crux_red_error();
    }
    slot->dirty = false;
    return 0;
}

static int crux_red_opendir(struct fs_dir_t *zdp, const char *path)
{
    int rc = 0;

    CRUX_RED_ENTER();
    /* A directory takes a descriptor of the same table as a file: see crux_red_close. */
    crux_red_lock();
    REDDIR *dir = red_opendir(crux_red_path(zdp->mp, path));
    if (dir == NULL) {
        rc = crux_red_error();
    } else {
        zdp->dirp = dir;
    }
    crux_red_unlock();
    return rc;
}

static int crux_red_readdir(struct fs_dir_t *zdp, struct fs_dirent *entry)
{
    CRUX_RED_ENTER();
    /* The end of the directory is a NULL entry with no error set. */
    red_errno = 0;
    REDDIRENT *found = red_readdir((REDDIR *)zdp->dirp);

    if (found == NULL) {
        if (red_errno != 0) {
            return crux_red_error();
        }
        entry->name[0] = '\0';
        return 0;
    }
    return crux_red_fill_entry(entry, found->d_name, strlen(found->d_name), &found->d_stat);
}

static int crux_red_closedir(struct fs_dir_t *zdp)
{
    /* As close: any thread may close a directory. */
    bool spare = crux_red_spare_take();
    int rc = (red_closedir((REDDIR *)zdp->dirp) != 0) ? crux_red_error() : 0;

    if (spare) {
        crux_red_spare_release();
    }
    return rc;
}

static int crux_red_mount(struct fs_mount_t *mountp)
{
    int rc;

    CRUX_RED_ENTER();
    if (mountp->storage_dev == NULL) {
        return -EINVAL;
    }
    crux_red_lock();
    if (crux_red_mounted != NULL) {
        rc = -EBUSY;
    } else {
        rc = crux_red_ready();
        if (rc == 0) {
            rc = crux_red_bdev_select((const char *)mountp->storage_dev);
        }
        if (rc == 0) {
            uint32_t flags = 0;
            if ((mountp->flags & FS_MOUNT_FLAG_READ_ONLY) != 0) {
                flags |= RED_MOUNT_READONLY;
            }
            if (red_mount2(CRUX_RED_VOLUME, flags) == 0) {
                crux_red_mounted = mountp;
            } else {
                rc = crux_red_error();
            }
        }
    }
    crux_red_unlock();
    return rc;
}

static int crux_red_unmount(struct fs_mount_t *mountp)
{
    int rc = 0;

    CRUX_RED_ENTER();
    crux_red_lock();
    if (mountp != crux_red_mounted) {
        rc = -EINVAL;
    } else if (red_umount(CRUX_RED_VOLUME) != 0) {
        rc = crux_red_error();
    } else {
        crux_red_mounted = NULL;
    }
    crux_red_unlock();
    return rc;
}

static int crux_red_unlink(struct fs_mount_t *mountp, const char *name)
{
    CRUX_RED_ENTER();
    return (red_unlink(crux_red_path(mountp, name)) != 0) ? crux_red_error() : 0;
}

static int crux_red_rename(struct fs_mount_t *mountp, const char *from, const char *to)
{
    CRUX_RED_ENTER();
    return (red_rename(crux_red_path(mountp, from), crux_red_path(mountp, to)) != 0)
               ? crux_red_error()
               : 0;
}

static int crux_red_mkdir(struct fs_mount_t *mountp, const char *name)
{
    CRUX_RED_ENTER();
    return (red_mkdir(crux_red_path(mountp, name)) != 0) ? crux_red_error() : 0;
}

static int crux_red_stat(struct fs_mount_t *mountp, const char *path, struct fs_dirent *entry)
{
    const char *local = crux_red_path(mountp, path);
    REDSTAT stat;

    CRUX_RED_ENTER();
    if (red_stat(local, &stat) != 0) {
        return crux_red_error();
    }
    /* The entry name is the last path component, without trailing separators. */
    const char *end = local + strlen(local);
    while (end > local && end[-1] == '/') {
        --end;
    }
    const char *start = end;
    while (start > local && start[-1] != '/') {
        --start;
    }
    return crux_red_fill_entry(entry, start, (size_t)(end - start), &stat);
}

static int crux_red_statvfs(struct fs_mount_t *mountp, const char *path, struct fs_statvfs *stat)
{
    REDSTATFS volume;

    ARG_UNUSED(mountp);
    ARG_UNUSED(path);
    CRUX_RED_ENTER();
    if (red_statvfs(CRUX_RED_VOLUME, &volume) != 0) {
        return crux_red_error();
    }
    stat->f_bsize = volume.f_bsize;
    stat->f_frsize = volume.f_frsize;
    stat->f_blocks = volume.f_blocks;
    stat->f_bfree = volume.f_bfree;
    return 0;
}

#if defined(CONFIG_CRUX_FS_RELIANCE_EDGE_FORMAT)
/* dev_id is the disk name; there is no configuration and no flag. */
static int crux_red_mkfs(uintptr_t dev_id, void *cfg, int flags)
{
    int rc;

    ARG_UNUSED(flags);
    CRUX_RED_ENTER();
    if (dev_id == 0U || cfg != NULL) {
        return -EINVAL;
    }
    crux_red_lock();
    if (crux_red_mounted != NULL) {
        rc = -EBUSY;
    } else {
        rc = crux_red_ready();
        if (rc == 0) {
            rc = crux_red_bdev_select((const char *)dev_id);
        }
        if (rc == 0 && red_format(CRUX_RED_VOLUME) != 0) {
            rc = crux_red_error();
        }
    }
    crux_red_unlock();
    return rc;
}
#endif

static const struct fs_file_system_t crux_red_fs = {
    .open = crux_red_open,
    .read = crux_red_read,
    .write = crux_red_write,
    .lseek = crux_red_lseek,
    .tell = crux_red_tell,
    .truncate = crux_red_truncate,
    .sync = crux_red_sync,
    .close = crux_red_close,
    .opendir = crux_red_opendir,
    .readdir = crux_red_readdir,
    .closedir = crux_red_closedir,
    .mount = crux_red_mount,
    .unmount = crux_red_unmount,
    .unlink = crux_red_unlink,
    .rename = crux_red_rename,
    .mkdir = crux_red_mkdir,
    .stat = crux_red_stat,
    .statvfs = crux_red_statvfs,
#if defined(CONFIG_CRUX_FS_RELIANCE_EDGE_FORMAT)
    .mkfs = crux_red_mkfs,
#endif
};

static int crux_red_register(void)
{
    for (size_t i = 0; i < ARRAY_SIZE(crux_red_files); ++i) {
        crux_red_files[i].fd = CRUX_RED_FD_FREE;
        crux_red_files[i].dirty = false;
    }
    return fs_register(CRUX_FS_RELIANCE_EDGE, &crux_red_fs);
}

SYS_INIT(crux_red_register, POST_KERNEL, CONFIG_FILE_SYSTEM_INIT_PRIORITY);
