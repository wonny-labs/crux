/* SPDX-License-Identifier: Apache-2.0 */
#ifndef RECOVERY_H
#define RECOVERY_H

/*
 * The framework's copy of the retained region and the calls that change it (specification sections
 * 5.1 and 5.2): the boot decision of startup step 1, the fault record that the supervisor and the
 * fatal error handler write, the operator commands that clear the counter, and the operator reset
 * marker. Each change is written through the retained port at once (retained_port.h). The rules are
 * those of boot_record.h; this file holds the state.
 *
 * Callers: crux_framework_recovery_cause() and crux_framework_recovery_boot() once, from the start
 * function; crux_framework_recovery_load() from the fatal error handler;
 * crux_framework_recovery_fault() from the supervisor thread and from the fatal error handler; the
 * others from any thread. No call blocks.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "boot_record.h"

typedef struct {
    bool retained;     /* the image has a retained region */
    bool region_valid; /* the region held a valid record of the last boot */
    boot_decision_t decision;
} recovery_boot_t;

/*
 * Read the region, decide the boot from the captured reset cause, and write the region back.
 * causes holds BOOT_CAUSE_* bits and counts only when cause_captured. threshold is N.
 */
void crux_framework_recovery_boot(bool cause_captured, uint32_t causes, uint32_t image_id,
                                  uint8_t threshold, uint8_t restart_limit, recovery_boot_t *out);

/* The reset cause of this boot, before step 1 clears its flags: a fault between that and
 * crux_framework_recovery_boot() then still counts, for example, a watchdog reset. */
void crux_framework_recovery_cause(uint32_t causes);

/*
 * For the fault path, before crux_framework_recovery_fault(): a fatal error can come before step 1,
 * in an init function of a driver or of the application. The first call of a boot reads the region
 * and counts a record that no boot has read, by the rules of crux_framework_boot_decide(). It knows
 * the reset cause only once step 1 has captured it. Nothing is written until the record is. After
 * step 1, and at a second call, it does nothing, so no fault is counted twice. When the read itself
 * faults, the second pass through the handler leaves the region as it was and stores no record.
 */
void crux_framework_recovery_load(uint32_t image_id, uint8_t threshold, uint8_t restart_limit);

/* Write a fault record, best effort. The first record of a boot stays: a later one is dropped. */
void crux_framework_recovery_fault(boot_fault_reason_t reason, const char *name, uint32_t uptime_ms,
                                   uint32_t detail);

/*
 * Write the record of a restart by the application or after an alarm, just before the reset. False,
 * with nothing written, before step 1 has read the region. The record of a fault of this boot stays
 * and then counts; a fault that comes after the restart record replaces it. One restart at a time
 * (crux_framework_app_port_lock_restart()).
 */
bool crux_framework_recovery_restart(const char *name, uint32_t uptime_ms);

/* The reset did not happen: the region holds again what it held before the restart record, unless a
 * fault has replaced that. */
void crux_framework_recovery_cancel_restart(void);

/* The counter and the restarts in a row to zero: a successful boot or an authorised operator
 * command. */
void crux_framework_recovery_clear_counter(void);

/* Set or clear the operator reset marker. */
void crux_framework_recovery_marker(bool set);

/* The counter as the region holds it now. */
uint8_t crux_framework_recovery_counter(void);

/* The number of the last fault record, for the crash record that belongs to it. */
uint32_t crux_framework_recovery_fault_sequence(void);

/* The record that this boot reported in step 1, as "reason name uptime_ms", or "none". */
void crux_framework_recovery_last_fault_text(char *text, size_t size);

#endif
