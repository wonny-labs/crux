/* SPDX-License-Identifier: Apache-2.0 */
/*
 * When the provider's listener reports that SSH makes progress, for a supervisor. Crux code only: a
 * project never includes this header, and it is not a stable interface. See
 * docs/ssh-wolf-provider.md#progress-for-a-supervisor.
 *
 * It names no SSH library type and no Zephyr type, so the Host build tests the whole rule.
 */
#ifndef CRUX_SSH_PROGRESS_H
#define CRUX_SSH_PROGRESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** One connection slot, as the listener sees it. */
typedef struct {
    bool live;         /**< The slot has a worker that has not ended. */
    uint32_t passes;   /**< The passes of its worker's loops, which only ever count up and wrap. */
    uint32_t reported; /**< The passes at the last report: this rule's own, zero at first. */
} crux_ssh_progress_slot_t;

/**
 * Whether the listener reports in this pass: only when every live connection has passed since the
 * last report, so that a connection that hangs ends the reports whatever the others do.
 *
 * @param slots The slots, with live and passes set by the caller for this pass.
 * @param count How many slots there are.
 * @return true to report.
 */
bool crux_ssh_progress_due(crux_ssh_progress_slot_t *slots, size_t count);

#ifdef __cplusplus
}
#endif

#endif /* CRUX_SSH_PROGRESS_H */
