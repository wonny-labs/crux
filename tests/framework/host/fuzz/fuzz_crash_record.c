/* SPDX-License-Identifier: Apache-2.0 */

/*
 * Fuzz target of the crash record (crash_record.h). The area keeps its bytes over a reset and can
 * hold anything after a power cycle, so the start must read any content. The input is laid out as:
 *
 *   byte 0          bit 0: write the layout word, the marks, the lengths of the two fixed parts and
 *                   the correct checksums first, so that the fields behind them are reached
 *   bytes 1 to 44   bytes 0 to 43 of the area, the heads
 *   from byte 45    the area from the cause on (missing bytes read as zero)
 *
 * Properties checked, each with abort() on failure: a dump that reads lies in the area and is not
 * longer than the whole dump; the texts end; a line for the log ends, holds no control byte, and
 * exists only with a cause; the text for the file ends with its last line and has no other control
 * byte than its line ends; an erased area holds no record.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "crash_record.h"
#include "fuzz_target.h"
#include "record_bytes.h"

#define AREA CRASH_AREA_MIN
#define HEADS 44u
#define FLAG_FIX_CHECKSUMS 0x01u

static uint8_t area[AREA];

static void require(bool condition)
{
    if (!condition) {
        abort();
    }
}

static bool memory_read(size_t offset, uint8_t *bytes, size_t size)
{
    require(offset <= AREA && size <= AREA - offset);
    memcpy(bytes, &area[offset], size);
    return true;
}

static bool memory_write(size_t offset, const uint8_t *bytes, size_t size)
{
    require(offset <= AREA && size <= AREA - offset);
    memcpy(&area[offset], bytes, size);
    return true;
}

typedef struct {
    size_t head;
    uint32_t mark;
    size_t at;
    uint32_t size;
} part_t;

static void fix_part(part_t part)
{
    put32(&area[part.head], part.mark);
    put32(&area[part.head + 4u], part.size);
    put32(&area[part.head + 8u], crc32_end(crc32_add(CRC32_START, &area[part.at], part.size)));
}

static void fix_checksums(void)
{
    const uint32_t stored = get32(&area[32]);

    put32(area, CRASH_LAYOUT);
    fix_part((part_t){4u, 0x53554143u, CRASH_CAUSE_AT, CRASH_CAUSE_SIZE});
    fix_part((part_t){16u, 0x54415453u, CRASH_STATUS_AT, CRASH_STATUS_SIZE});
    put32(&area[28], 0x504d5544u);
    if (stored <= AREA - CRASH_DUMP_AT) {
        const uint32_t crc = crc32_add(CRC32_START, &area[40], 4u);

        put32(&area[36], crc32_end(crc32_add(crc, &area[CRASH_DUMP_AT], stored)));
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static const crash_memory_t memory = {AREA, memory_read, memory_write};
    crash_report_t report;
    char text[256];

    memset(area, 0, sizeof area);
    for (size_t index = 1; index < size; index++) {
        const size_t at = index <= HEADS ? index - 1u : index - 1u - HEADS + CRASH_CAUSE_AT;

        if (at < AREA) {
            area[at] = data[index];
        }
    }
    if (size > 0u && (data[0] & FLAG_FIX_CHECKSUMS) != 0u) {
        fix_checksums();
    }
    crux_framework_crash_read(&memory, &report);
    if (size > 0u && (data[0] & FLAG_FIX_CHECKSUMS) != 0u) {
        require(report.cause_valid && report.status_valid);
    }
    require(!report.dump_valid ||
            (report.dump_stored <= AREA - CRASH_DUMP_AT && report.dump_stored <= report.dump_full));
    require(memchr(report.cause.name, '\0', sizeof report.cause.name) != NULL);
    require(memchr(report.cause.image, '\0', sizeof report.cause.image) != NULL);
    for (unsigned line = 0; line < CRASH_LINES; line++) {
        if (crux_framework_crash_line(&report, line, text, sizeof text)) {
            require(report.cause_valid && memchr(text, '\0', sizeof text) != NULL);
            for (const char *at = text; *at != '\0'; at++) {
                require(*at >= ' ' && *at <= '~');
            }
        }
    }
    if (report.cause_valid) {
        crash_text_t file;

        crux_framework_crash_text(&report, &file);
        require(file.place < file.crash && file.crash < file.length &&
                file.length == strlen(file.text) &&
                strcmp(&file.text[file.length - 5u], "\nend\n") == 0);
        for (const char *at = file.text; *at != '\0'; at++) {
            require((*at >= ' ' && *at <= '~') || *at == '\n');
        }
    }
    require(crux_framework_crash_erase(&memory));
    crux_framework_crash_read(&memory, &report);
    require(!report.cause_valid && !report.status_valid && !report.dump_valid);
    return 0;
}
