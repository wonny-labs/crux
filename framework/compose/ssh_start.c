/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The composition zone of SSH: the one place that starts the Crux SSH server, through the
 * composition interface <crux/ssh_zephyr.h>, and, with SFTP, the Crux File service that SFTP reads
 * and writes through. It implements the port that framework/src declares (ssh_port.h).
 *
 * The server's settings are Crux's CONFIG_CRUX_SSH_* symbols, and its host key is the device's,
 * from the credential store, which Crux generates at the first start. Crux's CONFIG_CRUX_SSH needs
 * wolfSSH, so only the Wolf profile builds this file; it includes no wolfSSL, wolfSSH or Zephyr
 * header.
 */

#include "../src/ssh_port.h"

#include <crux/logging.h>
#include <crux/ssh_zephyr.h>
#include <crux/status.h>

#include <stdbool.h>
#include <stdio.h>

#ifdef CONFIG_CRUX_SSH_SFTP
#include "../src/storage_port.h"

#include <crux/file.h>
#include <crux/file_service.h>
#endif

#define LOG_TAG "ssh"

#ifdef CONFIG_CRUX_SSH_SFTP
_Static_assert(CONFIG_CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES <= CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES,
               "one file of the SFTP area fits in the area");

/* One area, on its own root. SFTP writes directly, and a managed-only area refuses every SFTP
 * write (Crux docs/sftp-design.md), so the area allows both modes; the partial suffix lets the
 * service remove an upload that never finished. */
static crux_file_area_t areas[] = {{
    .name = "files",
    .root = STORAGE_PORT_FILES_ROOT,
    .read_permission = SSH_PORT_PERMISSION_FILE_READ,
    .write_permission = SSH_PORT_PERMISSION_FILE_WRITE,
    .max_file_bytes = (uint64_t)CONFIG_CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES,
    .max_area_bytes = (uint64_t)CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES,
    .max_entries = (uint16_t)CONFIG_CRUX_FRAMEWORK_SFTP_MAX_ENTRIES,
    .partial_suffix = ".filepart",
    .write_modes = CRUX_FILE_SERVICE_MANAGED | CRUX_FILE_SERVICE_DIRECT,
}};

/* The two roots of the credential store, which no area may reach. */
static const crux_file_root_t reserved_roots[] = {STORAGE_PORT_STORE_ROOT_A,
                                                  STORAGE_PORT_STORE_ROOT_B};
#endif

static bool started;

static ssh_port_status_t refused(const char *step, int result, ssh_port_status_t status)
{
    char text[CRUX_LOG_TEXT_MAX];

    (void)snprintf(text, sizeof text, "ssh start refused at %s result=%d", step, result);
    (void)crux_log_write(CRUX_LOG_ERROR, LOG_TAG, text);
    return status;
}

ssh_port_status_t crux_framework_ssh_port_start(void)
{
    if (started) {
        return SSH_PORT_ERR_ALREADY_STARTED;
    }
    started = true;

#ifdef CONFIG_CRUX_SSH_SFTP
    static const crux_file_service_config_t files = {
        .areas = areas,
        .area_count = sizeof areas / sizeof areas[0],
        .reserved_roots = reserved_roots,
        .reserved_root_count = sizeof reserved_roots / sizeof reserved_roots[0],
        .no_credential_store = false,
    };
    const crux_file_service_result_t service = crux_file_service_start(&files);

    if (service != CRUX_FILE_SERVICE_OK) {
        return refused("file service", (int)service, SSH_PORT_ERR_FILE_SERVICE);
    }
#endif
    const crux_status_t status = crux_ssh_start();

    /* <crux/ssh_zephyr.h>: no host key from the store, or Access not initialised. */
    if (status == CRUX_ERR_NO_DATA) {
        return refused("host key", (int)status, SSH_PORT_ERR_HOST_KEY);
    }
    if (status == CRUX_ERR_NOT_READY) {
        return refused("access", (int)status, SSH_PORT_ERR_SERVER);
    }
    if (status != CRUX_OK) {
        return refused("server", (int)status, SSH_PORT_ERR_SERVER);
    }

    /* The fingerprint is public: an operator compares it with what the SSH client shows at the
     * first connection. The private key is never read here. */
    char fingerprint[CRUX_SSH_FINGERPRINT_SIZE];
    char text[CRUX_LOG_TEXT_MAX];

    if (crux_ssh_host_key_fingerprint(fingerprint, sizeof fingerprint) != CRUX_OK) {
        (void)snprintf(fingerprint, sizeof fingerprint, "%s", "unavailable");
    }
    (void)snprintf(text, sizeof text, "ssh started on port %d host key %s", CONFIG_CRUX_SSH_PORT,
                   fingerprint);
    (void)crux_log_write(CRUX_LOG_INFO, LOG_TAG, text);
    return SSH_PORT_OK;
}
