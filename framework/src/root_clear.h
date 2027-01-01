/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ROOT_CLEAR_H
#define ROOT_CLEAR_H

/*
 * The factory reset of one root's directory: the application data root ("state"), the file area's
 * root ("update"), the file log's root ("log"), the root of the crash records ("crash"), and the
 * four directories that held the same data under their old names. Plain C over the storage port's
 * two native reset calls (storage_port.h), so that a host test can run it against a fake port. The
 * composition zone calls it (access_start.c).
 */

#include <stdbool.h>

/* The most entries, files and directories together, that one reset removes from one root, so that
 * the walk ends if a removal keeps failing silently. It is the top of the range of
 * CONFIG_CRUX_FRAMEWORK_SFTP_MAX_ENTRIES (framework/Kconfig) and far above the application data
 * root's few files. */
#define ROOT_CLEAR_ENTRIES_MAX 1024u

/* The longest path below the root's directory that the walk can hold, with its terminating null.
 * An entry whose path is longer makes the reset fail. */
#define ROOT_CLEAR_PATH_MAX 256u

/*
 * Remove every entry below the directory of root, STORAGE_PORT_APP_ROOT, STORAGE_PORT_FILES_ROOT,
 * STORAGE_PORT_LOGS_ROOT, STORAGE_PORT_CRASHES_ROOT or one of the old directories
 * (STORAGE_PORT_OLD_APP and the three after it), and leave the directory itself. The walk
 * lists each directory again after every removal and goes into a subdirectory before it removes it,
 * with one path buffer and no recursion; names come only from the listing, and a name that is
 * empty, "." or "..", or holds a "/" stops the walk, so it never leaves the directory. True when
 * the directory lists empty at the end, or is not on the volume. False when a listing or a removal
 * fails, a path does not fit ROOT_CLEAR_PATH_MAX, or the directory still holds an entry after
 * ROOT_CLEAR_ENTRIES_MAX removals: the caller then stops the reset before it erases anything else.
 * Not reentrant (static buffers, as the port's calls).
 */
bool crux_framework_root_reset(int root);

#endif /* ROOT_CLEAR_H */
