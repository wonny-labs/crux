/* SPDX-License-Identifier: Apache-2.0 */
#ifndef RESET_REPORT_H
#define RESET_REPORT_H

/*
 * What a start does with the reset record (reset_record.h, specification section 5.7): the check,
 * the report of the last operation, and the guard of the volume. Every image with Access and the
 * partition crux_framework_reset_record has it, also one without the reset input and one that
 * prepares a device.
 */

#include "storage_port.h"

#include <stdbool.h>
#include <stddef.h>

/* The startup step before anything touches the volume: check the record, say what is wrong with it,
 * and say how an operation ended that was not reported yet. 0, or -1 when the volume must stay
 * unmounted. */
int crux_framework_reset_record_step(void);

/*
 * Mount the volume, for crux_framework_mgmt_port_core_start(), as
 * crux_framework_storage_port_mount() does, but only when the check allows it, and format it only
 * once both copies of the record say "prepared". So an older request for a full erase can never
 * reach a volume that was made after it. STORAGE_PORT_ERR_RECORD when the record forbids the mount
 * or the format. An image without the record mounts as before.
 */
#ifdef CONFIG_CRUX_FRAMEWORK_RESET_RECORD
storage_port_status_t crux_framework_reset_mount(storage_port_policy_t policy);
#else
static inline storage_port_status_t crux_framework_reset_mount(storage_port_policy_t policy)
{
    return crux_framework_storage_port_mount(policy);
}
#endif

/*
 * Once the security events run: one event for an operation that was not reported yet, then the
 * mark in the record. The mark comes only after Crux has handed the event to the log, so a power
 * cut in between repeats the event. It waits for that for RESET_REPORT_WAIT_MS at most.
 */
void crux_framework_reset_report(void);
#define RESET_REPORT_WAIT_MS 2000u

/* The record as the check found it at this start, for the status service (framework_status.h). */
void crux_framework_status_reset(char *text, size_t size);

#endif
