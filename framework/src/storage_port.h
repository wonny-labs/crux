/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STORAGE_PORT_H
#define STORAGE_PORT_H

/*
 * The product-owned port to the storage composition. The framework core declares it and the
 * composition zone (framework/compose) implements it, so the application never includes a Zephyr or
 * a Crux composition header: the link joins the two, no include does. This header has no include of
 * its own, so it stays inside the rules of framework/src.
 *
 * Two calls, in this order, once each, from thread context before any other thread calls File:
 *
 *   crux_framework_storage_port_mount()  makes the volume available. It does not make File ready.
 *   crux_framework_storage_port_bind()   makes File ready. Until it succeeds, every File call
 * returns CRUX_FILE_ERR_NOT_READY.
 *
 * Web management does not bind the directory "files". It makes the volume available with
 * crux_framework_storage_port_mount() and then calls, once, from thread context:
 *
 *   crux_framework_storage_port_store_bind()  creates the two directories of the credential store
 * on the mounted volume and binds them as the File roots STORAGE_PORT_STORE_ROOT_A and
 * STORAGE_PORT_STORE_ROOT_B. It is the only call that makes File ready in that step, and it comes
 * after crux_framework_storage_port_mount().
 *
 * A framework image must not attach the security event file store (<crux/security_event_store.h>)
 * yet: no call here binds a root for it, and a factory reset does not erase its files.
 *
 * A failed call leaves the other state as it was, with one exception: with
 * STORAGE_PORT_FORMAT_ON_FAILED_MOUNT, a call that formatted and mounted the volume and then could
 * not create the directory returns STORAGE_PORT_ERR_LAYOUT with the volume still mounted. A failed
 * bind leaves File unbound, so a later call can succeed. There is no unbind and no second bind.
 */

typedef enum {
    STORAGE_PORT_OK = 0,
    STORAGE_PORT_ERR_MOUNT = -1,  /* the volume did not mount */
    STORAGE_PORT_ERR_FORMAT = -2, /* the volume could not be formatted, or this image cannot */
    STORAGE_PORT_ERR_LAYOUT = -3, /* the directory that File uses could not be created */
    STORAGE_PORT_ERR_BIND = -4,   /* File refused the directory (absent, not a directory) */
    STORAGE_PORT_ERR_ALREADY_MOUNTED = -5, /* the volume is already mounted */
    STORAGE_PORT_ERR_ALREADY_BOUND = -6,   /* File is already bound; there is no rebind */
    STORAGE_PORT_ERR_ABSENT = -7,          /* the root's directory is not on the volume (reset) */
    STORAGE_PORT_ERR_IO = -8,     /* the volume did not answer, or an entry did not fit (reset) */
    STORAGE_PORT_ERR_RECORD = -9, /* the reset record forbids the mount or the format */
} storage_port_status_t;

typedef enum {
    /* Mount what is there. A volume that does not mount stays untouched and the call fails. */
    STORAGE_PORT_KEEP_VOLUME,
    /*
     * When the mount fails, format the volume and create the directory that File uses. It
     * destroys a damaged file system, so it is for a volume that holds nothing worth keeping
     * (a RAM disk, a test). It creates the directory only after a format it ran itself; a volume
     * that mounts is left as it is. An image without the formatting service, or with
     * CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP, cannot use it: it answers STORAGE_PORT_ERR_FORMAT.
     */
    STORAGE_PORT_FORMAT_ON_FAILED_MOUNT,
} storage_port_policy_t;

/* The policy of the image, which the Access start uses: CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP. */
#ifdef CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP
#define STORAGE_PORT_IMAGE_POLICY STORAGE_PORT_KEEP_VOLUME
#else
#define STORAGE_PORT_IMAGE_POLICY STORAGE_PORT_FORMAT_ON_FAILED_MOUNT
#endif

/* Mount the volume that the devicetree entry "crux_framework_storage" describes. */
storage_port_status_t crux_framework_storage_port_mount(storage_port_policy_t policy);

/* The file system's error (a negative errno value) of the last crux_framework_storage_port_mount(),
 * before any format, or 0 when the volume mounted. It tells a volume that could not be read (-EIO),
 * which may mount after a restart, from a volume that is blank or damaged. */
int crux_framework_storage_port_last_error(void);

/* Bind the directory "files" of the mounted volume as File's root. */
storage_port_status_t crux_framework_storage_port_bind(void);

/* The File roots that the credential store of Crux uses: two slots on two directories that do not
 * overlap, as the store requires. The numbers are the product's choice and are given to the store
 * by the composition. */
#define STORAGE_PORT_STORE_ROOT_A 1
#define STORAGE_PORT_STORE_ROOT_B 2

/*
 * Create the directories "secure-a" and "secure-b" of the mounted volume, if they are not there
 * yet, and bind them as the File roots STORAGE_PORT_STORE_ROOT_A and STORAGE_PORT_STORE_ROOT_B.
 * Neither is the directory that crux_framework_storage_port_bind() uses, and neither contains the
 * other. A failed directory leaves File unbound (STORAGE_PORT_ERR_LAYOUT); a root that File
 * refuses, or one that is already bound, returns STORAGE_PORT_ERR_BIND or
 * STORAGE_PORT_ERR_ALREADY_BOUND. There is no unbind and no second bind of a root. A consequence:
 * root A stays bound when root B fails, because there is no unbind, and a second call then answers
 * STORAGE_PORT_ERR_ALREADY_BOUND for root A. The caller treats any failure as the end of the
 * management start (management_start.c does), and does not retry.
 */
storage_port_status_t crux_framework_storage_port_store_bind(void);

/* The File root of the application's data (specification section 3.2): the directory "app" of the
 * mounted volume. Neither store directory overlaps it. */
#define STORAGE_PORT_APP_ROOT 3

/*
 * Create the directory "app" of the mounted volume, if it is not there yet, and bind it as the File
 * root STORAGE_PORT_APP_ROOT with a byte limit on its files (specification section 5.4, gap C15):
 * Crux File refuses a write or a create that would take the root above max_bytes with
 * CRUX_FILE_ERR_NO_SPACE, so the application data cannot fill the credential store and the settings
 * file. Same results and rules as crux_framework_storage_port_store_bind(); a max_bytes of zero is
 * STORAGE_PORT_ERR_BIND. The header includes nothing, so the types are the ISO C keywords.
 */
storage_port_status_t crux_framework_storage_port_app_bind(unsigned long long max_bytes);

/*
 * Whether the data root has reached its limit: *full is true when the files of the root, each
 * rounded up to the volume's allocation unit as Crux File counts them, leave less than one unit
 * below the limit, so the next new file or growth is refused. It lists the root, so it takes the
 * time of a listing: call it on the storage worker, never from a status item source. Returns
 * STORAGE_PORT_OK, or STORAGE_PORT_ERR_BIND when the root is not bound or cannot be listed.
 */
storage_port_status_t crux_framework_storage_port_root_full(_Bool *full);

/* The File root of the file area (framework/compose/file_area_start.c): the directory "sftp" of the
 * mounted volume. It overlaps no other root. */
#define STORAGE_PORT_FILES_ROOT 4

/*
 * Create the directory "sftp" of the mounted volume, if it is not there yet, and bind it as the
 * File root STORAGE_PORT_FILES_ROOT, with no byte limit of its own: the File service holds the
 * area's limits. Same results and rules as crux_framework_storage_port_store_bind().
 */
storage_port_status_t crux_framework_storage_port_files_bind(void);

/* The File root of the file log (log_file_start.h): the directory "logs" of the mounted volume. It
 * overlaps no other root. */
#define STORAGE_PORT_LOGS_ROOT 5

/*
 * Create the directory "logs" of the mounted volume, if it is not there yet, and bind it as the
 * File root STORAGE_PORT_LOGS_ROOT with a byte limit that holds this number of files of this size,
 * each rounded up to the volume's allocation unit. Same results and rules as
 * crux_framework_storage_port_store_bind(); a volume that does not give its allocation unit is
 * STORAGE_PORT_ERR_BIND.
 */
storage_port_status_t crux_framework_storage_port_logs_bind(unsigned long files,
                                                            unsigned long file_bytes);

/* The File root of the crash records (crash_store.h): the directory "crashes" of the mounted
 * volume. It overlaps no other root. */
#define STORAGE_PORT_CRASHES_ROOT 6

/*
 * Create the directory "crashes" of the mounted volume, if it is not there yet, and bind it as the
 * File root STORAGE_PORT_CRASHES_ROOT with a byte limit that holds this number of records: one file
 * of record_bytes and one of text_bytes each, rounded up to the volume's allocation unit. Same
 * results and rules as crux_framework_storage_port_logs_bind().
 */
storage_port_status_t crux_framework_storage_port_crashes_bind(unsigned long records,
                                                               unsigned long record_bytes,
                                                               unsigned long text_bytes);

/* The byte limit of that root, or 0 while it is not bound. */
unsigned long long crux_framework_crashes_limit(void);

/*
 * Whether the volume, used bytes included, holds the byte limit of that root and this many bytes of
 * others. A file system keeps some bytes for itself, so the caller adds a reserve. It compares what
 * the binding read and makes no file system call. STORAGE_PORT_ERR_BIND when the root is not bound;
 * *fit is then unchanged.
 */
storage_port_status_t crux_framework_storage_port_volume_fits(unsigned long long other_bytes,
                                                              _Bool *fit);

/*
 * The two calls of a factory reset (root_clear.h). They work on the directory of
 * STORAGE_PORT_APP_ROOT ("app"), STORAGE_PORT_FILES_ROOT ("sftp"), STORAGE_PORT_LOGS_ROOT ("logs")
 * or STORAGE_PORT_CRASHES_ROOT ("crashes") with the file system's own calls, not with Crux File, so
 * they see every entry of any type and any name; a Crux File listing shows only regular files whose
 * names it can decode. They bind nothing, create nothing and need no File root to be bound.
 * relative is a path below that directory, with "/" between names, and "" for the directory itself.
 * The file systems that Crux File supports have no symbolic links, so no path leads out of the
 * directory through a link. No File handle may write to any of them once the reset has started: the
 * framework refuses the reset while the application runs, and stops SSH, the file log and the crash
 * record store first. They keep their state in static storage and are not reentrant: the factory
 * reset, on the reboot thread, is their only caller.
 *
 * first_entry: the first entry of the directory at relative, "." and ".." left out. It writes the
 * entry's name into name (capacity bytes) and whether it is a directory, or sets *end when the
 * directory is empty. STORAGE_PORT_ERR_ABSENT when relative is "" and the mounted volume has no
 * entry of the root's name; STORAGE_PORT_ERR_IO when the volume is not mounted, the path is not a
 * directory, the listing fails or the name does not fit, and for another root.
 */
storage_port_status_t crux_framework_storage_port_first_entry(int root, const char *relative,
                                                              char *name, unsigned long capacity,
                                                              _Bool *directory, _Bool *end);

/*
 * remove_entry: remove the file or the empty directory at relative. Never the root's directory
 * itself: relative "" is refused. STORAGE_PORT_ERR_IO when the file system refuses the removal
 * (a directory that is not empty, a read-only volume), and for another root.
 */
storage_port_status_t crux_framework_storage_port_remove_entry(int root, const char *relative);

#endif
