/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRASH_PORT_H
#define CRASH_PORT_H

/*
 * The port of the crash record (specification section 5.1), implemented in the adapter zone:
 *
 *   crash_area_zephyr.c   with CONFIG_CRUX_FRAMEWORK_CRASH_RECORD: the memory of the record, the
 *                         retained memory that the devicetree node label crux_framework_crash names
 *   crash_zephyr.c        with CONFIG_CRUX_FRAMEWORK_CRASH_DUMP: the backend of Zephyr's core dump,
 *                         which Zephyr calls before the fatal error handler
 *
 * No call waits. The only lock is the spinlock of the kernel's clock, for the uptime
 * (k_uptime_get_32()): on one processor it only masks interrupts, but with CONFIG_SPIN_VALIDATE=y a
 * fault in the clock's own code fails once more there.
 */

#include <stdbool.h>

#include "crash_record.h"

struct arch_esf;

/* For the fatal error handler: the name of the current thread, or NULL when the pointer to the
 * thread does not lie in known RAM. Reading a wrong one would fault again. */
const char *crux_framework_crash_port_thread_name(void);

/* For the fatal error handler, last: add the fault status registers. It does nothing when the dump
 * of this same fault was not completed, because the registers then belong to a later fault. */
void crux_framework_crash_port_status(const struct arch_esf *esf);

/* The memory itself, for crash_store.h. */
const crash_memory_t *crux_framework_crash_port_memory(void);

/* What the memory holds. */
void crux_framework_crash_port_read(crash_report_t *report);

/* Overwrite the memory. False when it was not possible. */
bool crux_framework_crash_port_erase(void);

#endif
