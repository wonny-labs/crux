/* SPDX-License-Identifier: Apache-2.0 */

#include "root_clear.h"
#include "storage_port.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* Static, not on the reboot thread's stack: the walk holds a path and a name of up to
 * ROOT_CLEAR_PATH_MAX bytes each. */
static char path[ROOT_CLEAR_PATH_MAX];
static char name[ROOT_CLEAR_PATH_MAX];

/* A name that stays inside the directory it was listed in. */
static bool name_stays_inside(const char *entry)
{
    return entry[0] != '\0' && strcmp(entry, ".") != 0 && strcmp(entry, "..") != 0 &&
           strchr(entry, '/') == NULL;
}

/* Back from path to its parent directory: the length of the parent's path. */
static size_t parent_of(size_t length)
{
    while (length > 0u && path[length - 1u] != '/') {
        length--;
    }
    length = length > 0u ? length - 1u : 0u;
    path[length] = '\0';
    return length;
}

bool crux_framework_root_reset(int root)
{
    size_t length = 0u;
    size_t removed = 0u;

    path[0] = '\0';
    for (;;) {
        _Bool directory = false;
        _Bool end = false;
        const storage_port_status_t listed = crux_framework_storage_port_first_entry(
            root, path, name, sizeof name, &directory, &end);

        if (listed == STORAGE_PORT_ERR_ABSENT && length == 0u) {
            return true; /* nothing to remove, and nothing is created */
        }
        if (listed != STORAGE_PORT_OK) {
            return false;
        }
        if (end && length == 0u) {
            return true; /* the root's directory lists empty: the only success */
        }
        if (!end) {
            const size_t added = strlen(name);

            if (!name_stays_inside(name) ||
                length + (length > 0u ? 1u : 0u) + added >= sizeof path) {
                return false;
            }
            if (length > 0u) {
                path[length++] = '/';
            }
            memcpy(&path[length], name, added + 1u);
            length += added;
            if (directory) {
                continue; /* empty it first */
            }
        }
        /* A file, or a subdirectory that now lists empty. */
        if (removed == ROOT_CLEAR_ENTRIES_MAX ||
            crux_framework_storage_port_remove_entry(root, path) != STORAGE_PORT_OK) {
            return false;
        }
        removed++;
        length = parent_of(length);
    }
}
