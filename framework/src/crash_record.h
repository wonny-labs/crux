/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRASH_RECORD_H
#define CRASH_RECORD_H

/*
 * The crash record: what a fatal error leaves in RAM that a reset keeps, and how the next start
 * reads it (specification section 5.1). Plain C with ISO C includes only, so the host tests cut
 * every write at every byte (tests/framework/host/test_crash_record.c). The memory comes in as
 * calls; the adapter zone gives them over Zephyr's retained memory driver
 * (framework/ports/zephyr/crash_zephyr.c).
 *
 * Layout, little-endian. scripts/crash_dump.py reads the same layout.
 *
 *   0    layout word, CRASH_LAYOUT
 *   4    head of the cause
 *   16   head of the fault status
 *   28   head of the dump
 *   40   the bytes that the dump would have with enough room
 *   44   the starts that began to store the record in a file (crash_store.h): the count, its
 *        complement and "AT"
 *   64   the cause, CRASH_CAUSE_SIZE bytes
 *   448  the fault status, CRASH_STATUS_SIZE bytes
 *   512  the dump, in the format of Zephyr's core dump, to the end of the area
 *
 * A head is a mark, the length of the part and its CRC-32 (IEEE 802.3), four bytes each. The
 * checksum of the dump covers the word at 40 and then the dump. A new record first clears the three
 * marks. The mark of a part is written after its data, its length and its checksum, so a reset at
 * any point leaves a part that is whole or that does not read.
 *
 * Only whole parts read. The parts are apart because each one is of use alone: with a damaged stack
 * the dump can fail after the cause is stored.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "boot_record.h"

#define CRASH_LAYOUT 0x31445243u /* the bytes "CRD1" */
#define CRASH_ATTEMPTS_AT 44u
#define CRASH_CAUSE_AT 64u
#define CRASH_STATUS_AT 448u
#define CRASH_DUMP_AT 512u
#define CRASH_CAUSE_SIZE 276u
#define CRASH_STATUS_SIZE 16u
/* The smallest area: room for the parts and one block of a dump. */
#define CRASH_AREA_MIN 1024u
/* Bytes of a thread name and of an image identity, the terminator included. */
#define CRASH_NAME_SIZE 32u
#define CRASH_IMAGE_SIZE 160u

/* The registers, in the order of Zephyr's core dump of a Cortex-M. */
enum {
    CRASH_REG_R0,
    CRASH_REG_R1,
    CRASH_REG_R2,
    CRASH_REG_R3,
    CRASH_REG_R12,
    CRASH_REG_LR,
    CRASH_REG_PC,
    CRASH_REG_XPSR,
    CRASH_REG_SP,
    CRASH_REG_R4,
    CRASH_REG_R11 = CRASH_REG_R4 + 7,
    CRASH_REG_COUNT,
};

typedef struct {
    size_t size; /* bytes of the area */
    /* Neither call waits. A write is in the RAM, and not only in a cache, when it returns. */
    bool (*read)(size_t offset, uint8_t *bytes, size_t size);
    bool (*write)(size_t offset, const uint8_t *bytes, size_t size);
} crash_memory_t;

typedef struct {
    uint32_t reason;    /* Zephyr's fatal error reason */
    uint32_t uptime_ms; /* uptime at the fault */
    uint32_t sequence;  /* the number of the fault record that this belongs to (boot_record.h) */
    bool registers_valid;
    uint32_t registers[CRASH_REG_COUNT];
    char name[CRASH_NAME_SIZE];   /* the thread; empty when it could not be read */
    char image[CRASH_IMAGE_SIZE]; /* the identity of the image that failed, as text */
} crash_cause_t;

/* The fault status registers of a Cortex-M, as Zephyr read them at the start of the fault. */
typedef struct {
    uint32_t cfsr;
    uint32_t hfsr;
    uint32_t mmfar;
    uint32_t bfar;
} crash_status_t;

/* A record that is being written. The caller keeps it between the calls. */
typedef struct {
    const crash_memory_t *memory;
    bool open;     /* the dump takes bytes */
    size_t stored; /* bytes of the dump in the area */
    size_t full;   /* bytes of the dump, with those that had no room */
} crash_writer_t;

/* Start a new record: the marks of the old one go first. False when the area is too small or a
 * write fails; the other calls then do nothing. */
bool crux_framework_crash_begin(crash_writer_t *writer, const crash_memory_t *memory);

/* Store the cause. A text that is too long is cut. */
void crux_framework_crash_put_cause(crash_writer_t *writer, const crash_cause_t *cause);

/* Append bytes to the dump. What has no room is counted and dropped, and nothing after it is
 * stored, so that the stored bytes are the start of the dump without a gap. */
void crux_framework_crash_put_dump(crash_writer_t *writer, const uint8_t *bytes, size_t size);

/* The dump is complete: seal it. */
void crux_framework_crash_end_dump(crash_writer_t *writer);

void crux_framework_crash_put_status(crash_writer_t *writer, const crash_status_t *status);

/* What the area holds. */
typedef struct {
    bool cause_valid;
    crash_cause_t cause;
    bool status_valid;
    crash_status_t status;
    bool dump_valid;
    size_t dump_stored;
    size_t dump_full; /* larger than dump_stored when the dump was cut */
    uint32_t dump_checksum;
} crash_report_t;

/* Read the area. Any content is accepted; a part that is damaged or not finished is not valid. */
void crux_framework_crash_read(const crash_memory_t *memory, crash_report_t *report);

/* Whether the report belongs to the fault record: a fatal error with the same number, reason and
 * uptime. An older record of the area does not. */
bool crux_framework_crash_matches(const crash_report_t *report, const boot_fault_t *fault);

/* Overwrite the whole area with zeros. False when a write fails. */
bool crux_framework_crash_erase(const crash_memory_t *memory);

/* The same for the dump alone: the cause and the fault status stay. */
bool crux_framework_crash_drop_dump(const crash_memory_t *memory);

/* The starts that began to store the record in a file and did not end it, at most 255. A new record
 * keeps the count, because a crash while storing writes one. Any other content counts as 0. The set
 * reads the count back and is false when the area does not hold it. */
unsigned crux_framework_crash_attempts(const crash_memory_t *memory);
bool crux_framework_crash_set_attempts(const crash_memory_t *memory, unsigned attempts);

/* The lines that the log of the next start shows. */
#define CRASH_LINES 4u

/*
 * Line number line, below CRASH_LINES, of the report as text for the log. False for a line that the
 * report has no content for. The lines hold no general register, because one can hold a secret and
 * more users may read the log than the dump.
 */
bool crux_framework_crash_line(const crash_report_t *report, unsigned line, char *text,
                               size_t size);

/*
 * The text that stands beside the record in a file, a line for each of these:
 *
 *   crux crash record 1
 *   reason=25 pc=0x00009b3a lr=0x...  or pc=none and the thread, without an address
 *   image=...
 *   sequence=1 uptime_ms=6023 dump=379 full=379 crc32=0x...
 *   thread=... exception=0            or registers=none
 *   cfsr=0x... hfsr=0x... mmfar=0x... bfar=0x...   when the fault status is valid
 *   end
 *
 * The bytes before place are the same for each crash of one image at one place, and the bytes
 * before crash for one crash only. The link register, valid with the registers, is part of the
 * place: a damaged stack canary always fails in Zephyr's __stack_chk_fail(), and only its caller
 * tells which function it was. A failed assertion has zassert_fail() there and not its caller, so
 * all of them are one place. The text holds no general register, as the lines above.
 */
#define CRASH_TEXT_SIZE 512u
typedef struct {
    size_t length; /* without the terminator */
    size_t place;
    size_t crash;
    char text[CRASH_TEXT_SIZE];
} crash_text_t;

/* The report has a cause. */
void crux_framework_crash_text(const crash_report_t *report, crash_text_t *text);

#endif
