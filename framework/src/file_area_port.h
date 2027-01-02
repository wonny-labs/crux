/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FILE_AREA_PORT_H
#define FILE_AREA_PORT_H

/*
 * The port of the file area, with CONFIG_CRUX_FRAMEWORK_FILE_AREA. framework/src declares it and
 * the composition zone (framework/compose/file_area_start.c) implements it with the Crux File
 * service, so this header names no Crux, Zephyr or composition header and is read and tested
 * without them.
 *
 * The area is named "update". Its root is STORAGE_PORT_FILES_ROOT, which the Access start binds,
 * and the Access start also adds the two permissions below to the roles (management_port.h,
 * file_area).
 * With CONFIG_CRUX_FRAMEWORK_LOG_FILE a second area, "log", shows the files of the file log
 * (STORAGE_PORT_LOGS_ROOT) for reading only: no session can write, rename or remove them there.
 * With CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE the area "crash" shows the crash records
 * (STORAGE_PORT_CRASHES_ROOT) in the same way, to a role with MANAGEMENT_PERMISSION_ACCESS_MANAGE.
 */

/* Defined in an image that the framework serves SFTP from: the SSH step then starts the area,
 * unless the image has the update commands, and the texts for the operator speak of SFTP.
 * CONFIG_CRUX_SSH_SFTP alone does not start the server. */
#if defined(CONFIG_CRUX_FRAMEWORK_SSH) && defined(CONFIG_CRUX_SSH_SFTP)
#define FILE_AREA_PORT_SFTP 1
#endif

/* The read and write permissions of the area. They are not in the management policy, which names
 * only permissions that every image checks. */
#define FILE_AREA_PORT_PERMISSION_READ "file.read"
#define FILE_AREA_PORT_PERMISSION_WRITE "file.write"
/* The read permission of the log files, which only a role that manages accounts gets: they hold the
 * names of users and what they did. */
#define FILE_AREA_PORT_PERMISSION_LOG_READ "log.read"

/*
 * Start the File service with the area. It runs once, from thread context, after the services part
 * started Access and the security events, and it returns before any operation of the File service
 * may run (<crux/file_service.h>). In an image with SFTP the SSH step calls it before the server
 * starts (ssh_port.h); in any other image, and in every image with the update commands, the startup
 * step "file area" calls it. It can wait on
 * storage: it lists the area and clears what an interrupted upload left behind.
 *
 * Returns 0, or the crux_file_service_result_t of the refused start; no area is then available.
 *
 * 0 does not mean that the area is usable. A root that was not bound does not refuse the start, and
 * the Access start logs it: every operation on the area then answers ERR_NOT_READY. A listing or a
 * clean-up that failed does not refuse it either: every operation then answers ERR_IO until the
 * next reset. The File service has no public call that shows this at the start, because each
 * operation checks the permission of a session before the state of the area. So this function lists
 * the directory once more itself and logs a listing that fails. Nothing logs a failure that this
 * second listing does not meet: a clean-up that failed, an error that has gone, or a bound root
 * that is no longer ready.
 */
int crux_framework_file_area_port_start(void);

#endif
