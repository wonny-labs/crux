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
 *
 * The source also records which of the agent's two passes each read belongs to, so that the command
 * can tell a refusal from a failure by what happened in its own call, not by the agent's state
 * afterwards, which another session may change. The check pass ends when a run of reads that starts
 * at offset 0 and continues each read where the last one ended reaches the end of the file; the
 * check pass reads the whole file that way (G3 makes the image length the file size). The write
 * pass starts with the first later read that neither starts at offset 0 nor continues that run.
 * This follows the agent's read order; the command suite runs over the real agent, so a change to
 * that order fails it.
 */
#ifndef CRUX_UPDATE_AGENT_FILE_SOURCE_H
#define CRUX_UPDATE_AGENT_FILE_SOURCE_H

#include <crux/file_service.h>
#include <crux/update_agent.h>

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    crux_access_session_t session;
    crux_file_service_transfer_t *transfer;
    uint64_t size;
    uint64_t run_end;       /* Where the current run from offset 0 continues. */
    bool run_open;          /* The reads since the last read at offset 0 are contiguous. */
    bool checked;           /* A run from offset 0 reached the end of the file. */
    bool write_pass;        /* A read after that which does not continue the run. */
    bool write_pass_failed; /* A read of the write pass failed. */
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

/** Closes the transfer. Safe to call after a failed open and twice. Keeps the records below. */
void update_file_source_close(update_file_source_t *state);

/** True when the agent's check pass has read the whole file. */
bool update_file_source_checked(const update_file_source_t *state);

/** True when a read of the agent's write pass failed. */
bool update_file_source_write_failed(const update_file_source_t *state);

#endif /* CRUX_UPDATE_AGENT_FILE_SOURCE_H */
