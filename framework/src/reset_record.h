/* SPDX-License-Identifier: Apache-2.0 */
#ifndef RESET_RECORD_H
#define RESET_RECORD_H

/*
 * The reset record (specification section 5.7): what the last factory reset or full erase of the
 * device was and how it ended, on a partition of its own outside the volume, so that it outlives
 * both. It holds no account, address, setting or file name, and no time.
 *
 * There are two copies, each with a sequence number and a CRC-32, and a change goes to the older
 * one first, so that a power cut leaves one good copy (label: documented but optional, as in the
 * stores of docs/update-agent-contract.md). The CRC finds damage, not forgery.
 *
 * A record is open while a full erase is requested or has failed, and closed otherwise. The check
 * at each start decides from the two copies whether the volume may be mounted at all. This image
 * writes no open record and cannot carry out a full erase; it only refuses the volume for one.
 *
 * ISO C over reset_port.h, so that a host test runs every case with a power cut at each write
 * (tests/framework/host/test_reset_record.c). Not reentrant; see reset_port.h for the threads.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bytes of a copy, its checksum included. */
#define RESET_RECORD_SIZE 32u
#define RESET_RECORD_COPIES 2u

/* The numbers in these enumerations are stored: never reuse or change one. */
typedef enum {
    RESET_STATE_NONE = 1,      /* closed: nothing has happened since the record was made */
    RESET_STATE_PREPARED = 2,  /* closed: written before the volume is formatted */
    RESET_STATE_STARTED = 3,   /* closed: a factory reset began and has not ended */
    RESET_STATE_ENDED = 4,     /* closed: a factory reset ended with the result */
    RESET_STATE_ERASED = 5,    /* closed: a full erase is done */
    RESET_STATE_REQUESTED = 6, /* open: a full erase was requested */
    RESET_STATE_FAILED = 7,    /* open: a full erase failed */
} reset_state_t;

typedef enum {
    RESET_OPERATION_NONE = 0,
    RESET_OPERATION_RESET = 1,
    RESET_OPERATION_ERASE = 2,
} reset_operation_t;

typedef enum {
    RESET_SOURCE_NONE = 0,
    RESET_SOURCE_INPUT = 1,   /* the physical input of the product */
    RESET_SOURCE_COMMAND = 2, /* the command "factory reset" */
} reset_source_t;

typedef enum {
    RESET_RESULT_NONE = 0, /* not ended */
    RESET_RESULT_DONE = 1,
    RESET_RESULT_FAILED = 2,
} reset_result_t;

typedef enum {
    RESET_METHOD_NONE = 0,
    RESET_METHOD_ACCOUNTS = 1, /* files and settings removed, accounts erased, identity kept */
    RESET_METHOD_STORE = 2,    /* the same with the whole credential store, identity included */
} reset_method_t;

typedef struct {
    reset_state_t state;
    reset_operation_t operation;
    reset_source_t source;
    reset_result_t result;
    reset_method_t method;
    bool reported;   /* the security event of the operation was handed on */
    uint32_t number; /* of the operation, one more for each */
} reset_record_t;

/* What the check of the two copies allows. */
typedef enum {
    RESET_VERDICT_UNREAD = 0, /* no check yet: nothing may mount or format the volume */
    RESET_VERDICT_CLOSED,     /* normal start */
    RESET_VERDICT_UNSETTLED,  /* closed, but an older copy that contradicts it cannot be replaced */
    RESET_VERDICT_OPEN,       /* a full erase is open */
    RESET_VERDICT_DAMAGED,    /* no copy is valid and the record is not blank */
} reset_verdict_t;

/* The bytes of one copy. */
void crux_framework_reset_encode(const reset_record_t *record, unsigned copy, uint32_t sequence,
                                 uint8_t out[RESET_RECORD_SIZE]);

/* False for bytes that are not a valid record of this copy: another format, a state that this image
 * does not know, the other copy, or a wrong checksum. */
bool crux_framework_reset_decode(const uint8_t data[RESET_RECORD_SIZE], unsigned copy,
                                 reset_record_t *record, uint32_t *sequence);

/*
 * Read both copies, decide, and write again the copy that a power cut or damage left behind. A
 * blank record becomes RESET_STATE_NONE. *repaired is false when a copy could not be written;
 * that stops the volume only with RESET_VERDICT_UNSETTLED. Damaged copies are never written.
 */
reset_verdict_t crux_framework_reset_check(bool *repaired);

/* The verdict of the last check. */
reset_verdict_t crux_framework_reset_verdict(void);

/* The record as the last check or change left it. The state is 0 when there is no valid copy. */
void crux_framework_reset_get(reset_record_t *record);

/*
 * The changes. Each needs RESET_VERDICT_CLOSED, writes both copies, reads each back, and returns
 * true when both hold the new record. After a failed write of one copy the other is not touched.
 */
bool crux_framework_reset_begin(reset_source_t source);
/* Only for the reset that began in this start, also when its begin could not be written. */
bool crux_framework_reset_end(reset_result_t result, reset_method_t method);
bool crux_framework_reset_reported(void);
/* Before the volume is formatted. It writes nothing when both copies say so already. */
bool crux_framework_reset_prepare(void);

#endif
