#include "file_native.h"
#include "file_port.h"
#include "littlefs_flash_disk.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>

/* Selections: LittleFS on a partition of a flash disk or on a block device, Reliance Edge on any
 * board, the SD card provider or its compile check, the RAM disk provider, or a simulator. The
 * board-side facts (the disk node, the disk drivers, the file system) are generic Zephyr symbols,
 * required by zephyr/Kconfig and by the CMake of this port. */
#if defined(CONFIG_CRUX_FILE_LITTLEFS_FLASH_DISK)
#if defined(CONFIG_CRUX_FILE_SIMULATOR) || defined(CONFIG_CRUX_FILE_FATFS_SIMULATOR) ||            \
    defined(CONFIG_CRUX_FILE_FATFS_SDMMC) ||                                                       \
    defined(CONFIG_CRUX_FILE_FATFS_SDMMC_COMPILE_CHECK) ||                                         \
    defined(CONFIG_CRUX_FILE_FATFS_RAM_DISK) || defined(CONFIG_CRUX_FILE_RELIANCE_EDGE) ||         \
    defined(CONFIG_CRUX_FILE_LITTLEFS_BLK_DEV)
#error "The LittleFS flash disk File provider cannot be combined with another File selection"
#endif
#if !defined(CONFIG_FILE_SYSTEM) || !defined(CONFIG_FILE_SYSTEM_LITTLEFS) ||                       \
    !defined(CONFIG_FS_LITTLEFS_FMP_DEV) || !defined(CONFIG_CRUX_FLASH_DISK) ||                    \
    defined(CONFIG_FS_LITTLEFS_BLK_DEV) || defined(CONFIG_FAT_FILESYSTEM_ELM) ||                   \
    defined(CONFIG_CRUX_FLASH_DISK_READ_ONLY) || defined(CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE)
#error "The LittleFS flash disk File provider requires LittleFS on a writable crux,flash-disk only"
#endif
#elif defined(CONFIG_CRUX_FILE_LITTLEFS_BLK_DEV)
#if defined(CONFIG_CRUX_FILE_SIMULATOR) || defined(CONFIG_CRUX_FILE_FATFS_SIMULATOR) ||            \
    defined(CONFIG_CRUX_FILE_FATFS_SDMMC) ||                                                       \
    defined(CONFIG_CRUX_FILE_FATFS_SDMMC_COMPILE_CHECK) ||                                         \
    defined(CONFIG_CRUX_FILE_FATFS_RAM_DISK) || defined(CONFIG_CRUX_FILE_RELIANCE_EDGE)
#error "The LittleFS block device File provider cannot be combined with another File selection"
#endif
#if !defined(CONFIG_FILE_SYSTEM) || !defined(CONFIG_FILE_SYSTEM_LITTLEFS) ||                       \
    !defined(CONFIG_FS_LITTLEFS_BLK_DEV) || defined(CONFIG_FAT_FILESYSTEM_ELM) ||                  \
    !((defined(CONFIG_DT_HAS_ZEPHYR_SDMMC_DISK_ENABLED) && defined(CONFIG_DISK_DRIVER_SDMMC)) ||   \
      (defined(CONFIG_DT_HAS_ZEPHYR_MMC_DISK_ENABLED) && defined(CONFIG_DISK_DRIVER_MMC)) ||       \
      (defined(CONFIG_BOARD_NATIVE_SIM) && defined(CONFIG_DT_HAS_ZEPHYR_RAM_DISK_ENABLED) &&       \
       defined(CONFIG_DISK_DRIVER_RAM)))
#error "The LittleFS block device File provider requires LittleFS on a block device and no FatFs"
#endif
#elif defined(CONFIG_CRUX_FILE_RELIANCE_EDGE)
#if defined(CONFIG_CRUX_FILE_SIMULATOR) || defined(CONFIG_CRUX_FILE_FATFS_SIMULATOR) ||            \
    defined(CONFIG_CRUX_FILE_FATFS_SDMMC) ||                                                       \
    defined(CONFIG_CRUX_FILE_FATFS_SDMMC_COMPILE_CHECK) ||                                         \
    defined(CONFIG_CRUX_FILE_FATFS_RAM_DISK)
#error "The Reliance Edge File provider cannot be combined with another File selection"
#endif
#elif defined(CONFIG_CRUX_FILE_FATFS_RAM_DISK)
/* The provider over a RAM disk: no card driver, SD host or flash disk anywhere in the image. */
#if defined(CONFIG_CRUX_FILE_FATFS_SDMMC) ||                                                       \
    defined(CONFIG_CRUX_FILE_FATFS_SDMMC_COMPILE_CHECK) || defined(CONFIG_CRUX_FILE_SIMULATOR) ||  \
    defined(CONFIG_CRUX_FILE_FATFS_SIMULATOR)
#error "The RAM disk File provider cannot be combined with another File selection"
#endif
#if !defined(CONFIG_FAT_FILESYSTEM_ELM) || !defined(CONFIG_DISK_DRIVER_RAM) ||                     \
    !defined(CONFIG_DT_HAS_ZEPHYR_RAM_DISK_ENABLED) || defined(CONFIG_DISK_DRIVER_SDMMC) ||        \
    defined(CONFIG_SDHC) || defined(CONFIG_DISK_DRIVER_FLASH) || !defined(CONFIG_FS_FATFS_LFN) ||  \
    !defined(CONFIG_FS_FATFS_REENTRANT) || defined(CONFIG_FS_FATFS_MOUNT_MKFS)
#error                                                                                             \
    "The RAM disk File provider requires the RAM disk as the only disk, no SD host, no auto-format"
#endif
#elif defined(CONFIG_CRUX_FILE_FATFS_SDMMC_COMPILE_CHECK) || defined(CONFIG_CRUX_FILE_FATFS_SDMMC)
#if !defined(CONFIG_FAT_FILESYSTEM_ELM) || !defined(CONFIG_DISK_DRIVER_SDMMC) ||                   \
    !defined(CONFIG_DT_HAS_ZEPHYR_SDMMC_DISK_ENABLED) || !defined(CONFIG_FS_FATFS_LFN) ||          \
    !defined(CONFIG_FS_FATFS_REENTRANT) || defined(CONFIG_FS_FATFS_MOUNT_MKFS)
#error "SD card File selections require an SD card disk and the guarded FatFs composition"
#endif
#elif !defined(CONFIG_BOARD_NATIVE_SIM) ||                                                         \
    (!defined(CONFIG_CRUX_FILE_SIMULATOR) && !defined(CONFIG_CRUX_FILE_FATFS_SIMULATOR))
#error "File provider requires an approved simulator composition"
#endif
#if defined(CONFIG_SDHC) && defined(CONFIG_DCACHE)
/* An SD host driver with DMA, such as the USDHC HAL, may invalidate a read target by whole cache
 * lines on completion, so a buffer that shares a line with another object can drop that object's
 * write made during the transfer. The SD layer bounces every buffer that is not aligned to this
 * value. The symbol exists with an SD host driver only, so a selection on a board without one has
 * nothing to check. */
_Static_assert(CONFIG_SDHC_BUFFER_ALIGNMENT >= CONFIG_DCACHE_LINE_SIZE,
               "SDHC DMA buffers must be aligned to a whole D-cache line");
#endif
#if defined(CONFIG_CRUX_FILE_SIMULATOR) && defined(CONFIG_CRUX_FILE_FATFS_SIMULATOR)
#error "File simulator compositions must be mutually exclusive"
#endif
/* One selector for every FatFs-specific behaviour, so a compile check builds what runs. */
#if defined(CONFIG_CRUX_FILE_FATFS_SIMULATOR) || defined(CONFIG_CRUX_FILE_FATFS_SDMMC) ||          \
    defined(CONFIG_CRUX_FILE_FATFS_RAM_DISK) ||                                                    \
    defined(CONFIG_CRUX_FILE_FATFS_SDMMC_COMPILE_CHECK)
#define CRUX_FILE_NATIVE_FATFS 1
#endif
#if defined(CRUX_FILE_NATIVE_FATFS)
#if !defined(CONFIG_FS_FATFS_LFN) || !defined(CONFIG_FS_FATFS_REENTRANT) ||                        \
    defined(CONFIG_FS_FATFS_MOUNT_MKFS)
#error "FatFs File composition requires long names, reentrancy and no auto-format"
#endif
#define CRUX_FILE_NATIVE_LEAF_MAX (1 + 2 * CRUX_FILE_NAME_MAX)
_Static_assert(CONFIG_FS_FATFS_MAX_LFN >= CRUX_FILE_NATIVE_LEAF_MAX,
               "FatFs long filenames must accommodate encoded File names");
_Static_assert(CONFIG_FS_FATFS_NUM_DIRS >= CRUX_FILE_DIR_POOL_SIZE,
               "FatFs must hold every File listing handle");
#else
#define CRUX_FILE_NATIVE_LEAF_MAX CRUX_FILE_NAME_MAX
#endif
/* One selector for the LittleFS-specific behaviour, for the same reason. */
#if defined(CONFIG_CRUX_FILE_LITTLEFS_BLK_DEV) || defined(CONFIG_CRUX_FILE_LITTLEFS_FLASH_DISK)
#define CRUX_FILE_NATIVE_LITTLEFS 1
#endif
#if defined(CONFIG_CRUX_FILE_RELIANCE_EDGE)
/* Names are stored as they are, and Zephyr's directory entries must hold the longest one. With only
 * an external file system Zephyr's limit falls back to 12, so the setting is required. */
BUILD_ASSERT(CONFIG_FILE_SYSTEM_MAX_FILE_NAME >= CRUX_FILE_NATIVE_LEAF_MAX,
             "set CONFIG_FILE_SYSTEM_MAX_FILE_NAME to at least the File name limit");
/* Every open file and every open listing takes a Reliance Edge handle, and the File pools hold
 * them all at once. REDCONF_HANDLE_COUNT is this Kconfig value in the repository's configuration,
 * and this file includes no Reliance Edge header. */
BUILD_ASSERT(CONFIG_CRUX_FS_RELIANCE_EDGE_HANDLE_COUNT >=
                 CRUX_FILE_POOL_SIZE + CRUX_FILE_DIR_POOL_SIZE,
             "CONFIG_CRUX_FS_RELIANCE_EDGE_HANDLE_COUNT must cover the File handle pools");
#endif
#if defined(CRUX_FILE_NATIVE_LITTLEFS)
/* Names are stored as they are. A directory entry cuts a longer name to MAX_FILE_NAME characters,
 * which must still be longer than a File name, so that it is never listed as one. */
BUILD_ASSERT(MAX_FILE_NAME > CRUX_FILE_NATIVE_LEAF_MAX,
             "set CONFIG_FILE_SYSTEM_MAX_FILE_NAME above the File name limit");
/* Every open file and listing takes one of LittleFS's objects, and the File pools hold them all. */
BUILD_ASSERT(CONFIG_FS_LITTLEFS_NUM_FILES >= CRUX_FILE_POOL_SIZE,
             "CONFIG_FS_LITTLEFS_NUM_FILES must cover the File handle pool");
BUILD_ASSERT(CONFIG_FS_LITTLEFS_NUM_DIRS >= CRUX_FILE_DIR_POOL_SIZE,
             "CONFIG_FS_LITTLEFS_NUM_DIRS must cover the File listing pool");
BUILD_ASSERT(CONFIG_FS_LITTLEFS_CACHE_SIZE >= 512,
             "LittleFS on a disk needs a cache of at least one 512-byte sector");
#endif
#if defined(CONFIG_CRUX_FILE_LITTLEFS_FLASH_DISK)
/* Every enabled devicetree entry whose partition is on a crux,flash-disk device. An entry on
 * another flash device keeps the sizes of that device. */
#define LITTLEFS_FLASH_DISK(entry) DT_GPARENT(DT_PHANDLE(entry, partition))
#define LITTLEFS_ENTRY_CHECK(entry)                                                                \
    COND_CODE_1(                                                                                   \
        DT_NODE_HAS_COMPAT(LITTLEFS_FLASH_DISK(entry), crux_flash_disk),                           \
        (CRUX_FILE_LITTLEFS_ENTRY_CHECK(DT_NODE_PATH(entry), DT_PROP(entry, prog_size),            \
                                        DT_PROP(LITTLEFS_FLASH_DISK(entry), erase_block_size),     \
                                        DT_PROP(entry, cache_size))),                              \
        ())
DT_FOREACH_STATUS_OKAY(zephyr_fstab_littlefs, LITTLEFS_ENTRY_CHECK)
#endif
K_MUTEX_DEFINE(file_lock);
static struct fs_file_t handles[CRUX_FILE_POOL_SIZE];
static struct fs_dir_t listings[CRUX_FILE_DIR_POOL_SIZE];
static char roots[CRUX_FILE_ROOTS_MAX][64];
static char paths[CRUX_FILE_POOL_SIZE][sizeof(roots[0]) + CRUX_FILE_NATIVE_LEAF_MAX + 1];
static crux_file_result_t cleanup_error;
#if defined(CRUX_FILE_NATIVE_LITTLEFS)
/* LittleFS closes a file whose write failed without committing it, and reports success. So a
 * writable handle keeps the first error of a native call, and every later call on it returns that
 * error, close included: no sync or close acknowledges lost data. */
static crux_file_result_t handle_errors[CRUX_FILE_POOL_SIZE];
static bool handle_writable[CRUX_FILE_POOL_SIZE];
#endif

/* The error that a handle keeps, and CRUX_FILE_OK for a provider that keeps none. */
static crux_file_result_t kept_error(size_t s)
{
#if defined(CRUX_FILE_NATIVE_LITTLEFS)
    return handle_errors[s];
#else
    ARG_UNUSED(s);
    return CRUX_FILE_OK;
#endif
}

/* Returns the result of a native call on a handle, after keeping it where the provider does. */
static crux_file_result_t keep(size_t s, crux_file_result_t outcome)
{
#if defined(CRUX_FILE_NATIVE_LITTLEFS)
    if (outcome != CRUX_FILE_OK && handle_writable[s] && handle_errors[s] == CRUX_FILE_OK) {
        handle_errors[s] = outcome;
    }
#else
    ARG_UNUSED(s);
#endif
    return outcome;
}

static crux_file_result_t result(int rc)
{
    switch (rc) {
    case 0:
        return CRUX_FILE_OK;
    case -ENOENT:
        return CRUX_FILE_ERR_NOT_FOUND;
    case -ENOSPC:
        return CRUX_FILE_ERR_NO_SPACE;
    case -ENOMEM:
    case -EMFILE:
        return CRUX_FILE_ERR_NO_RESOURCES;
    case -ENODEV:
        return CRUX_FILE_ERR_NOT_READY;
    case -EACCES:
    case -EPERM:
    case -EROFS:
        return CRUX_FILE_ERR_ACCESS;
    case -EINVAL:
        return CRUX_FILE_ERR_INVALID_ARGUMENT;
    case -EFBIG:
    case -EOVERFLOW:
        return CRUX_FILE_ERR_OUT_OF_RANGE;
    case -ENOTSUP:
    case -ENOSYS:
        return CRUX_FILE_ERR_NOT_SUPPORTED;
    default:
        return CRUX_FILE_ERR_IO;
    }
}

void crux_file_lock(void)
{
    __ASSERT_NO_MSG(!k_is_in_isr());
    if (k_mutex_lock(&file_lock, K_FOREVER) != 0) {
        k_panic();
    }
}

void crux_file_unlock(void)
{
    if (k_mutex_unlock(&file_lock) != 0) {
        k_panic();
    }
}

crux_file_result_t crux_file_zephyr_bind_root(crux_file_root_t index, const char *r)
{
    if (index >= CRUX_FILE_ROOTS_MAX || !r || r[0] != '/') {
        return CRUX_FILE_ERR_INVALID_ARGUMENT;
    }
    size_t length = strlen(r);
    if (length < 2 || length >= sizeof(roots[0]) || r[length - 1] == '/') {
        return CRUX_FILE_ERR_INVALID_ARGUMENT;
    }
    if (roots[index][0]) {
        return CRUX_FILE_ERR_INVALID_STATE;
    }
    for (size_t i = 0; i < CRUX_FILE_ROOTS_MAX; i++) {
        if (roots[i][0] && crux_file_paths_overlap(roots[i], r)) {
            return CRUX_FILE_ERR_INVALID_STATE;
        }
    }
    struct fs_dirent st;
    int rc = fs_stat(r, &st);
    if (rc < 0) {
        return result(rc);
    }
    if (st.type != FS_DIR_ENTRY_DIR) {
        return CRUX_FILE_ERR_NOT_SUPPORTED;
    }
    memcpy(roots[index], r, length + 1);
    return CRUX_FILE_OK;
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in crux/file_zephyr.h */
crux_file_result_t crux_file_zephyr_bind_root_limited(crux_file_root_t index, const char *r,
                                                      uint64_t max_bytes)
{
    if (max_bytes == 0) {
        return CRUX_FILE_ERR_INVALID_ARGUMENT;
    }
    crux_file_result_t rc = crux_file_zephyr_bind_root(index, r);
    if (rc != CRUX_FILE_OK) {
        return rc;
    }
    struct fs_statvfs volume;
    int fs_rc = fs_statvfs(r, &volume);
    rc = fs_rc == 0 ? crux_file_limit_root(index, max_bytes, volume.f_frsize) : result(fs_rc);
    if (rc != CRUX_FILE_OK) {
        roots[index][0] = '\0';
    }
    return rc;
}

crux_file_result_t crux_file_zephyr_bind(const char *r)
{
    return crux_file_zephyr_bind_root(CRUX_FILE_ROOT_DEFAULT, r);
}

static crux_file_result_t ready(crux_file_root_t index)
{
    struct fs_dirent st;
    if (!roots[index][0]) {
        return CRUX_FILE_ERR_NOT_READY;
    }
    int rc = fs_stat(roots[index], &st);
    if (rc == -ENOENT || rc == -ENODEV) {
        return CRUX_FILE_ERR_NOT_READY;
    }
    if (rc < 0) {
        return result(rc);
    }
    return st.type == FS_DIR_ENTRY_DIR ? CRUX_FILE_OK : CRUX_FILE_ERR_NOT_READY;
}

/* The VFS logs an error when a native open or unlink finds no file, which is an ordinary result
 * here. Its fs_stat logs none for that, so it is asked first. Any other fs_stat result is left to
 * the native call, which reports it. Not inlined, so that the entry is off the stack by then. */
static __noinline bool is_absent(const char *path)
{
    struct fs_dirent st;
    return fs_stat(path, &st) == -ENOENT;
}

static crux_file_result_t make_path(char *path, size_t capacity, crux_file_root_t index,
                                    const char *name)
{
#if defined(CRUX_FILE_NATIVE_FATFS)
    /* FatFs ignores case and trailing dots. Encode bytes to preserve File identity. */
    static const char hex[] = "0123456789abcdef";
    int n = snprintf(path, capacity, "%s/f", roots[index]);
    if (n < 0 || (size_t)n >= capacity) {
        return CRUX_FILE_ERR_OUT_OF_RANGE;
    }
    size_t pos = (size_t)n;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p) {
        if (capacity - pos <= 2) {
            return CRUX_FILE_ERR_OUT_OF_RANGE;
        }
        path[pos++] = hex[*p >> 4];
        path[pos++] = hex[*p & 0x0f];
    }
    path[pos] = '\0';
#else
    int n = snprintf(path, capacity, "%s/%s", roots[index], name);
    if (n < 0 || (size_t)n >= capacity) {
        return CRUX_FILE_ERR_OUT_OF_RANGE;
    }
#endif
    return CRUX_FILE_OK;
}

#if defined(CRUX_FILE_NATIVE_FATFS)
static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}
#endif

/* The inverse of make_path's leaf. False for a name this provider cannot have written, so that one
 * file has one identity: only the lower-case encoding decodes, and no name holds a NUL. */
static bool decode_leaf(const char *leaf, char *name, size_t capacity)
{
#if defined(CRUX_FILE_NATIVE_FATFS)
    size_t length = strlen(leaf);
    if (leaf[0] != 'f' || length % 2 == 0 || (length - 1) / 2 >= capacity) {
        return false;
    }
    size_t out = 0;
    for (size_t i = 1; i < length; i += 2) {
        int high = hex_digit(leaf[i]);
        int low = hex_digit(leaf[i + 1]);
        if (high < 0 || low < 0 || (high == 0 && low == 0)) {
            return false;
        }
        name[out++] = (char)(high << 4 | low);
    }
    name[out] = '\0';
    return true;
#else
    size_t length = strlen(leaf);
    if (length >= capacity) {
        return false;
    }
    memcpy(name, leaf, length + 1);
    return true;
#endif
}

crux_file_result_t crux_file_impl_open(crux_file_root_t index, size_t s, const char *name,
                                       crux_file_mode_t mode)
{
    crux_file_result_t rc = ready(index);
    if (rc != CRUX_FILE_OK) {
        return rc;
    }
    rc = make_path(paths[s], sizeof(paths[s]), index, name);
    if (rc != CRUX_FILE_OK) {
        return rc;
    }
    fs_mode_t flags = mode == CRUX_FILE_READ ? FS_O_READ : FS_O_READ | FS_O_WRITE;
    if (mode == CRUX_FILE_CREATE_REPLACE) {
        flags |= FS_O_CREATE;
    }
    fs_file_t_init(&handles[s]);
#if defined(CRUX_FILE_NATIVE_LITTLEFS)
    handle_errors[s] = CRUX_FILE_OK;
    handle_writable[s] = mode != CRUX_FILE_READ;
#endif
    if ((flags & FS_O_CREATE) == 0 && is_absent(paths[s])) {
        return CRUX_FILE_ERR_NOT_FOUND;
    }
    int fs_rc = fs_open(&handles[s], paths[s], flags);
#if defined(CRUX_FILE_NATIVE_FATFS)
    if (fs_rc == -EACCES && (flags & FS_O_CREATE) != 0) {
        /* FatFs refuses a new entry with FR_DENIED when the directory cannot grow on a full volume.
         */
        struct fs_statvfs volume;
        if (fs_statvfs(roots[index], &volume) == 0 && volume.f_bfree == 0) {
            return CRUX_FILE_ERR_NO_SPACE;
        }
    }
#endif
#if defined(CRUX_FILE_NATIVE_LITTLEFS)
    if (fs_rc == -EIO && (flags & FS_O_CREATE) != 0) {
        /* LittleFS reports a new entry that finds no room as LFS_ERR_NAMETOOLONG, which Zephyr
         * returns as -EIO. A directory grows by a pair of blocks, so fewer than two free blocks
         * mean a full volume. */
        struct fs_statvfs volume;
        if (fs_statvfs(roots[index], &volume) == 0 && volume.f_bfree < 2) {
            return CRUX_FILE_ERR_NO_SPACE;
        }
    }
#endif
    return result(fs_rc);
}

crux_file_result_t crux_file_impl_truncate(size_t s)
{
    return result(fs_truncate(&handles[s], 0));
}

crux_file_result_t crux_file_impl_read(size_t s, void *b, size_t l, size_t *n)
{
    if (l > INT32_MAX) {
        return CRUX_FILE_ERR_OUT_OF_RANGE;
    }
    if (kept_error(s) != CRUX_FILE_OK) {
        return kept_error(s);
    }
    ssize_t rc = fs_read(&handles[s], b, l);
    if (rc < 0) {
        return keep(s, result((int)rc));
    }
    *n = (size_t)rc;
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_impl_write(size_t s, const void *b, size_t l, size_t *n)
{
    if (l > INT32_MAX) {
        return CRUX_FILE_ERR_OUT_OF_RANGE;
    }
    if (kept_error(s) != CRUX_FILE_OK) {
        return kept_error(s);
    }
    ssize_t rc = fs_write(&handles[s], b, l);
    if (rc < 0) {
        return keep(s, result((int)rc));
    }
#if defined(CRUX_FILE_NATIVE_FATFS)
    if (rc == 0) {
        /* FatFs reports a full volume as zero accepted bytes without an error. */
        return CRUX_FILE_ERR_NO_SPACE;
    }
#endif
    *n = (size_t)rc;
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_impl_seek(size_t s, uint64_t offset)
{
    _Static_assert(sizeof(off_t) == 4 || sizeof(off_t) == 8, "supported VFS offsets");
    /* LittleFS uses signed 32-bit offsets/counts, even with 64-bit off_t. */
    if (offset > INT32_MAX) {
        return CRUX_FILE_ERR_OUT_OF_RANGE;
    }
    if (kept_error(s) != CRUX_FILE_OK) {
        return kept_error(s);
    }
    off_t original = fs_tell(&handles[s]);
    if (original < 0) {
        return keep(s, result((int)original));
    }
    int rc = fs_seek(&handles[s], 0, FS_SEEK_END);
    if (rc < 0) {
        return keep(s, result(rc));
    }
    off_t eof = fs_tell(&handles[s]);
    int restored = fs_seek(&handles[s], original, FS_SEEK_SET);
    if (eof < 0) {
        return keep(s, result((int)eof));
    }
    if (restored < 0) {
        return keep(s, result(restored));
    }
    if (offset > (uint64_t)eof) {
        return CRUX_FILE_ERR_OUT_OF_RANGE;
    }
    return keep(s, result(fs_seek(&handles[s], (off_t)offset, FS_SEEK_SET)));
}

crux_file_result_t crux_file_impl_sync(size_t s)
{
    if (kept_error(s) != CRUX_FILE_OK) {
        return kept_error(s);
    }
    return keep(s, result(fs_sync(&handles[s])));
}

crux_file_result_t crux_file_impl_close(size_t s)
{
    int rc = fs_close(&handles[s]);
    fs_file_t_init(&handles[s]); /* backend may release data even on failure */
    crux_file_result_t closed = result(rc);
    return closed != CRUX_FILE_OK ? closed : kept_error(s);
}

crux_file_result_t crux_file_impl_remove(crux_file_root_t index, const char *name)
{
    crux_file_result_t rc = ready(index);
    if (rc != CRUX_FILE_OK) {
        return rc;
    }
    char path[sizeof(roots[0]) + CRUX_FILE_NATIVE_LEAF_MAX + 1];
    rc = make_path(path, sizeof(path), index, name);
    if (rc != CRUX_FILE_OK) {
        return rc;
    }
    if (is_absent(path)) {
        return CRUX_FILE_ERR_NOT_FOUND;
    }
    return result(fs_unlink(path));
}

crux_file_result_t crux_file_impl_stat(crux_file_root_t index, const char *name,
                                       crux_file_info_t *out)
{
    crux_file_result_t rc = ready(index);
    if (rc != CRUX_FILE_OK) {
        return rc;
    }
    char path[sizeof(roots[0]) + CRUX_FILE_NATIVE_LEAF_MAX + 1];
    rc = make_path(path, sizeof(path), index, name);
    if (rc != CRUX_FILE_OK) {
        return rc;
    }
    struct fs_dirent st;
    int fs_rc = fs_stat(path, &st);
    if (fs_rc < 0) {
        return result(fs_rc);
    }
    if (st.type != FS_DIR_ENTRY_FILE) {
        return CRUX_FILE_ERR_NOT_FOUND;
    }
    out->size = st.size;
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_impl_size(size_t s, uint64_t *size)
{
    if (kept_error(s) != CRUX_FILE_OK) {
        return kept_error(s);
    }
    off_t original = fs_tell(&handles[s]);
    if (original < 0) {
        return keep(s, result((int)original));
    }
    int rc = fs_seek(&handles[s], 0, FS_SEEK_END);
    if (rc < 0) {
        return keep(s, result(rc));
    }
    off_t eof = fs_tell(&handles[s]);
    int restored = fs_seek(&handles[s], original, FS_SEEK_SET);
    if (eof < 0) {
        return keep(s, result((int)eof));
    }
    if (restored < 0) {
        return keep(s, result(restored));
    }
    *size = (uint64_t)eof;
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_impl_rename(crux_file_root_t index, const char *from, const char *to)
{
    crux_file_info_t source;
    crux_file_result_t rc = crux_file_impl_stat(index, from, &source);
    if (rc != CRUX_FILE_OK) {
        return rc;
    }
    char from_path[sizeof(roots[0]) + CRUX_FILE_NATIVE_LEAF_MAX + 1];
    char to_path[sizeof(roots[0]) + CRUX_FILE_NATIVE_LEAF_MAX + 1];
    rc = make_path(from_path, sizeof(from_path), index, from);
    if (rc != CRUX_FILE_OK) {
        return rc;
    }
    rc = make_path(to_path, sizeof(to_path), index, to);
    if (rc != CRUX_FILE_OK) {
        return rc;
    }
    /* fatfs_rename unlinks an existing destination before its f_rename, so this check under the
     * File lock is what keeps the destination. Any entry counts, because an empty directory would
     * go too. */
    struct fs_dirent st;
    int fs_rc = fs_stat(to_path, &st);
    if (fs_rc == 0) {
        return CRUX_FILE_ERR_EXISTS;
    }
    if (fs_rc != -ENOENT) {
        return result(fs_rc);
    }
    return result(fs_rename(from_path, to_path));
}

crux_file_result_t crux_file_impl_dir_open(size_t d, crux_file_root_t index)
{
    crux_file_result_t rc = ready(index);
    if (rc != CRUX_FILE_OK) {
        return rc;
    }
    fs_dir_t_init(&listings[d]);
    return result(fs_opendir(&listings[d], roots[index]));
}

crux_file_result_t crux_file_impl_dir_read(size_t d, char *name, size_t capacity,
                                           crux_file_info_t *info, bool *end)
{
    for (;;) {
        struct fs_dirent entry;
        int rc = fs_readdir(&listings[d], &entry);
        if (rc < 0) {
            return result(rc);
        }
        if (entry.name[0] == '\0') {
            *end = true;
            return CRUX_FILE_OK;
        }
        if (entry.type == FS_DIR_ENTRY_FILE && decode_leaf(entry.name, name, capacity)) {
            info->size = entry.size;
            return CRUX_FILE_OK;
        }
    }
}

crux_file_result_t crux_file_impl_dir_close(size_t d)
{
    int rc = fs_closedir(&listings[d]);
    fs_dir_t_init(&listings[d]); /* backend may release data even on failure */
    return result(rc);
}

void crux_file_record_cleanup_error(crux_file_result_t error)
{
    cleanup_error = error;
}

crux_file_result_t crux_file_zephyr_last_cleanup_error(void)
{
    return cleanup_error;
}
