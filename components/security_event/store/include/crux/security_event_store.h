/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file
 * @brief Security event lines kept in a bounded set of files, so that they survive a reset.
 *
 * Status: Experimental (ADR-0001 decision 4). A change is listed in the release notes.
 *
 * The store is the sink of <crux/security_event.h> over Crux File. It appends each line, with a
 * line feed, to the newest of at most CRUX_SECURITY_EVENT_STORE_FILES files of at most
 * CRUX_SECURITY_EVENT_STORE_FILE_BYTES bytes each, in a File root that the composition binds. Every
 * File call runs on the drain thread. Files are not tamper-proof, and they share the volume with
 * other data. See docs/security-event-contract.md.
 */
#ifndef CRUX_SECURITY_EVENT_STORE_H
#define CRUX_SECURITY_EVENT_STORE_H

#include <crux/file.h>
#include <crux/status.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Make the store the security events' sink, writing in this File root.
 *
 * Makes no File call, so the root may still be unbound: each line before the binding is a sink
 * error, and the first line after it opens the files. Call it before crux_security_event_start(),
 * from the thread that calls it. A later call before the start chooses another root.
 *
 * @param root A File root that the composition binds for these files alone.
 * @retval CRUX_OK The store is the sink.
 * @return The result of crux_security_event_set_sink(), such as CRUX_ERR_INVALID_STATE after the
 * start.
 */
crux_status_t crux_security_event_store_attach(crux_file_root_t root);

#ifdef __cplusplus
}
#endif

#endif
