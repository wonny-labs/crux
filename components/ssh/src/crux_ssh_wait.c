/* SPDX-License-Identifier: Apache-2.0 */
#include "crux_ssh_wait.h"

int32_t crux_ssh_wait_next(int64_t deadline_ms, int64_t now_ms, bool client_sent, int32_t tick_ms)
{
    if (now_ms >= deadline_ms) {
        return CRUX_SSH_WAIT_OVER;
    }
    if (client_sent) {
        return 0;
    }
    return deadline_ms - now_ms < tick_ms ? (int32_t)(deadline_ms - now_ms) : tick_ms;
}
