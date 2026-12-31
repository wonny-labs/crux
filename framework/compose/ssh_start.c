/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The composition zone of SSH: the one place that starts the Crux SSH server, through the
 * composition interface <crux/ssh_zephyr.h>. With SFTP it first starts the file area that SFTP
 * reads and writes through (file_area_port.h), except with the update commands. It implements the
 * port that framework/src declares (ssh_port.h).
 *
 * The server's settings are Crux's CONFIG_CRUX_SSH_* symbols, and its host key is the device's,
 * from the credential store, which Crux generates at the first start. Crux's CONFIG_CRUX_SSH needs
 * wolfSSH, on the Wolf profile or beside Mbed TLS (ADR-0034); this file includes no wolfSSL,
 * wolfSSH or Zephyr header.
 */

#include "../src/ssh_port.h"

/* In an image with the update commands the step "file area" has started the area. */
#if defined(CONFIG_CRUX_SSH_SFTP) && !defined(CONFIG_CRUX_FRAMEWORK_UPDATE)
#include "../src/file_area_port.h"
#endif

#include <crux/logging.h>
#include <crux/ssh_zephyr.h>
#include <crux/status.h>

#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>

#define LOG_TAG "ssh"

/* The start runs on the start thread and the stop on the reboot thread, so the state is atomic. A
 * stop that finds the start in progress refuses rather than wait for it. */
enum {
    SSH_STATE_IDLE,     /* Never started. */
    SSH_STATE_STARTING, /* The start is running. */
    SSH_STATE_RUNNING,  /* The server serves. */
    SSH_STATE_REFUSED,  /* The start refused; no server runs. */
    SSH_STATE_CLOSED,   /* Stopped, or stopped before any start; no start follows. */
};

static atomic_int state = SSH_STATE_IDLE;

/* The port status first, so that no two neighbouring parameters convert into each other. */
static ssh_port_status_t refused(ssh_port_status_t status, const char *step, int result)
{
    char text[CRUX_LOG_TEXT_MAX];

    atomic_store(&state, SSH_STATE_REFUSED);
    (void)snprintf(text, sizeof text, "ssh start refused at %s result=%d", step, result);
    (void)crux_log_write(CRUX_LOG_ERROR, LOG_TAG, text);
    return status;
}

ssh_port_status_t crux_framework_ssh_port_start(void)
{
    int idle = SSH_STATE_IDLE;

    if (!atomic_compare_exchange_strong(&state, &idle, SSH_STATE_STARTING)) {
        return SSH_PORT_ERR_ALREADY_STARTED;
    }

#if defined(CONFIG_CRUX_SSH_SFTP) && !defined(CONFIG_CRUX_FRAMEWORK_UPDATE)
    const int area = crux_framework_file_area_port_start();

    if (area != 0) {
        return refused(SSH_PORT_ERR_FILE_SERVICE, "file service", area);
    }
#endif
    const crux_status_t status = crux_ssh_start();

    /* <crux/ssh_zephyr.h>: no host key from the store, or Access not initialised. */
    if (status == CRUX_ERR_NO_DATA) {
        return refused(SSH_PORT_ERR_HOST_KEY, "host key", (int)status);
    }
    if (status == CRUX_ERR_NOT_READY) {
        return refused(SSH_PORT_ERR_SERVER, "access", (int)status);
    }
    if (status != CRUX_OK) {
        return refused(SSH_PORT_ERR_SERVER, "server", (int)status);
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
    atomic_store(&state, SSH_STATE_RUNNING);
    return SSH_PORT_OK;
}

/*
 * crux_ssh_stop() ends every connection and logs each session out of Access before it returns
 * (<crux/ssh_zephyr.h>). It takes no timeout: the wolfSSH provider joins its threads without one,
 * and each SSH thread checks for the stop at every poll tick and ends its waits at
 * CONFIG_CRUX_SSH_IO_TIMEOUT_MS, so it returns once each session leaves the command or File service
 * call that it is in. No SSH command of Crux or of the framework saves the configuration: network
 * set only queues its save, and factory reset is a serial command. A product command over SSH
 * (CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH) may save, and then waits up to 5 s for a running save. A
 * stop that never returns is a hang of the reboot thread, which its watchdog channel ends with a
 * reset; the factory reset then reports nothing, and the operator repeats it.
 */
ssh_port_status_t crux_framework_ssh_port_stop(void)
{
    for (;;) {
        int seen = atomic_load(&state);

        switch (seen) {
        case SSH_STATE_IDLE:
        case SSH_STATE_REFUSED:
            /* No server runs; closing first keeps a later start from starting one. */
            if (atomic_compare_exchange_strong(&state, &seen, SSH_STATE_CLOSED)) {
                return SSH_PORT_OK;
            }
            break;
        case SSH_STATE_STARTING:
            (void)crux_log_write(CRUX_LOG_ERROR, LOG_TAG, "ssh stop refused: ssh is starting");
            return SSH_PORT_ERR_STOP;
        case SSH_STATE_RUNNING: {
            const crux_status_t status = crux_ssh_stop();

            if (status != CRUX_OK) {
                char text[CRUX_LOG_TEXT_MAX];

                (void)snprintf(text, sizeof text, "ssh stop refused result=%d", (int)status);
                (void)crux_log_write(CRUX_LOG_ERROR, LOG_TAG, text);
                return SSH_PORT_ERR_STOP;
            }
            atomic_store(&state, SSH_STATE_CLOSED);
            (void)crux_log_write(CRUX_LOG_WARN, LOG_TAG, "ssh stopped: every session ended");
            return SSH_PORT_OK;
        }
        case SSH_STATE_CLOSED:
        default:
            return SSH_PORT_OK;
        }
    }
}
