/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SSH_PORT_H
#define SSH_PORT_H

/*
 * The port of the SSH step. framework/src declares it and the composition zone
 * (framework/compose/ssh_start.c) implements it with Crux's composition interface
 * <crux/ssh_zephyr.h> and, with SFTP, the File service, so this header names no Crux, Zephyr or
 * composition header and is read and tested without them.
 *
 * crux_framework_ssh_port_start() runs once, from thread context, after the services part started
 * Access, the configuration and status services and, with the command line over SSH, after the
 * serial command line passed its tables to the Crux registry (cli_port.h). With SFTP it first
 * starts the File service with the area "files" on STORAGE_PORT_FILES_ROOT; then it starts the SSH
 * server and logs its port and the public fingerprint of the host key.
 *
 * crux_framework_ssh_port_stop() runs on the reboot thread, at a factory reset, before any file is
 * removed: it stops the server, which ends every SSH and SFTP session first, and no start follows
 * it. A restart follows the reset whatever its result. Only a reset call that returns, which no
 * target is expected to do, leaves SSH off until the device is reset.
 */

/* The read and write permissions of the SFTP area. They are not in the management policy, which
 * names only permissions that every image checks; the Access start adds them to the roles in an
 * image with SFTP (management_port.h, sftp_area). */
#define SSH_PORT_PERMISSION_FILE_READ "file.read"
#define SSH_PORT_PERMISSION_FILE_WRITE "file.write"

typedef enum {
    SSH_PORT_OK = 0,
    SSH_PORT_ERR_ALREADY_STARTED = -1, /* A second start, or one after a stop; nothing changed. */
    SSH_PORT_ERR_FILE_SERVICE = -2,    /* The File service refused the area; no server runs. */
    SSH_PORT_ERR_HOST_KEY = -3,        /* The credential store gave no host key; no server runs. */
    SSH_PORT_ERR_SERVER = -4, /* Access not ready, or the server did not start; none runs. */
    SSH_PORT_ERR_STOP = -5,   /* Still starting, or the server refused to stop; it may serve. */
} ssh_port_status_t;

/* Start SSH, or refuse and leave it off. */
ssh_port_status_t crux_framework_ssh_port_start(void);

/* Stop SSH for good: OK when no server runs afterwards, also when none ever started; a later start
 * is refused. SSH_PORT_ERR_STOP otherwise. It waits until every session has ended. */
ssh_port_status_t crux_framework_ssh_port_stop(void);

#endif
