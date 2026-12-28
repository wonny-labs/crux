/* SPDX-License-Identifier: Apache-2.0 */

#include "crash_record.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "record_bytes.h"

/* The layout of crash_record.h. A head is mark, length and checksum. */
#define HEAD_SIZE 12u
#define DUMP_FULL_AT 40u

typedef struct {
    size_t head_at;
    uint32_t mark;
    size_t at;
    size_t size; /* bytes of the part, or zero for the dump, which has no fixed size */
} part_t;

static const part_t cause_part = {4u, 0x53554143u /* "CAUS" */, CRASH_CAUSE_AT, CRASH_CAUSE_SIZE};
static const part_t status_part = {16u, 0x54415453u /* "STAT" */, CRASH_STATUS_AT,
                                   CRASH_STATUS_SIZE};
static const part_t dump_part = {28u, 0x504d5544u /* "DUMP" */, CRASH_DUMP_AT, 0u};

typedef struct {
    size_t length;
    uint32_t checksum;
} head_t;

/* Places inside the cause. */
#define AT_REASON 0u
#define AT_UPTIME 4u
#define AT_SEQUENCE 8u
#define AT_FLAGS 12u
#define AT_REGISTERS 16u
#define AT_NAME (AT_REGISTERS + 4u * CRASH_REG_COUNT)
#define AT_IMAGE (AT_NAME + CRASH_NAME_SIZE)

#define FLAG_REGISTERS 0x01u

/* The upper half of the word at CRASH_ATTEMPTS_AT, "AT". */
#define ATTEMPTS_MARK 0x54410000u
#define ATTEMPTS_MAX 255u

#define PIECE 64u /* bytes at a time, on the stack */

_Static_assert(AT_IMAGE + CRASH_IMAGE_SIZE == CRASH_CAUSE_SIZE, "size of the cause");
_Static_assert(DUMP_FULL_AT + 4u <= CRASH_ATTEMPTS_AT, "heads end before the attempts");
_Static_assert(CRASH_ATTEMPTS_AT + 4u <= CRASH_CAUSE_AT, "attempts end before the cause");
_Static_assert(CRASH_CAUSE_AT + CRASH_CAUSE_SIZE <= CRASH_STATUS_AT, "cause ends before status");
_Static_assert(CRASH_STATUS_AT + CRASH_STATUS_SIZE <= CRASH_DUMP_AT, "status ends before dump");
_Static_assert(CRASH_DUMP_AT < CRASH_AREA_MIN, "room for a dump");

static bool usable(const crash_memory_t *memory)
{
    return memory != NULL && memory->size >= CRASH_AREA_MIN;
}

static bool put_mark(const crash_memory_t *memory, const part_t *part, uint32_t mark)
{
    uint8_t bytes[4];

    put32(bytes, mark);
    return memory->write(part->head_at, bytes, sizeof bytes);
}

/* The length and the checksum of a part, and then its mark. */
static void seal(const crash_memory_t *memory, const part_t *part, const head_t *head)
{
    uint8_t bytes[HEAD_SIZE - 4u];

    put32(&bytes[0], (uint32_t)head->length);
    put32(&bytes[4], head->checksum);
    if (memory->write(part->head_at + 4u, bytes, sizeof bytes)) {
        (void)put_mark(memory, part, part->mark);
    }
}

/* A part of a fixed size, sealed. */
static void put_part(const crash_memory_t *memory, const part_t *part, const uint8_t *bytes)
{
    const head_t head = {part->size, crc32_end(crc32_add(CRC32_START, bytes, part->size))};

    if (memory->write(part->at, bytes, part->size)) {
        seal(memory, part, &head);
    }
}

bool crux_framework_crash_begin(crash_writer_t *writer, const crash_memory_t *memory)
{
    uint8_t layout[4];

    memset(writer, 0, sizeof *writer);
    put32(layout, CRASH_LAYOUT);
    /* The cause goes first: without it no reader uses the other parts. */
    if (!usable(memory) || !put_mark(memory, &cause_part, 0u) ||
        !put_mark(memory, &status_part, 0u) || !put_mark(memory, &dump_part, 0u) ||
        !memory->write(0u, layout, sizeof layout)) {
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
    put_part(writer->memory, &cause_part, bytes);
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
    head_t head = {writer->stored, 0u};
    uint8_t full[4];

    if (writer->memory == NULL || !writer->open) {
        return;
    }
    writer->open = false;
    put32(full, (uint32_t)writer->full);
    if (writer->memory->write(DUMP_FULL_AT, full, sizeof full) &&
        dump_checksum(writer->memory, head.length, &head.checksum)) {
        seal(writer->memory, &dump_part, &head);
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
    put_part(writer->memory, &status_part, bytes);
}

/* Read a part of a fixed size. False unless its head and its checksum hold. */
static bool read_part(const crash_memory_t *memory, const part_t *part, uint8_t *bytes)
{
    uint8_t head[HEAD_SIZE];

    return memory->read(part->head_at, head, sizeof head) && get32(&head[0]) == part->mark &&
           get32(&head[4]) == part->size && memory->read(part->at, bytes, part->size) &&
           get32(&head[8]) == crc32_end(crc32_add(CRC32_START, bytes, part->size));
}

static void read_cause(const crash_memory_t *memory, crash_report_t *report)
{
    uint8_t bytes[CRASH_CAUSE_SIZE];
    crash_cause_t *cause = &report->cause;

    if (!read_part(memory, &cause_part, bytes)) {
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

    if (!read_part(memory, &status_part, bytes)) {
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

    if (!memory->read(dump_part.head_at, head, sizeof head) || get32(&head[0]) != dump_part.mark ||
        get32(&head[4]) > memory->size - CRASH_DUMP_AT ||
        get32(&head[HEAD_SIZE]) < get32(&head[4]) ||
        !dump_checksum(memory, get32(&head[4]), &checksum) || checksum != get32(&head[8])) {
        return;
    }
    report->dump_stored = get32(&head[4]);
    report->dump_full = get32(&head[HEAD_SIZE]);
    report->dump_checksum = checksum;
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

bool crux_framework_crash_matches(const crash_report_t *report, const boot_fault_t *fault)
{
    return report->cause_valid && fault->reason == BOOT_FAULT_FATAL &&
           fault->sequence == report->cause.sequence && fault->detail == report->cause.reason &&
           fault->uptime_ms == report->cause.uptime_ms;
}

/* Zeros from here to the end of the area. */
static bool erase_from(const crash_memory_t *memory, size_t start)
{
    static const uint8_t zeros[PIECE];
    bool erased = memory != NULL;

    /* On after a failed write: what can go must go. */
    for (size_t at = start; memory != NULL && at < memory->size; at += sizeof zeros) {
        const size_t take = memory->size - at < sizeof zeros ? memory->size - at : sizeof zeros;

        erased = memory->write(at, zeros, take) && erased;
    }
    return erased;
}

bool crux_framework_crash_erase(const crash_memory_t *memory)
{
    return erase_from(memory, 0u);
}

bool crux_framework_crash_drop_dump(const crash_memory_t *memory)
{
    const bool unmarked = put_mark(memory, &dump_part, 0u);

    return erase_from(memory, CRASH_DUMP_AT) && unmarked;
}

unsigned crux_framework_crash_attempts(const crash_memory_t *memory)
{
    uint8_t bytes[4];

    if (!memory->read(CRASH_ATTEMPTS_AT, bytes, sizeof bytes) ||
        (get32(bytes) & 0xffff0000u) != ATTEMPTS_MARK || (bytes[0] ^ bytes[1]) != 0xffu) {
        return 0u;
    }
    return bytes[0];
}

bool crux_framework_crash_set_attempts(const crash_memory_t *memory, unsigned attempts)
{
    uint8_t bytes[4];

    if (attempts > ATTEMPTS_MAX) {
        return false;
    }
    put32(bytes, ATTEMPTS_MARK | ((ATTEMPTS_MAX - attempts) << 8) | attempts);
    if (!memory->write(CRASH_ATTEMPTS_AT, bytes, sizeof bytes)) {
        return false;
    }

    uint8_t held[sizeof bytes] = {0};

    return memory->read(CRASH_ATTEMPTS_AT, held, sizeof held) &&
           memcmp(held, bytes, sizeof held) == 0;
}

/* A text of the record as one word of a line, which takes no control byte. */
static void put_printable(char *out, size_t size, const char *text)
{
    size_t length = 0;

    for (; length + 1u < size && text[length] != '\0'; length++) {
        char character = text[length];

        if (character == ' ') {
            character = '_'; /* a thread name can have spaces */
        } else if (character < ' ' || character > '~') {
            character = '?';
        }
        out[length] = character;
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

static char *end_of(crash_text_t *text)
{
    return &text->text[text->length];
}

static size_t room_in(const crash_text_t *text)
{
    return sizeof text->text - text->length;
}

/* Count what snprintf() wrote at the end of the text, or would have written with more room. */
static void added(crash_text_t *text, int length)
{
    const size_t room = room_in(text);

    if (length > 0) {
        text->length += (size_t)length < room ? (size_t)length : room - 1u;
    }
}

#define ADD(text, ...) added(text, snprintf(end_of(text), room_in(text), __VA_ARGS__))

void crux_framework_crash_text(const crash_report_t *report, crash_text_t *text)
{
    const crash_cause_t *cause = &report->cause;
    const uint32_t pc = cause->registers_valid ? cause->registers[CRASH_REG_PC] : 0u;
    char name[CRASH_NAME_SIZE];
    char image[CRASH_IMAGE_SIZE];

    put_printable(name, sizeof name, cause->name[0] != '\0' ? cause->name : "unknown");
    put_printable(image, sizeof image, cause->image);
    text->length = 0u;
    ADD(text, "crux crash record 1\nreason=%" PRIu32, cause->reason);
    if (pc != 0u) {
        ADD(text, " pc=0x%08" PRIx32, pc);
    } else {
        ADD(text, " pc=none");
    }
    if (cause->registers_valid) {
        ADD(text, " lr=0x%08" PRIx32, cause->registers[CRASH_REG_LR]);
    }
    if (pc == 0u) {
        ADD(text, " thread=%s", name);
    }
    ADD(text, "\nimage=%s\n", image);
    text->place = text->length;
    ADD(text, "sequence=%" PRIu32 " uptime_ms=%" PRIu32, cause->sequence, cause->uptime_ms);
    if (report->dump_valid) {
        ADD(text, " dump=%zu full=%zu crc32=0x%08" PRIx32 "\n", report->dump_stored,
            report->dump_full, report->dump_checksum);
    } else {
        ADD(text, " dump=none\n");
    }
    text->crash = text->length;
    if (cause->registers_valid) {
        ADD(text, "thread=%s exception=%" PRIu32 "\n", name,
            cause->registers[CRASH_REG_XPSR] & 0x1ffu);
    } else {
        ADD(text, "thread=%s registers=none\n", name);
    }
    if (report->status_valid) {
        ADD(text,
            "cfsr=0x%08" PRIx32 " hfsr=0x%08" PRIx32 " mmfar=0x%08" PRIx32 " bfar=0x%08" PRIx32
            "\n",
            report->status.cfsr, report->status.hfsr, report->status.mmfar, report->status.bfar);
    }
    ADD(text, "end\n");
}
