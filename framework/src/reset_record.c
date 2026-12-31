/* SPDX-License-Identifier: Apache-2.0 */

#include "reset_record.h"

#include <string.h>

#include "record_bytes.h"
#include "reset_port.h"

/* The layout of a copy, little-endian. The bytes from AT_RESERVED on are zero. */
#define RECORD_MAGIC 0x54535243u /* "CRST" */
#define RECORD_FORMAT 1u
enum {
    AT_MAGIC = 0,
    AT_FORMAT = 4,
    AT_COPY = 5,
    AT_STATE = 6,
    AT_OPERATION = 7,
    AT_SOURCE = 8,
    AT_RESULT = 9,
    AT_METHOD = 10,
    AT_REPORTED = 11,
    AT_NUMBER = 12,
    AT_SEQUENCE = 16,
    AT_RESERVED = 20,
    AT_CHECKSUM = 28,
};

_Static_assert(AT_CHECKSUM + 4u == RESET_RECORD_SIZE, "the checksum ends the record");

typedef enum { COPY_BLANK, COPY_DAMAGED, COPY_UNREADABLE, COPY_VALID } copy_kind_t;

typedef struct {
    copy_kind_t kind;
    reset_record_t record;
    uint32_t sequence;
} copy_t;

/* One thread at a time (reset_port.h). */
static struct {
    reset_verdict_t verdict;
    reset_record_t record;
    uint32_t sequence;
    unsigned newest; /* the copy that holds the record; a change goes to the other one first */
    bool settled;    /* both copies hold it */
    /* The reset that began in this start, also when its record could not be written. */
    reset_record_t running;
} now;

static uint32_t checksum(const uint8_t data[RESET_RECORD_SIZE])
{
    return crc32_end(crc32_add(CRC32_START, data, AT_CHECKSUM));
}

void crux_framework_reset_encode(const reset_record_t *record, unsigned copy, uint32_t sequence,
                                 uint8_t out[RESET_RECORD_SIZE])
{
    memset(out, 0, RESET_RECORD_SIZE);
    put32(&out[AT_MAGIC], RECORD_MAGIC);
    out[AT_FORMAT] = RECORD_FORMAT;
    out[AT_COPY] = (uint8_t)copy;
    out[AT_STATE] = (uint8_t)record->state;
    out[AT_OPERATION] = (uint8_t)record->operation;
    out[AT_SOURCE] = (uint8_t)record->source;
    out[AT_RESULT] = (uint8_t)record->result;
    out[AT_METHOD] = (uint8_t)record->method;
    out[AT_REPORTED] = record->reported ? 1u : 0u;
    put32(&out[AT_NUMBER], record->number);
    put32(&out[AT_SEQUENCE], sequence);
    put32(&out[AT_CHECKSUM], checksum(out));
}

bool crux_framework_reset_decode(const uint8_t data[RESET_RECORD_SIZE], unsigned copy,
                                 reset_record_t *record, uint32_t *sequence)
{
    /* Only what the start decides from makes a record invalid. The other fields are for a reader,
     * so a value that a later image added does not stop this one. */
    if (get32(&data[AT_MAGIC]) != RECORD_MAGIC || data[AT_FORMAT] != RECORD_FORMAT ||
        data[AT_COPY] != copy || data[AT_STATE] < (uint8_t)RESET_STATE_NONE ||
        data[AT_STATE] > (uint8_t)RESET_STATE_FAILED ||
        get32(&data[AT_CHECKSUM]) != checksum(data)) {
        return false;
    }
    *record = (reset_record_t){
        .state = (reset_state_t)data[AT_STATE],
        .operation = (reset_operation_t)data[AT_OPERATION],
        .source = (reset_source_t)data[AT_SOURCE],
        .result = (reset_result_t)data[AT_RESULT],
        .method = (reset_method_t)data[AT_METHOD],
        .reported = data[AT_REPORTED] != 0u,
        .number = get32(&data[AT_NUMBER]),
    };
    *sequence = get32(&data[AT_SEQUENCE]);
    return true;
}

static bool filled_with(const uint8_t data[RESET_RECORD_SIZE], uint8_t value)
{
    for (size_t index = 0; index < RESET_RECORD_SIZE; index++) {
        if (data[index] != value) {
            return false;
        }
    }
    return true;
}

static copy_t read_copy(unsigned copy)
{
    uint8_t data[RESET_RECORD_SIZE];
    copy_t read = {.kind = COPY_UNREADABLE};

    if (!crux_framework_reset_port_read(copy, data, sizeof data)) {
        return read;
    }
    if (crux_framework_reset_decode(data, copy, &read.record, &read.sequence)) {
        read.kind = COPY_VALID;
    } else {
        read.kind = filled_with(data, 0x00u) || filled_with(data, 0xffu) ? COPY_BLANK
                                                                         : COPY_DAMAGED;
    }
    return read;
}

static bool write_copy(unsigned copy, const reset_record_t *record, uint32_t sequence)
{
    uint8_t data[RESET_RECORD_SIZE];
    uint8_t back[RESET_RECORD_SIZE];

    crux_framework_reset_encode(record, copy, sequence, data);
    return crux_framework_reset_port_write(copy, data, sizeof data) &&
           crux_framework_reset_port_read(copy, back, sizeof back) &&
           memcmp(data, back, sizeof data) == 0;
}

/* Bring the copy that does not hold the record up to date. */
static bool settle(void)
{
    now.settled = write_copy(now.newest ^ 1u, &now.record, now.sequence);
    return now.settled;
}

/* A new record in both copies. The first write replaces the older copy, so until it is read back
 * the newest one is untouched; when it fails nothing else is written. */
static bool change(const reset_record_t *record)
{
    const unsigned older = now.newest ^ 1u;

    now.settled = false;
    if (!write_copy(older, record, now.sequence + 1u)) {
        return false;
    }
    now.newest = older;
    now.sequence++;
    now.record = *record;
    return settle();
}

static bool is_open(const reset_record_t *record)
{
    return record->state == RESET_STATE_REQUESTED || record->state == RESET_STATE_FAILED;
}

static bool same(const copy_t *a, const copy_t *b)
{
    return a->sequence == b->sequence && a->record.state == b->record.state &&
           a->record.operation == b->record.operation && a->record.source == b->record.source &&
           a->record.result == b->record.result && a->record.method == b->record.method &&
           a->record.reported == b->record.reported && a->record.number == b->record.number;
}

/* Neither copy is valid: a new device, or damage. */
static reset_verdict_t check_without_record(const copy_t copies[RESET_RECORD_COPIES],
                                            bool *repaired)
{
    static const reset_record_t none = {.state = RESET_STATE_NONE, .reported = true};
    const bool blank = copies[0].kind == COPY_BLANK || copies[1].kind == COPY_BLANK;

    if (!blank || copies[0].kind == COPY_UNREADABLE || copies[1].kind == COPY_UNREADABLE) {
        *repaired = false;
        return RESET_VERDICT_DAMAGED;
    }
    /* The damaged copy, if there is one, is written first: with a cut in that write the other copy
     * is still blank, so the next start finds the same case. */
    now.newest = copies[0].kind == COPY_BLANK ? 0u : 1u;
    now.record = none;
    *repaired = change(&none);
    return RESET_VERDICT_CLOSED;
}

/* The newer of the two copies, or RESET_RECORD_COPIES when two valid ones have no order. */
static unsigned newer_copy(const copy_t copies[RESET_RECORD_COPIES])
{
    if (copies[0].kind != COPY_VALID || copies[1].kind != COPY_VALID) {
        return copies[0].kind == COPY_VALID ? 0u : 1u;
    }
    if (same(&copies[0], &copies[1])) {
        return 0u;
    }
    const uint32_t ahead = copies[0].sequence - copies[1].sequence; /* wraps */

    if (ahead == 0u || ahead == 0x80000000u) {
        return RESET_RECORD_COPIES;
    }
    return ahead < 0x80000000u ? 0u : 1u;
}

static reset_verdict_t decide(bool *repaired)
{
    const copy_t copies[RESET_RECORD_COPIES] = {read_copy(0u), read_copy(1u)};

    if (copies[0].kind != COPY_VALID && copies[1].kind != COPY_VALID) {
        return check_without_record(copies, repaired);
    }
    const unsigned newest = newer_copy(copies);

    if (newest == RESET_RECORD_COPIES) {
        *repaired = false;
        return RESET_VERDICT_DAMAGED;
    }
    const copy_t *other = &copies[newest ^ 1u];

    now.newest = newest;
    now.record = copies[newest].record;
    now.sequence = copies[newest].sequence;
    if (is_open(&now.record)) {
        return RESET_VERDICT_OPEN;
    }
    if (other->kind == COPY_VALID && same(&copies[newest], other)) {
        now.settled = true;
        return RESET_VERDICT_CLOSED;
    }
    /* A copy that damage to the newest one would uncover must not start an old erase. */
    const bool erased_twice =
        other->kind == COPY_VALID && other->record.state == RESET_STATE_ERASED;
    const bool contradicts = (other->kind == COPY_VALID && is_open(&other->record)) ||
                             (now.record.state == RESET_STATE_ERASED && !erased_twice);

    *repaired = settle();
    return contradicts && !*repaired ? RESET_VERDICT_UNSETTLED : RESET_VERDICT_CLOSED;
}

reset_verdict_t crux_framework_reset_check(bool *repaired)
{
    memset(&now, 0, sizeof now);
    *repaired = true;
    now.verdict = decide(repaired);
    return now.verdict;
}

reset_verdict_t crux_framework_reset_verdict(void)
{
    return now.verdict;
}

void crux_framework_reset_get(reset_record_t *record)
{
    *record = now.record;
}

bool crux_framework_reset_begin(reset_source_t source)
{
    const reset_record_t record = {
        .state = RESET_STATE_STARTED,
        .operation = RESET_OPERATION_RESET,
        .source = source,
        .number = now.record.number + 1u,
    };

    if (now.verdict != RESET_VERDICT_CLOSED) {
        return false;
    }
    now.running = record;
    return change(&record);
}

bool crux_framework_reset_end(reset_result_t result, reset_method_t method)
{
    reset_record_t record = now.running;

    if (record.state != RESET_STATE_STARTED) {
        return false;
    }
    record.state = RESET_STATE_ENDED;
    record.result = result;
    record.method = method;
    return change(&record);
}

bool crux_framework_reset_reported(void)
{
    reset_record_t record = now.record;

    record.reported = true;
    return now.verdict == RESET_VERDICT_CLOSED && change(&record);
}

bool crux_framework_reset_prepare(void)
{
    const reset_record_t record = {
        .state = RESET_STATE_PREPARED,
        .reported = true,
        .number = now.record.number,
    };

    if (now.verdict != RESET_VERDICT_CLOSED) {
        return false;
    }
    return (now.settled && now.record.state == RESET_STATE_PREPARED) || change(&record);
}
