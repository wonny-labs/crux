/* SPDX-License-Identifier: Apache-2.0 */
/*
 * What a provider's loop does after a pass that did not finish: try again, wait for the socket, or
 * stop. Crux code only: a project never includes this header, and it is not a stable interface. See
 * docs/ssh-wolf-provider.md#waiting-for-a-client for the bounds that follow.
 *
 * It names no SSH library type and no Zephyr type, so the Host build tests the whole rule.
 */
#ifndef CRUX_SSH_WAIT_H
#define CRUX_SSH_WAIT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** The wait has reached its deadline. */
#define CRUX_SSH_WAIT_OVER (-1)

/**
 * Chooses the next step of a loop that waits for a client.
 *
 * The deadline comes first. A message that the client sent, such as a window adjustment or a part
 * of a key exchange, is a reason to try again at once and never a reason to wait for longer, so the
 * client's messages cannot move the end of the wait.
 *
 * @param deadline_ms When the wait ends, on the clock of now_ms.
 * @param now_ms The time now.
 * @param client_sent The last pass handled something that the client sent.
 * @param tick_ms The longest single wait, at least 1, after which the loop looks at its own
 * reasons to stop.
 * @return CRUX_SSH_WAIT_OVER, 0 to try again at once, or how long to wait for the socket, from 1 to
 * tick_ms and never past the deadline.
 */
int32_t crux_ssh_wait_next(int64_t deadline_ms, int64_t now_ms, bool client_sent, int32_t tick_ms);

#ifdef __cplusplus
}
#endif

#endif /* CRUX_SSH_WAIT_H */
