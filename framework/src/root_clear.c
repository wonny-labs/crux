/* SPDX-License-Identifier: Apache-2.0 */

#include "root_clear.h"
#include "storage_port.h"

#include <crux/file.h>

#include <stdbool.h>
#include <stddef.h>

root_clear_result_t crux_framework_root_clear(crux_file_root_t root)
{
    /* crux_file_dir_read() needs at least 64 bytes for a name. */
    char name[64];
    crux_file_info_t info;

    /* One listing per removal and one more, which must find the root empty: ROOT_CLEAR_FILES_MAX
     * removals take ROOT_CLEAR_FILES_MAX + 1 listings. */
    for (size_t removed = 0u;; removed++) {
        crux_file_dir_t *dir = NULL;
        bool end = false;
        crux_file_result_t result = crux_file_dir_open(root, &dir);

        if (result == CRUX_FILE_ERR_NOT_READY || result == CRUX_FILE_ERR_INVALID_ARGUMENT) {
            return ROOT_CLEAR_UNBOUND;
        }
        if (result != CRUX_FILE_OK) {
            return ROOT_CLEAR_FAILED;
        }
        result = crux_file_dir_read(dir, name, sizeof name, &info, &end);
        (void)crux_file_dir_close(&dir);
        if (result != CRUX_FILE_OK) {
            return ROOT_CLEAR_FAILED;
        }
        if (end) {
            return ROOT_CLEAR_EMPTY;
        }
        if (removed == ROOT_CLEAR_FILES_MAX || crux_file_remove_at(root, name) != CRUX_FILE_OK) {
            return ROOT_CLEAR_FAILED;
        }
    }
}

bool crux_framework_root_reset(crux_file_root_t root)
{
    switch (crux_framework_storage_port_reset_bind((int)root)) {
    case STORAGE_PORT_ERR_ABSENT:
        return true;
    case STORAGE_PORT_OK:
    case STORAGE_PORT_ERR_ALREADY_BOUND:
        return crux_framework_root_clear(root) == ROOT_CLEAR_EMPTY;
    default:
        return false;
    }
}
