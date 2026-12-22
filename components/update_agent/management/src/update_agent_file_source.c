/* SPDX-License-Identifier: Apache-2.0 */
#include "update_agent_file_source.h"

/* Places a read in the agent's passes before it runs, so that a failed read is placed too. */
static void place_read(update_file_source_t *state, size_t offset)
{
    if (offset == 0u) {
        state->run_open = true;
        state->run_end = 0;
    } else if (!state->run_open || (uint64_t)offset != state->run_end) {
        state->run_open = false;
        if (state->checked) {
            state->write_pass = true;
        }
    }
}

/* Reads exactly @p length bytes at @p offset, in as many File service reads as it takes. A short
 * read continues; a read of nothing (the file ended early), or an error, fails the whole read. */
static bool source_read(void *context, size_t offset, void *buffer, size_t length)
{
    update_file_source_t *state = context;
    uint8_t *out = buffer;
    size_t done = 0;
    place_read(state, offset);
    while (done < length) {
        size_t transferred = 0;
        crux_file_service_result_t result =
            crux_file_service_read(state->session, state->transfer, (uint64_t)offset + done,
                                   out + done, length - done, &transferred);
        if (result != CRUX_FILE_SERVICE_OK || transferred == 0u || transferred > length - done) {
            state->run_open = false;
            state->write_pass_failed = state->write_pass_failed || state->write_pass;
            return false;
        }
        done += transferred;
    }
    if (state->run_open) {
        state->run_end = (uint64_t)offset + length;
        state->checked = state->checked || state->run_end == state->size;
    }
    return true;
}

crux_file_service_result_t update_file_source_open(update_file_source_t *state,
                                                   crux_access_session_t session, const char *area,
                                                   const char *name, crux_update_source_t *source)
{
    if (state == NULL || source == NULL) {
        return CRUX_FILE_SERVICE_ERR_INVALID_ARGUMENT;
    }
    *state = (update_file_source_t){0};
    state->session = session;
    crux_file_service_result_t result = crux_file_service_open(
        session, area, name, CRUX_FILE_SERVICE_OPEN_READ, 0u, &state->transfer);
    if (result != CRUX_FILE_SERVICE_OK) {
        state->transfer = NULL;
        return result;
    }
    uint64_t size = 0;
    result = crux_file_service_size(session, state->transfer, &size);
#if SIZE_MAX < UINT64_MAX
    if (result == CRUX_FILE_SERVICE_OK && size > SIZE_MAX) {
        result = CRUX_FILE_SERVICE_ERR_LIMIT;
    }
#endif
    if (result != CRUX_FILE_SERVICE_OK) {
        update_file_source_close(state);
        return result;
    }
    state->size = size;
    *source = (crux_update_source_t){(size_t)size, source_read, state};
    return CRUX_FILE_SERVICE_OK;
}

void update_file_source_close(update_file_source_t *state)
{
    if (state != NULL && state->transfer != NULL) {
        (void)crux_file_service_close(&state->transfer);
        state->transfer = NULL;
    }
}

bool update_file_source_checked(const update_file_source_t *state)
{
    return state->checked;
}

bool update_file_source_write_failed(const update_file_source_t *state)
{
    return state->write_pass_failed;
}
