/* SPDX-License-Identifier: Apache-2.0 */
/*
 * An update agent source over a file in a File service area, read with the caller's session. The
 * commands use it; another source of an image can stand beside it without changing the commands'
 * checks.
 *
 * The transfer stays open from update_file_source_open() to update_file_source_close(), so File
 * refuses a writer of the same file for that time. The agent reads the source twice, and every read
 * goes to the file: nothing is cached, so the agent's read-back still catches a file that changed
 * underneath File.
 */
#ifndef CRUX_UPDATE_AGENT_FILE_SOURCE_H
#define CRUX_UPDATE_AGENT_FILE_SOURCE_H

#include <crux/file_service.h>
#include <crux/update_agent.h>

typedef struct {
    crux_access_session_t session;
    crux_file_service_transfer_t *transfer;
} update_file_source_t;

/**
 * Opens @p name in @p area to read, with @p session, and makes @p source over it.
 *
 * @return CRUX_FILE_SERVICE_OK, the File service's refusal, or CRUX_FILE_SERVICE_ERR_LIMIT for a
 *         file larger than a size_t. On any failure nothing stays open.
 */
crux_file_service_result_t update_file_source_open(update_file_source_t *state,
                                                   crux_access_session_t session, const char *area,
                                                   const char *name, crux_update_source_t *source);

/** Closes the transfer. Safe to call after a failed open and twice. */
void update_file_source_close(update_file_source_t *state);

#endif /* CRUX_UPDATE_AGENT_FILE_SOURCE_H */
