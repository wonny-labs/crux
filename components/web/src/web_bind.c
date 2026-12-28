/* SPDX-License-Identifier: Apache-2.0 */
#include "crux_web_adapter.h"

#include <string.h>

static bool usable(const char *text, crux_web_is_address_t is_address)
{
    return memchr(text, '\0', CRUX_WEB_BIND_TEXT_SIZE) != NULL && is_address(text);
}

crux_web_result_t crux_web_bind_select(const char *requested, const char *configured, bool fixed,
                                       crux_web_is_address_t is_address,
                                       char store[CRUX_WEB_BIND_TEXT_SIZE])
{
    const char *text = requested != NULL ? requested : configured;

    /* Only the configured text may be empty, which asks for every address. */
    if ((requested != NULL || text[0] != '\0') && !usable(text, is_address)) {
        return requested != NULL ? CRUX_WEB_ERR_INVALID_ARGUMENT : CRUX_WEB_ERR_FAILED;
    }
    if (strcmp(store, text) == 0) {
        return CRUX_WEB_OK;
    }
    if (fixed) {
        return CRUX_WEB_ERR_FAILED;
    }
    memcpy(store, text, strlen(text) + 1u);
    return CRUX_WEB_OK;
}
