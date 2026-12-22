/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ROOT_CLEAR_H
#define ROOT_CLEAR_H

/*
 * The removal of every file of one Crux File root at a factory reset: the application data root and
 * the SFTP area's root. Plain C over the public <crux/file.h> and the storage port, so that a host
 * test can run it against a fake Crux File and a fake port. The composition zone calls it
 * (access_start.c).
 */

#include <crux/file.h>

#include <stdbool.h>

/* The most files that one call removes, so that the loop ends if a removal keeps failing silently.
 * It is the top of the range of CONFIG_CRUX_FRAMEWORK_SFTP_MAX_ENTRIES (framework/Kconfig) and far
 * above the application data root's few files. */
#define ROOT_CLEAR_FILES_MAX 1024u

typedef enum {
    /* The root holds no file: every file was removed, or there was none. */
    ROOT_CLEAR_EMPTY = 0,
    /* The root is not bound in this program (Crux File answered NOT_READY or INVALID_ARGUMENT).
     * Nothing was removed, and files from an earlier boot can still be on the medium. */
    ROOT_CLEAR_UNBOUND = 1,
    /* A listing or a removal failed, or the root still held a file after ROOT_CLEAR_FILES_MAX
     * removals. */
    ROOT_CLEAR_FAILED = 2,
} root_clear_result_t;

/*
 * Remove the files of root, one listing per file, with the listing closed before each removal.
 * At most ROOT_CLEAR_FILES_MAX files are removed; the root must then read empty, so a root with
 * exactly that many files is emptied and one with more fails. Crux File lists only regular files
 * and has no directory call, so the root is flat.
 */
root_clear_result_t crux_framework_root_clear(crux_file_root_t root);

/*
 * The factory reset of one root, STORAGE_PORT_APP_ROOT or STORAGE_PORT_FILES_ROOT, in any image with
 * Access: true when the root holds no file afterwards. A root that this image did not bind is bound
 * first if its directory is on the volume (crux_framework_storage_port_reset_bind()), because an
 * earlier image can have left files there; a volume without the directory has nothing to remove,
 * and nothing is created. False when the entry cannot be bound (one that is not a directory), or
 * when crux_framework_root_clear() does not end with an empty root.
 */
bool crux_framework_root_reset(crux_file_root_t root);

#endif /* ROOT_CLEAR_H */
