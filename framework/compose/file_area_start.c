/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The composition zone of the file area: the one place that starts the Crux File service, with the
 * area "files" that SFTP and the commands of the image read and write through, and the areas that
 * they only read: "logs" with the file log, and "crashes" with the crash records. It implements the
 * port that framework/src declares (file_area_port.h), and needs only public Crux headers.
 *
 * The service does not tell its caller when it could not list an area, so this file lists the
 * directory once itself after the start, and logs a failure.
 */

#include "../src/file_area_port.h"
#include "../src/management_policy.h"
#include "../src/root_clear.h"
#include "../src/storage_port.h"

#include <crux/file.h>
#include <crux/file_service.h>
#include <crux/logging.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define LOG_TAG "mgmt"
/* The room for a name that crux_file_dir_read() needs. */
#define NAME_CAPACITY 64u
/* The most entries that the area can hold after a start: the files that any configuration allows
 * (ROOT_CLEAR_ENTRIES_MAX, the top of the range of CONFIG_CRUX_FRAMEWORK_SFTP_MAX_ENTRIES), and the
 * File service's 32 sidecars, which it does not count when it creates them
 * (docs/file-service-contract.md). */
#define LISTED_ENTRIES_MAX (ROOT_CLEAR_ENTRIES_MAX + 32u)

_Static_assert(CONFIG_CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES <=
                   CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES,
               "one file of the file area fits in the area");

/* Each area is on its own root. SFTP writes directly, and a managed-only area refuses every SFTP
 * write (Crux docs/sftp-design.md), so the area "files" allows both modes; the partial suffix lets
 * the service remove an upload that never finished. The areas "logs" and "crashes" have no write
 * permission, so they are read-only. The limits of a read-only area bound nothing here; the file
 * log and the crash record store keep their own. */
static const crux_file_area_t areas[] = {
    {
        .name = "files",
        .root = STORAGE_PORT_FILES_ROOT,
        .read_permission = FILE_AREA_PORT_PERMISSION_READ,
        .write_permission = FILE_AREA_PORT_PERMISSION_WRITE,
        .max_file_bytes = (uint64_t)CONFIG_CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES,
        .max_area_bytes = (uint64_t)CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES,
        .max_entries = (uint16_t)CONFIG_CRUX_FRAMEWORK_SFTP_MAX_ENTRIES,
        .partial_suffix = ".filepart",
        .write_modes = CRUX_FILE_SERVICE_MANAGED | CRUX_FILE_SERVICE_DIRECT,
    },
#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
    {
        .name = "logs",
        .root = STORAGE_PORT_LOGS_ROOT,
        .read_permission = FILE_AREA_PORT_PERMISSION_LOG_READ,
        .max_file_bytes = (uint64_t)CONFIG_CRUX_LOG_FILE_FILE_BYTES,
        .max_area_bytes =
            (uint64_t)CONFIG_CRUX_LOG_FILE_FILES * (uint64_t)CONFIG_CRUX_LOG_FILE_FILE_BYTES,
        .max_entries = (uint16_t)CONFIG_CRUX_LOG_FILE_FILES,
    },
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE
    /* A record can hold any data of the thread that failed, passwords and keys included. So it has
     * an area of its own, and not log.read, which a product may give to more roles. */
    {
        .name = "crashes",
        .root = STORAGE_PORT_CRASHES_ROOT,
        .read_permission = MANAGEMENT_PERMISSION_ACCESS_MANAGE,
        .max_file_bytes = INT32_MAX,
        .max_area_bytes = INT32_MAX,
        .max_entries = (uint16_t)(2u * (CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_FILES + 1u)),
    },
#endif
};

/* The two roots of the credential store, which no area may reach. */
static const crux_file_root_t reserved_roots[] = {STORAGE_PORT_STORE_ROOT_A,
                                                  STORAGE_PORT_STORE_ROOT_B};

/* A log line when the directory of the area cannot be listed to its end. It changes nothing: the
 * File service has made the same attempt, and has marked the area failed if it failed there. An
 * error that only that attempt met has no line. Neither has a root that is not ready: one that
 * could not be bound has its line from the Access start (access_start.c). The listing stops after
 * the most files that the area can hold; the deadline of the step covers a read that does not
 * return. The first error counts. */
static void log_unlisted_area(void)
{
    crux_file_dir_t *dir = NULL;
    crux_file_result_t result = crux_file_dir_open(STORAGE_PORT_FILES_ROOT, &dir);

    if (result == CRUX_FILE_ERR_NOT_READY) {
        return;
    }
    if (result == CRUX_FILE_OK) {
        char name[NAME_CAPACITY];
        crux_file_info_t info;
        bool end = false;

        /* One read more than the entries, for the end. */
        for (unsigned int reads = 0; result == CRUX_FILE_OK && !end; reads++) {
            result = reads <= LISTED_ENTRIES_MAX
                         ? crux_file_dir_read(dir, name, sizeof name, &info, &end)
                         : CRUX_FILE_PARTIAL;
        }
        const crux_file_result_t closed = crux_file_dir_close(&dir);

        if (result == CRUX_FILE_OK) {
            result = closed;
        }
    }
    if (result != CRUX_FILE_OK) {
        char text[CRUX_LOG_TEXT_MAX];

        (void)snprintf(text, sizeof text,
                       "file area not listed result=%d: it may not work until a restart",
                       (int)result);
        (void)crux_log_write(CRUX_LOG_ERROR, LOG_TAG, text);
    }
}

int crux_framework_file_area_port_start(void)
{
    static const crux_file_service_config_t files = {
        .areas = areas,
        .area_count = sizeof areas / sizeof areas[0],
        .reserved_roots = reserved_roots,
        .reserved_root_count = sizeof reserved_roots / sizeof reserved_roots[0],
        .no_credential_store = false,
    };

    const crux_file_service_result_t started = crux_file_service_start(&files);

    if (started == CRUX_FILE_SERVICE_OK) {
        log_unlisted_area();
    }
    return (int)started;
}
