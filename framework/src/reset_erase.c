/* SPDX-License-Identifier: Apache-2.0 */

#include "reset_erase.h"

#include <stddef.h>

#include "storage_port.h"

reset_erase_stop_t crux_framework_reset_erase(const reset_erase_port_t *port, bool whole_store)
{
    /* Each directory, and then the one that held the same data under its old name. */
    static const struct {
        int root;
        reset_erase_stop_t stop;
    } directories[] = {
        {STORAGE_PORT_APP_ROOT, RESET_ERASE_APPLICATION},
        {STORAGE_PORT_OLD_APP, RESET_ERASE_APPLICATION},
        {STORAGE_PORT_FILES_ROOT, RESET_ERASE_FILE_AREA},
        {STORAGE_PORT_OLD_SFTP, RESET_ERASE_FILE_AREA},
        {STORAGE_PORT_LOGS_ROOT, RESET_ERASE_LOGS},
        {STORAGE_PORT_OLD_LOGS, RESET_ERASE_LOGS},
        {STORAGE_PORT_CRASHES_ROOT, RESET_ERASE_CRASHES},
        {STORAGE_PORT_OLD_CRASHES, RESET_ERASE_CRASHES},
    };

    for (size_t index = 0; index < sizeof directories / sizeof directories[0]; index++) {
        if (!port->empty(directories[index].root)) {
            return directories[index].stop;
        }
    }
    /* The temporary first: a reset in between leaves the settings file, never a temporary alone
     * (Crux docs/management-in-a-product.md, "Factory reset"). */
    if (!port->remove_settings(true) || !port->remove_settings(false)) {
        return RESET_ERASE_SETTINGS;
    }
    return port->erase_store(whole_store) ? RESET_ERASE_DONE : RESET_ERASE_ACCOUNTS;
}
