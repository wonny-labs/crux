/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FILE_AREA_PORT_H
#define FILE_AREA_PORT_H

/*
 * The port of the file area, with CONFIG_CRUX_FRAMEWORK_FILE_AREA. framework/src declares it and
 * the composition zone (framework/compose/file_area_start.c) implements it with the Crux File
 * service, so this header names no Crux, Zephyr or composition header and is read and tested
 * without them.
 *
 * The area is named "files". Its root is STORAGE_PORT_FILES_ROOT, which the Access start binds, and
 * the Access start also adds the two permissions below to the roles (management_port.h, file_area).
 */

/* The read and write permissions of the area. They are not in the management policy, which names
 * only permissions that every image checks. */
#define FILE_AREA_PORT_PERMISSION_READ "file.read"
#define FILE_AREA_PORT_PERMISSION_WRITE "file.write"

/*
 * Start the File service with the area. It runs once, from thread context, after the services part
 * started Access and the security events, and it returns before any operation of the File service
 * may run (<crux/file_service.h>). In an image with SFTP the SSH step calls it before the server
 * starts (ssh_port.h); in any other image the startup step "file area" calls it. It can wait on
 * storage: it lists the area and clears what an interrupted upload left behind.
 *
 * Returns 0, or the crux_file_service_result_t of the refused start; no area is then available. A
 * root that was not bound does not refuse the start: every operation on the area then answers that
 * it is not ready.
 */
int crux_framework_file_area_port_start(void);

#endif
