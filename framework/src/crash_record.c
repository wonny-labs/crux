/* SPDX-License-Identifier: Apache-2.0 */

#include "crash_record.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "record_bytes.h"

/* The layout of crash_record.h. A head is mark, length and checksum. */
#define HEAD_SIZE 12u
#define CAUSE_HEAD_AT 4u
#define STATUS_HEAD_AT 16u
#define DUMP_HEAD_AT 28u
#define DUMP_FULL_AT 40u

#define CAUSE_MARK 0x53554143u  /* "CAUS" */
#define STATUS_MARK 0x54415453u /* "STAT" */
#define DUMP_MARK 0x504d5544u   /* "DUMP" */

/* Places inside the cause. */
#define AT_REASON 0u
#define AT_UPTIME 4u
#define AT_SEQUENCE 8u
#define AT_FLAGS 12u
#define AT_REGISTERS 16u
#define AT_NAME (AT_REGISTERS + 4u * CRASH_REG_COUNT)
#define AT_IMAGE (AT_NAME + CRASH_NAME_SIZE)

#define FLAG_REGISTERS 0x01u

#define PIECE 64u /* bytes at a time, on the stack */

_Static_assert(AT_IMAGE + CRASH_IMAGE_SIZE == CRASH_CAUSE_SIZE, "size of the cause");
_Static_assert(DUMP_FULL_AT + 4u <= CRASH_CAUSE_AT, "heads end before the cause");
_Static_assert(CRASH_CAUSE_AT + CRASH_CAUSE_SIZE <= CRASH_STATUS_AT, "cause ends before status");
_Static_assert(CRASH_STATUS_AT + CRASH_STATUS_SIZE <= CRASH_DUMP_AT, "status ends before dump");
_Static_assert(CRASH_DUMP_AT < CRASH_AREA_MIN, "room for a dump");

static bool usable(const crash_memory_t *memory)
{
    return memory != NULL && memory->size >= CRASH_AREA_MIN;
}

static bool put_word(const crash_memory_t *memory, size_t at, uint32_t value)
{
    uint8_t bytes[4];

    put32(bytes, value);
    return memory->write(at, bytes, sizeof bytes);
}

/* The length and the checksum of a part, and then its mark. */
static void seal(const crash_memory_t *memory, size_t head_at, uint32_t mark, size_t length,
                 uint32_t checksum)
{
    uint8_t bytes[HEAD_SIZE - 4u];

    put32(&bytes[0], (uint32_t)length);
    put32(&bytes[4], checksum);
    if (memory->write(head_at + 4u, bytes, sizeof bytes)) {
        (void)put_word(memory, head_at, mark);
    }
}

bool crux_framework_crash_begin(crash_writer_t *writer, const crash_memory_t *memory)
{
    memset(writer, 0, sizeof *writer);
    /* The cause goes first: without it no reader uses the other parts. */
    if (!usable(memory) || !put_word(memory, CAUSE_HEAD_AT, 0u) ||
        !put_word(memory, STATUS_HEAD_AT, 0u) || !put_word(memory, DUMP_HEAD_AT, 0u) ||
        !put_word(memory, 0u, CRASH_LAYOUT)) {
        return false;
    }
    writer->memory = memory;
    writer->open = true;
    return true;
}

static void put_text(uint8_t *field, size_t size, const char *text)
{
    for (size_t index = 0; index + 1u < size && text[index] != '\0'; index++) {
        field[index] = (uint8_t)text[index];
    }
}

void crux_framework_crash_put_cause(crash_writer_t *writer, const crash_cause_t *cause)
{
    uint8_t bytes[CRASH_CAUSE_SIZE] = {0};

    if (writer->memory == NULL) {
        return;
    }
    put32(&bytes[AT_REASON], cause->reason);
    put32(&bytes[AT_UPTIME], cause->uptime_ms);
    put32(&bytes[AT_SEQUENCE], cause->sequence);
    put32(&bytes[AT_FLAGS], cause->registers_valid ? FLAG_REGISTERS : 0u);
    for (size_t index = 0; index < CRASH_REG_COUNT; index++) {
        put32(&bytes[AT_REGISTERS + 4u * index], cause->registers[index]);
    }
    put_text(&bytes[AT_NAME], CRASH_NAME_SIZE, cause->name);
    put_text(&bytes[AT_IMAGE], CRASH_IMAGE_SIZE, cause->image);
    if (writer->memory->write(CRASH_CAUSE_AT, bytes, sizeof bytes)) {
        seal(writer->memory, CAUSE_HEAD_AT, CAUSE_MARK, sizeof bytes,
             crc32_end(crc32_add(CRC32_START, bytes, sizeof bytes)));
    }
}

void crux_framework_crash_put_dump(crash_writer_t *writer, const uint8_t *bytes, size_t size)
{
    if (writer->memory == NULL || !writer->open) {
        return;
    }
    const size_t room = writer->memory->size - CRASH_DUMP_AT - writer->stored;
    size_t take = size < room ? size : room;

    /* A dump that has dropped bytes takes no more, or it would have a gap. */
    if (writer->full != writer->stored) {
        take = 0u;
    }
    if (take > 0u && writer->memory->write(CRASH_DUMP_AT + writer->stored, bytes, take)) {
        writer->stored += take;
    }
    writer->full += size;
}

/* The checksum over the word at DUMP_FULL_AT and the stored bytes, as the RAM holds them. */
static bool dump_checksum(const crash_memory_t *memory, size_t stored, uint32_t *checksum)
{
    uint8_t piece[PIECE];
    uint32_t crc = CRC32_START;

    if (!memory->read(DUMP_FULL_AT, piece, 4u)) {
        return false;
    }
    crc = crc32_add(crc, piece, 4u);
    for (size_t at = 0; at < stored; at += sizeof piece) {
        const size_t take = stored - at < sizeof piece ? stored - at : sizeof piece;

        if (!memory->read(CRASH_DUMP_AT + at, piece, take)) {
            return false;
        }
        crc = crc32_add(crc, piece, take);
    }
    *checksum = crc32_end(crc);
    return true;
}

void crux_framework_crash_end_dump(crash_writer_t *writer)
{
    uint32_t checksum;

    if (writer->memory == NULL || !writer->open) {
        return;
    }
    writer->open = false;
    if (put_word(writer->memory, DUMP_FULL_AT, (uint32_t)writer->full) &&
        dump_checksum(writer->memory, writer->stored, &checksum)) {
        seal(writer->memory, DUMP_HEAD_AT, DUMP_MARK, writer->stored, checksum);
    }
}

void crux_framework_crash_put_status(crash_writer_t *writer, const crash_status_t *status)
{
    uint8_t bytes[CRASH_STATUS_SIZE];

    if (writer->memory == NULL) {
        return;
    }
    put32(&bytes[0], status->cfsr);
    put32(&bytes[4], status->hfsr);
    put32(&bytes[8], status->mmfar);
    put32(&bytes[12], status->bfar);
    if (writer->memory->write(CRASH_STATUS_AT, bytes, sizeof bytes)) {
        seal(writer->memory, STATUS_HEAD_AT, STATUS_MARK, sizeof bytes,
             crc32_end(crc32_add(CRC32_START, bytes, sizeof bytes)));
    }
}

/* Read a part of a fixed size. False unless its head and its checksum hold. */
static bool read_part(const crash_memory_t *memory, size_t head_at, uint32_t mark, size_t at,
                      uint8_t *bytes, size_t size)
{
    uint8_t head[HEAD_SIZE];

    return memory->read(head_at, head, sizeof head) && get32(&head[0]) == mark &&
           get32(&head[4]) == size && memory->read(at, bytes, size) &&
           get32(&head[8]) == crc32_end(crc32_add(CRC32_START, bytes, size));
}

static void read_cause(const crash_memory_t *memory, crash_report_t *report)
{
    uint8_t bytes[CRASH_CAUSE_SIZE];
    crash_cause_t *cause = &report->cause;

    if (!read_part(memory, CAUSE_HEAD_AT, CAUSE_MARK, CRASH_CAUSE_AT, bytes, sizeof bytes)) {
        return;
    }
    cause->reason = get32(&bytes[AT_REASON]);
    cause->uptime_ms = get32(&bytes[AT_UPTIME]);
    cause->sequence = get32(&bytes[AT_SEQUENCE]);
    cause->registers_valid = (get32(&bytes[AT_FLAGS]) & FLAG_REGISTERS) != 0u;
    for (size_t index = 0; index < CRASH_REG_COUNT; index++) {
        cause->registers[index] = get32(&bytes[AT_REGISTERS + 4u * index]);
    }
    memcpy(cause->name, &bytes[AT_NAME], CRASH_NAME_SIZE - 1u);
    memcpy(cause->image, &bytes[AT_IMAGE], CRASH_IMAGE_SIZE - 1u);
    report->cause_valid = true;
}

static void read_status(const crash_memory_t *memory, crash_report_t *report)
{
    uint8_t bytes[CRASH_STATUS_SIZE];

    if (!read_part(memory, STATUS_HEAD_AT, STATUS_MARK, CRASH_STATUS_AT, bytes, sizeof bytes)) {
        return;
    }
    report->status.cfsr = get32(&bytes[0]);
    report->status.hfsr = get32(&bytes[4]);
    report->status.mmfar = get32(&bytes[8]);
    report->status.bfar = get32(&bytes[12]);
    report->status_valid = true;
}

static void read_dump(const crash_memory_t *memory, crash_report_t *report)
{
    uint8_t head[HEAD_SIZE + 4u]; /* and the word at DUMP_FULL_AT, which follows it */
    uint32_t checksum;

    if (!memory->read(DUMP_HEAD_AT, head, sizeof head) || get32(&head[0]) != DUMP_MARK ||
        get32(&head[4]) > memory->size - CRASH_DUMP_AT ||
        get32(&head[HEAD_SIZE]) < get32(&head[4]) ||
        !dump_checksum(memory, get32(&head[4]), &checksum) || checksum != get32(&head[8])) {
        return;
    }
    report->dump_stored = get32(&head[4]);
    report->dump_full = get32(&head[HEAD_SIZE]);
    report->dump_valid = true;
}

void crux_framework_crash_read(const crash_memory_t *memory, crash_report_t *report)
{
    uint8_t layout[4];

    memset(report, 0, sizeof *report);
    if (!usable(memory) || !memory->read(0u, layout, sizeof layout) ||
        get32(layout) != CRASH_LAYOUT) {
        return;
    }
    read_cause(memory, report);
    read_status(memory, report);
    read_dump(memory, report);
}

bool crux_framework_crash_erase(const crash_memory_t *memory)
{
    static const uint8_t zeros[PIECE];
    bool erased = memory != NULL;

    /* On after a failed write: what can go must go. */
    for (size_t at = 0; memory != NULL && at < memory->size; at += sizeof zeros) {
        const size_t take = memory->size - at < sizeof zeros ? memory->size - at : sizeof zeros;

        erased = memory->write(at, zeros, take) && erased;
    }
    return erased;
}

/* A text of the record as one word of a log line, which takes no control byte. */
static void put_printable(char *out, size_t size, const char *text)
{
    size_t length = 0;

    for (; length + 1u < size && text[length] != '\0'; length++) {
        out[length] = text[length] > ' ' && text[length] <= '~' ? text[length] : '?';
    }
    out[length] = '\0';
}

static void cause_line(const crash_cause_t *cause, char *text, size_t size)
{
    char name[CRASH_NAME_SIZE];

    put_printable(name, sizeof name, cause->name[0] != '\0' ? cause->name : "unknown");
    if (!cause->registers_valid) {
        (void)snprintf(text, size,
                       "last crash reason=%" PRIu32 " thread=%s registers=none uptime_ms=%" PRIu32,
                       cause->reason, name, cause->uptime_ms);
        return;
    }
    (void)snprintf(text, size,
                   "last crash reason=%" PRIu32 " thread=%s pc=0x%08" PRIx32 " lr=0x%08" PRIx32
                   " exception=%" PRIu32 " uptime_ms=%" PRIu32,
                   cause->reason, name, cause->registers[CRASH_REG_PC],
                   cause->registers[CRASH_REG_LR], cause->registers[CRASH_REG_XPSR] & 0x1ffu,
                   cause->uptime_ms);
}

bool crux_framework_crash_line(const crash_report_t *report, unsigned line, char *text, size_t size)
{
    char image[CRASH_IMAGE_SIZE];

    if (!report->cause_valid) {
        return false;
    }
    switch (line) {
    case 0u:
        cause_line(&report->cause, text, size);
        return true;
    case 1u:
        (void)snprintf(text, size,
                       "last crash cfsr=0x%08" PRIx32 " hfsr=0x%08" PRIx32 " mmfar=0x%08" PRIx32
                       " bfar=0x%08" PRIx32,
                       report->status.cfsr, report->status.hfsr, report->status.mmfar,
                       report->status.bfar);
        return report->status_valid;
    case 2u:
        put_printable(image, sizeof image, report->cause.image);
        (void)snprintf(text, size, "last crash image=%s", image);
        return true;
    case 3u:
        if (report->dump_stored < report->dump_full) {
            (void)snprintf(text, size, "last crash dump=%zu bytes in RAM, cut from %zu",
                           report->dump_stored, report->dump_full);
        } else {
            (void)snprintf(text, size, "last crash dump=%zu bytes in RAM", report->dump_stored);
        }
        return report->dump_valid;
    default:
        return false;
    }
}
