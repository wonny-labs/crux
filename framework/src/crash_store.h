/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRASH_STORE_H
#define CRASH_STORE_H

/*
 * The crash record as files (CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE, specification section 5.1): a
 * start copies the record that the RAM kept (crash_record.h) to the volume. ISO C and the public
 * Crux headers only, so host tests cut it at every step (tests/framework/host/test_crash_store.c).
 *
 * Each record is two files in STORAGE_PORT_CRASHES_ROOT, with one number, one above the highest
 * there is:
 *
 *   crash-<n>.bin   the bytes of the RAM area up to the end of the dump, for scripts/crash_dump.py
 *   crash-<n>.txt   crux_framework_crash_text(), written last: a record without it is not whole
 *
 * Rules:
 *   - A record that is not whole is removed at the next start. No other name is touched.
 *   - CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_FILES records stay. A new one is whole before the oldest
 *     goes, so a write that fails costs no older record.
 *   - Of one place in one image two records stay, and a third is only logged. A fault that comes at
 *     every start then neither wears the medium nor removes the record of another fault.
 *   - What is not stored stays in the RAM for the next start. After a store the RAM is erased when
 *     the volume keeps its files (CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP), and stays otherwise.
 *   - A reset while storing counts as an attempt. After CRASH_STORE_ATTEMPTS of them the dump is
 *     erased and the cause stays, so a record that makes the store fail cannot make a restart loop.
 */

#include <stdbool.h>
#include <stdint.h>

#include "crash_record.h"

#define CRASH_STORE_ATTEMPTS 2u
#define CRASH_STORE_SAME_PLACE 2u
/* The files that the root holds at most: one record more than stays, while it is written. */
#define CRASH_STORE_RECORDS_MAX (CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_FILES + 1u)

/* One piece of the work, on the storage worker, which feeds its watchdog channel between two calls.
 * True when more is to do in this start. */
bool crux_framework_crash_store_work(void);

typedef enum {
    CRASH_STORE_DONE = 0,
    CRASH_STORE_BUSY,      /* a record is being stored, another command or a reset runs */
    CRASH_STORE_FAILED,    /* the volume or the RAM did not answer */
    CRASH_STORE_INCOMPLETE /* a clear left files, or did not see the end of them */
} crash_store_result_t;

typedef struct {
    unsigned removed;
    unsigned left;
} crash_store_cleared_t;

/* For an operator, on a thread that may wait on storage: remove every file of the root, and erase
 * the record in the RAM. A file that a reader has open stays. The counts are always set. The caller
 * has checked the permission. */
crash_store_result_t crux_framework_crash_store_clear(crash_store_cleared_t *cleared);

typedef struct {
    unsigned long number; /* 0 when there is no more */
    uint64_t bytes;       /* of the .bin file */
    char text[CRASH_TEXT_SIZE];
} crash_store_entry_t;

/* The whole record with the lowest number above after. */
crash_store_result_t crux_framework_crash_store_next(unsigned long after,
                                                     crash_store_entry_t *entry);

/* Before a planned reset, on the reboot thread: end the store for this boot. A record that is being
 * written is given up and stays in the RAM, without an attempt. False when a call to the volume
 * does not return in this time; a factory reset then removes nothing. Only the first call waits. A
 * starting value, not measured on a target. */
#define CRASH_STORE_CLOSE_MS 5000u
bool crux_framework_crash_store_close(void);

#endif
