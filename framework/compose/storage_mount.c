/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The storage step of the composition zone: the one place that mounts a file system and binds it
 * to Crux File. It implements the port that framework/src declares, with the composition interface
 * that Crux publishes for this (<crux/file_zephyr.h>) and the Zephyr headers on the zone's
 * allow-list in docs/framework/composition-zone.md. The volume is the devicetree entry labelled
 * crux_framework_storage: a "zephyr,fstab,fatfs" node, a "zephyr,fstab,littlefs" node on a flash
 * partition, a "crux,fstab,littlefs-disk" node on a whole disk such as an SD card, or a
 * "crux,fstab,reliance-edge" node on a partition of a crux,flash-disk device. The
 * file system's own binding declares the file system object, so this file needs no vendor or file
 * system library header.
 */

#include "../src/storage_port.h"

#include <crux/file.h>
#include <crux/file_zephyr.h>

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/devicetree.h>
#include <zephyr/fs/fs.h>

#define STORAGE_NODE DT_NODELABEL(crux_framework_storage)
#define FILES_DIRECTORY "files"
/* File accepts 2 to 63 characters, so the buffer holds 63 and the end of string. */
#define PATH_CAPACITY 64u

FS_FSTAB_DECLARE_ENTRY(STORAGE_NODE);

static struct fs_mount_t *volume(void)
{
    return &FS_FSTAB_ENTRY(STORAGE_NODE);
}

/* The directory of the volume that File uses: the mount point and "/files". */
static int files_path(char *path, size_t capacity)
{
    const int length = snprintf(path, capacity, "%s/%s", volume()->mnt_point, FILES_DIRECTORY);

    return (length > 0 && (size_t)length < capacity) ? 0 : -1;
}

/* Two images may mount the volume only through the framework: one that keeps it, and one with the
 * reset record, whose check comes before every mount and format (reset_report.h). */
#if defined(CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP)
#define ONLY_MOUNT "CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP"
#elif defined(CONFIG_CRUX_FRAMEWORK_RESET_RECORD)
#define ONLY_MOUNT "CONFIG_CRUX_FRAMEWORK_RESET_RECORD"
#endif
#ifdef ONLY_MOUNT
#if DT_NODE_HAS_COMPAT(STORAGE_NODE, zephyr_fstab_littlefs)
/* Zephyr's LittleFS mount formats a volume that it cannot read, unless the entry says no-format. */
_Static_assert(DT_PROP(STORAGE_NODE, no_format),
               ONLY_MOUNT " needs the property no-format in the devicetree entry "
                          "crux_framework_storage");
/* Another entry on the same partition is a second file system object over the same blocks. Its
 * mount, which may be Zephyr's automount before the framework starts, could format or damage the
 * volume. */
#define NOT_ON_THE_VOLUME(node)                                                                    \
    _Static_assert(                                                                                \
        DT_SAME_NODE(node, STORAGE_NODE) ||                                                        \
            !DT_SAME_NODE(DT_PHANDLE(node, partition), DT_PHANDLE(STORAGE_NODE, partition)),       \
        DT_NODE_PATH(node) " is on the partition of the volume that " ONLY_MOUNT " protects");
DT_FOREACH_STATUS_OKAY(zephyr_fstab_littlefs, NOT_ON_THE_VOLUME)
#elif !DT_NODE_HAS_COMPAT(STORAGE_NODE, crux_fstab_reliance_edge) &&                               \
    defined(CONFIG_FS_FATFS_MOUNT_MKFS)
/* The FAT mount formats a disk without a file system, and the devicetree entry cannot forbid it. */
#ifdef CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP
#error "CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP excludes CONFIG_FS_FATFS_MOUNT_MKFS for a FAT volume"
#else
#error "CONFIG_CRUX_FRAMEWORK_RESET_RECORD excludes CONFIG_FS_FATFS_MOUNT_MKFS for a FAT volume"
#endif
#endif
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_RESET_RECORD
/* Zephyr mounts such an entry before the framework starts, so before the check of the record. */
_Static_assert(!DT_PROP(STORAGE_NODE, automount),
               "CONFIG_CRUX_FRAMEWORK_RESET_RECORD excludes the property automount in the "
               "devicetree entry crux_framework_storage");
#endif

/* The framework of an image that keeps the volume has no call that could format it. */
#if defined(CONFIG_FILE_SYSTEM_MKFS) && !defined(CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP)
/* Format the volume and create the directory that File uses. */
static storage_port_status_t format_and_prepare(void)
{
    char path[PATH_CAPACITY];

#if DT_NODE_HAS_COMPAT(STORAGE_NODE, zephyr_fstab_littlefs)
    /* LittleFS on a flash partition: the device is the flash area, and the volume's own
     * configuration from the devicetree. */
    if (fs_mkfs(volume()->type, (uintptr_t)volume()->storage_dev, volume()->fs_data, 0) != 0) {
        return STORAGE_PORT_ERR_FORMAT;
    }
#elif DT_NODE_HAS_COMPAT(STORAGE_NODE, crux_fstab_littlefs_disk)
    /* LittleFS on a whole disk: the device is the name of the disk, which the flag says. */
    if (fs_mkfs(volume()->type, (uintptr_t)volume()->storage_dev, volume()->fs_data,
                FS_MOUNT_FLAG_USE_DISK_ACCESS) != 0) {
        return STORAGE_PORT_ERR_FORMAT;
    }
#elif DT_NODE_HAS_COMPAT(STORAGE_NODE, crux_fstab_reliance_edge)
    /* Reliance Edge: the device is the name of the disk, and the adapter stays inside the partition
     * of the entry. */
    if (fs_mkfs(volume()->type, (uintptr_t)volume()->storage_dev, NULL, 0) != 0) {
        return STORAGE_PORT_ERR_FORMAT;
    }
#else
    /* FAT: the disk is the mount point without its leading slash, as the file system library names
     * it. */
    if (fs_mkfs(volume()->type, (uintptr_t)(volume()->mnt_point + 1), NULL, 0) != 0) {
        return STORAGE_PORT_ERR_FORMAT;
    }
#endif
    if (fs_mount(volume()) != 0) {
        return STORAGE_PORT_ERR_MOUNT;
    }
    if (files_path(path, sizeof path) != 0 || fs_mkdir(path) != 0) {
        return STORAGE_PORT_ERR_LAYOUT;
    }
    return STORAGE_PORT_OK;
}
#else
static storage_port_status_t format_and_prepare(void)
{
    return STORAGE_PORT_ERR_FORMAT;
}
#endif

/* The result of the last first mount, for crux_framework_storage_port_last_error(). */
static int mount_error;

int crux_framework_storage_port_last_error(void)
{
    return mount_error;
}

storage_port_status_t crux_framework_storage_port_mount(storage_port_policy_t policy)
{
    const int result = fs_mount(volume());

    mount_error = result;
    if (result == 0) {
        return STORAGE_PORT_OK;
    }
    if (result == -EBUSY) {
        return STORAGE_PORT_ERR_ALREADY_MOUNTED;
    }
    if (policy == STORAGE_PORT_FORMAT_ON_FAILED_MOUNT) {
        return format_and_prepare();
    }
    return STORAGE_PORT_ERR_MOUNT;
}

storage_port_status_t crux_framework_storage_port_bind(void)
{
    char path[PATH_CAPACITY];

    if (files_path(path, sizeof path) != 0) {
        return STORAGE_PORT_ERR_BIND;
    }
    switch (crux_file_zephyr_bind(path)) {
    case CRUX_FILE_OK:
        return STORAGE_PORT_OK;
    case CRUX_FILE_ERR_INVALID_STATE:
        return STORAGE_PORT_ERR_ALREADY_BOUND;
    default:
        return STORAGE_PORT_ERR_BIND;
    }
}

#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS
/*
 * Access only: the two directories of the credential store and the application data root. This
 * part is compiled only when the framework's Access symbol is on, with or without web management.
 */

/* The two directories of the credential store of management, one for each of its slots. */
#define STORE_DIRECTORY_A "secure-a"
#define STORE_DIRECTORY_B "secure-b"

/* A directory of the volume: the mount point, a slash and the name. */
static int directory_path(char *path, size_t capacity, const char *name)
{
    const int length = snprintf(path, capacity, "%s/%s", volume()->mnt_point, name);

    return (length > 0 && (size_t)length < capacity) ? 0 : -1;
}

/* A directory that exists afterwards. An existing entry is fine here: File refuses it at the bind
 * when it is not a directory. */
static int make_directory(const char *path)
{
    const int result = fs_mkdir(path);

    return (result == 0 || result == -EEXIST) ? 0 : -1;
}

storage_port_status_t crux_framework_storage_port_store_bind(void)
{
    char path_a[PATH_CAPACITY];
    char path_b[PATH_CAPACITY];

    if (directory_path(path_a, sizeof path_a, STORE_DIRECTORY_A) != 0 ||
        directory_path(path_b, sizeof path_b, STORE_DIRECTORY_B) != 0) {
        return STORAGE_PORT_ERR_BIND;
    }
    if (make_directory(path_a) != 0 || make_directory(path_b) != 0) {
        return STORAGE_PORT_ERR_LAYOUT;
    }
    switch (crux_file_zephyr_bind_root(STORAGE_PORT_STORE_ROOT_A, path_a)) {
    case CRUX_FILE_OK:
        break;
    case CRUX_FILE_ERR_INVALID_STATE:
        return STORAGE_PORT_ERR_ALREADY_BOUND;
    default:
        return STORAGE_PORT_ERR_BIND;
    }
    switch (crux_file_zephyr_bind_root(STORAGE_PORT_STORE_ROOT_B, path_b)) {
    case CRUX_FILE_OK:
        return STORAGE_PORT_OK;
    case CRUX_FILE_ERR_INVALID_STATE:
        return STORAGE_PORT_ERR_ALREADY_BOUND;
    default:
        return STORAGE_PORT_ERR_BIND;
    }
}
/* The directory of the application's data (specification section 3.2). */
#define APP_DIRECTORY "app"

/* The data root's path and limit, kept for crux_framework_storage_port_root_full(); set once by the
 * bind. */
static char app_path[PATH_CAPACITY];
static uint64_t app_max_bytes;

storage_port_status_t crux_framework_storage_port_app_bind(unsigned long long max_bytes)
{
    char path[PATH_CAPACITY];

    if (max_bytes == 0u || directory_path(path, sizeof path, APP_DIRECTORY) != 0) {
        return STORAGE_PORT_ERR_BIND;
    }
    if (make_directory(path) != 0) {
        return STORAGE_PORT_ERR_LAYOUT;
    }
    switch (crux_file_zephyr_bind_root_limited(STORAGE_PORT_APP_ROOT, path, max_bytes)) {
    case CRUX_FILE_OK:
        (void)snprintf(app_path, sizeof app_path, "%s", path);
        app_max_bytes = max_bytes;
        return STORAGE_PORT_OK;
    case CRUX_FILE_ERR_INVALID_STATE:
        return STORAGE_PORT_ERR_ALREADY_BOUND;
    default:
        return STORAGE_PORT_ERR_BIND;
    }
}

/* A size rounded up to whole allocation units, and at least one unit, as Crux File counts a file
 * against the limit (Crux docs/framework/file-contract.md, "Root byte limits"). */
static uint64_t counted(uint64_t size, uint64_t unit)
{
    const uint64_t units = size == 0u ? 1u : (size + unit - 1u) / unit;

    return units * unit;
}

storage_port_status_t crux_framework_storage_port_root_full(_Bool *full)
{
    struct fs_statvfs volume_info;

    if (full == NULL || app_max_bytes == 0u || fs_statvfs(app_path, &volume_info) != 0 ||
        volume_info.f_frsize == 0u) {
        return STORAGE_PORT_ERR_BIND;
    }
    const uint64_t unit = (uint64_t)volume_info.f_frsize;
    crux_file_dir_t *dir = NULL;
    uint64_t used = 0u;

    if (crux_file_dir_open(STORAGE_PORT_APP_ROOT, &dir) != CRUX_FILE_OK) {
        return STORAGE_PORT_ERR_BIND;
    }
    for (;;) {
        /* crux_file_dir_read() needs at least 64 bytes for a name. */
        char name[64];
        crux_file_info_t info;
        bool end = false;

        if (crux_file_dir_read(dir, name, sizeof name, &info, &end) != CRUX_FILE_OK) {
            (void)crux_file_dir_close(&dir);
            return STORAGE_PORT_ERR_BIND;
        }
        if (end) {
            break;
        }
        used += counted(info.size, unit);
    }
    (void)crux_file_dir_close(&dir);
    *full = used + unit > app_max_bytes;
    return STORAGE_PORT_OK;
}

/* The directory of the file area. Not "files", which crux_framework_storage_port_bind() uses. It is
 * built with Access: the Access start binds it in an image with the area, and a factory reset in
 * any image with Access empties it when it is on the volume (the reset calls below). */
#define SFTP_DIRECTORY "sftp"

storage_port_status_t crux_framework_storage_port_files_bind(void)
{
    char path[PATH_CAPACITY];

    if (directory_path(path, sizeof path, SFTP_DIRECTORY) != 0) {
        return STORAGE_PORT_ERR_BIND;
    }
    if (make_directory(path) != 0) {
        return STORAGE_PORT_ERR_LAYOUT;
    }
    switch (crux_file_zephyr_bind_root(STORAGE_PORT_FILES_ROOT, path)) {
    case CRUX_FILE_OK:
        return STORAGE_PORT_OK;
    case CRUX_FILE_ERR_INVALID_STATE:
        return STORAGE_PORT_ERR_ALREADY_BOUND;
    default:
        return STORAGE_PORT_ERR_BIND;
    }
}

/* The directory of the file log. As that of the file area, a factory reset empties it in any image
 * with Access. */
#define LOGS_DIRECTORY "logs"

/* From the binding of the log root: its limit, 0 while it is not bound, and the size of the volume.
 */
static uint64_t logs_limit;
static uint64_t logs_volume_bytes;

storage_port_status_t crux_framework_storage_port_logs_bind(unsigned long files,
                                                            unsigned long file_bytes)
{
    char path[PATH_CAPACITY];
    struct fs_statvfs volume_info;

    if (directory_path(path, sizeof path, LOGS_DIRECTORY) != 0 ||
        fs_statvfs(volume()->mnt_point, &volume_info) != 0 || volume_info.f_frsize == 0u) {
        return STORAGE_PORT_ERR_BIND;
    }
    if (make_directory(path) != 0) {
        return STORAGE_PORT_ERR_LAYOUT;
    }
    const uint64_t limit = files * counted(file_bytes, (uint64_t)volume_info.f_frsize);

    logs_limit = 0u;
    switch (crux_file_zephyr_bind_root_limited(STORAGE_PORT_LOGS_ROOT, path, limit)) {
    case CRUX_FILE_OK:
        logs_limit = limit;
        logs_volume_bytes = (uint64_t)volume_info.f_frsize * volume_info.f_blocks;
        return STORAGE_PORT_OK;
    case CRUX_FILE_ERR_INVALID_STATE:
        return STORAGE_PORT_ERR_ALREADY_BOUND;
    default:
        return STORAGE_PORT_ERR_BIND;
    }
}

/* The directory of the crash records. As that of the file log, a factory reset empties it in any
 * image with Access. */
#define CRASHES_DIRECTORY "crashes"

/* The limit of the root of the crash records, 0 while it is not bound. */
static uint64_t crashes_limit;

/* The parameters are named in storage_port.h, and one call gives them, in access_start.c. */
/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters) */
storage_port_status_t crux_framework_storage_port_crashes_bind(unsigned long records,
                                                               unsigned long record_bytes,
                                                               unsigned long text_bytes)
{
    char path[PATH_CAPACITY];
    struct fs_statvfs volume_info;

    if (directory_path(path, sizeof path, CRASHES_DIRECTORY) != 0 ||
        fs_statvfs(volume()->mnt_point, &volume_info) != 0 || volume_info.f_frsize == 0u) {
        return STORAGE_PORT_ERR_BIND;
    }
    if (make_directory(path) != 0) {
        return STORAGE_PORT_ERR_LAYOUT;
    }
    const uint64_t unit = (uint64_t)volume_info.f_frsize;
    const uint64_t limit = records * (counted(record_bytes, unit) + counted(text_bytes, unit));

    switch (crux_file_zephyr_bind_root_limited(STORAGE_PORT_CRASHES_ROOT, path, limit)) {
    case CRUX_FILE_OK:
        crashes_limit = limit;
        return STORAGE_PORT_OK;
    case CRUX_FILE_ERR_INVALID_STATE:
        return STORAGE_PORT_ERR_ALREADY_BOUND;
    default:
        return STORAGE_PORT_ERR_BIND;
    }
}

unsigned long long crux_framework_crashes_limit(void)
{
    return crashes_limit;
}

storage_port_status_t crux_framework_storage_port_volume_fits(unsigned long long other_bytes,
                                                              _Bool *fit)
{
    if (logs_limit == 0u) {
        return STORAGE_PORT_ERR_BIND;
    }
    *fit = logs_volume_bytes >= logs_limit && logs_volume_bytes - logs_limit >= other_bytes;
    return STORAGE_PORT_OK;
}

/*
 * The factory reset's calls (storage_port.h). They use the file system's own listing and removal,
 * which show every entry, and not Crux File, whose listing leaves out directories and names it
 * cannot decode. No File root is bound here, so the rule of <crux/file_zephyr.h> that a bind comes
 * before any concurrent File call does not apply.
 *
 * Their state is static, not on the stack: one struct fs_dirent holds a name of up to MAX_FILE_NAME
 * characters (255 with LittleFS), and the stack of the reboot thread is small. The factory reset is
 * their only caller, on the reboot thread or, for the reset input, on the thread of the start
 * function. They are not reentrant.
 */
#define RESET_PATH_CAPACITY (PATH_CAPACITY + 256u)

static char reset_path[RESET_PATH_CAPACITY];
static struct fs_dirent reset_entry;
static struct fs_dir_t reset_listing;

/* The path of relative below the root's directory, in reset_path. */
static int reset_path_of(int root, const char *relative)
{
    const char *name = root == STORAGE_PORT_APP_ROOT       ? APP_DIRECTORY
                       : root == STORAGE_PORT_FILES_ROOT   ? SFTP_DIRECTORY
                       : root == STORAGE_PORT_LOGS_ROOT    ? LOGS_DIRECTORY
                       : root == STORAGE_PORT_CRASHES_ROOT ? CRASHES_DIRECTORY
                                                           : NULL;
    int length = -1;

    if (name == NULL || relative == NULL) {
        return -1;
    }
    if (relative[0] == '\0') {
        length = snprintf(reset_path, sizeof reset_path, "%s/%s", volume()->mnt_point, name);
    } else {
        length = snprintf(reset_path, sizeof reset_path, "%s/%s/%s", volume()->mnt_point, name,
                          relative);
    }
    return (length > 0 && (size_t)length < sizeof reset_path) ? 0 : -1;
}

storage_port_status_t crux_framework_storage_port_first_entry(int root, const char *relative,
                                                              char *name, unsigned long capacity,
                                                              _Bool *directory, _Bool *end)
{
    if (reset_path_of(root, relative) != 0) {
        return STORAGE_PORT_ERR_IO;
    }
    if (relative[0] == '\0') {
        /* fs_stat() answers -ENOENT both for a missing entry and for a path under no mount point.
         * fs_stat() of the mount point itself answers 0 only while it is mounted, so it comes
         * first, and -ENOENT for the root's directory then means that the directory is not there.
         */
        if (fs_stat(volume()->mnt_point, &reset_entry) != 0) {
            return STORAGE_PORT_ERR_IO;
        }
        const int found = fs_stat(reset_path, &reset_entry);

        if (found == -ENOENT) {
            return STORAGE_PORT_ERR_ABSENT;
        }
        if (found != 0 || reset_entry.type != FS_DIR_ENTRY_DIR) {
            return STORAGE_PORT_ERR_IO;
        }
    }
    fs_dir_t_init(&reset_listing);
    if (fs_opendir(&reset_listing, reset_path) != 0) {
        return STORAGE_PORT_ERR_IO;
    }
    /* fs_readdir() leaves out "." and "..". */
    const int read = fs_readdir(&reset_listing, &reset_entry);
    const int closed = fs_closedir(&reset_listing);

    if (read != 0 || closed != 0) {
        return STORAGE_PORT_ERR_IO;
    }
    *end = reset_entry.name[0] == '\0';
    if (*end) {
        return STORAGE_PORT_OK;
    }
    const size_t length = strlen(reset_entry.name);

    if (length >= capacity) {
        return STORAGE_PORT_ERR_IO;
    }
    memcpy(name, reset_entry.name, length + 1u);
    *directory = reset_entry.type == FS_DIR_ENTRY_DIR;
    return STORAGE_PORT_OK;
}

storage_port_status_t crux_framework_storage_port_remove_entry(int root, const char *relative)
{
    if (relative == NULL || relative[0] == '\0' || reset_path_of(root, relative) != 0) {
        return STORAGE_PORT_ERR_IO;
    }
    /* fs_unlink() removes a file or an empty directory, and refuses a directory that is not. */
    return fs_unlink(reset_path) == 0 ? STORAGE_PORT_OK : STORAGE_PORT_ERR_IO;
}
#endif /* CONFIG_CRUX_FRAMEWORK_ACCESS */
