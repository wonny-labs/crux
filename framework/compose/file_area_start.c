/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The composition zone of the file area: the one place that starts the Crux File service, with the
 * area "files" that SFTP and the commands of the image read and write through. It implements the
 * port that framework/src declares (file_area_port.h), and needs only public Crux headers.
 */

#include "../src/file_area_port.h"
#include "../src/storage_port.h"

#include <crux/file.h>
#include <crux/file_service.h>

#include <stdbool.h>
#include <stdint.h>

_Static_assert(CONFIG_CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES <=
                   CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES,
               "one file of the file area fits in the area");

/* One area, on its own root. SFTP writes directly, and a managed-only area refuses every SFTP
 * write (Crux docs/sftp-design.md), so the area allows both modes; the partial suffix lets the
 * service remove an upload that never finished. */
static const crux_file_area_t areas[] = {{
    .name = "files",
    .root = STORAGE_PORT_FILES_ROOT,
    .read_permission = FILE_AREA_PORT_PERMISSION_READ,
    .write_permission = FILE_AREA_PORT_PERMISSION_WRITE,
    .max_file_bytes = (uint64_t)CONFIG_CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES,
    .max_area_bytes = (uint64_t)CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES,
    .max_entries = (uint16_t)CONFIG_CRUX_FRAMEWORK_SFTP_MAX_ENTRIES,
    .partial_suffix = ".filepart",
    .write_modes = CRUX_FILE_SERVICE_MANAGED | CRUX_FILE_SERVICE_DIRECT,
}};

/* The two roots of the credential store, which no area may reach. */
static const crux_file_root_t reserved_roots[] = {STORAGE_PORT_STORE_ROOT_A,
                                                  STORAGE_PORT_STORE_ROOT_B};

int crux_framework_file_area_port_start(void)
{
    static const crux_file_service_config_t files = {
        .areas = areas,
        .area_count = sizeof areas / sizeof areas[0],
        .reserved_roots = reserved_roots,
        .reserved_root_count = sizeof reserved_roots / sizeof reserved_roots[0],
        .no_credential_store = false,
    };

    return (int)crux_file_service_start(&files);
}
