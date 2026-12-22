/* SPDX-License-Identifier: Apache-2.0 */
#include "update_agent_file_source.h"

#include <stdint.h>

/* Reads exactly @p length bytes at @p offset, in as many File service reads as it takes. A short
 * read continues; a read of nothing (the file ended early), or an error, fails the whole read. */
static bool source_read(void *context, size_t offset, void *buffer, size_t length)
{
    update_file_source_t *state = context;
    uint8_t *out = buffer;
    size_t done = 0;
    while (done < length) {
        size_t transferred = 0;
        crux_file_service_result_t result =
            crux_file_service_read(state->session, state->transfer, (uint64_t)offset + done,
                                   out + done, length - done, &transferred);
        if (result != CRUX_FILE_SERVICE_OK || transferred == 0u || transferred > length - done) {
            return false;
        }
        done += transferred;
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
    state->session = session;
    state->transfer = NULL;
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
