/* SPDX-License-Identifier: Apache-2.0 */
/* Private to the file log: the last lines in memory that a reset keeps, such as retained RAM, so
 * that the next start can put into the files what no file holds yet. Portable, so that it is tested
 * on the Host against a memory that the test cuts off at any byte.
 *
 * The ring has the lines in their order, each with a sequence number and a checksum. When it is
 * full, the oldest line goes. Its head has two copies that are written in turn, and a line counts
 * only once a head names it. Lines that go are taken out of the head before their bytes are used
 * again. So whatever byte a reset stops at, one head is whole and the lines that it names are too.
 *
 * It holds no lock and never waits: the caller holds one lock around each call. The kept lines
 * (crux_log_file_kept_t) are a copy in normal memory and need no lock. */
#ifndef CRUX_LOG_FILE_RING_H
#define CRUX_LOG_FILE_RING_H

#include "logging_console_queue.h"

#include <crux/log_file.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The longest source that is kept. A longer one is cut. */
#define CRUX_LOG_FILE_RING_SOURCE_MAX 64u
/* The smallest memory: the ring's own fields and three of the longest lines. */
#define CRUX_LOG_FILE_RING_MIN 2048u

/* The memory. A write returns only when its bytes are where the reset leaves them, so behind a data
 * cache. Both return false for a failure, and nothing in that memory is relied on after it until an
 * erase has succeeded. */
typedef struct {
    size_t size;
    bool (*read)(size_t offset, void *data, size_t length);
    bool (*write)(size_t offset, const void *data, size_t length);
} crux_log_file_memory_t;

typedef struct {
    const crux_log_file_memory_t *memory; /* Also of a ring that is not usable, for the erase. */
    bool usable;                          /* False: nothing is kept. */
    size_t capacity;                      /* Bytes for lines. */
    /* The head as last written. */
    uint32_t turn;
    uint32_t first;     /* Where the oldest line is. */
    uint32_t used;      /* Bytes of lines. */
    uint32_t next_seq;  /* Of the next line. Never 0. */
    uint32_t saved_seq; /* The last line that a file holds. */
} crux_log_file_ring_t;

/* The lines of earlier starts, as a copy. */
typedef struct {
    const uint8_t *bytes;
    size_t used;
    size_t at;
    uint32_t next_seq; /* Of the first line that is not taken. */
} crux_log_file_kept_t;

typedef struct {
    crux_log_record_t record; /* seq is set. dropped: this many lines are missing here, and nothing
                                 else is set. */
    bool wall_set;
    int64_t wall_ms; /* The wall time of the line, when the clock was set. */
    bool reset;      /* No line: a start ended here, and the text is what it said about itself. */
    const char *text;
    size_t length;
} crux_log_file_kept_line_t;

/* Reads the memory and gives the lines that no file holds, in copy, which must have the size of the
 * memory. If there are any, the ring gets one more entry, which ends the start that logged them.
 * A memory that holds no ring of this layout is started over. False, and nothing is kept, when it
 * is too small or fails. */
bool crux_log_file_ring_open(crux_log_file_ring_t *ring, const crux_log_file_memory_t *memory,
                             void *copy, crux_log_file_kept_t *kept);
/* Keeps a line and returns its sequence number, or 0 when it is not kept. wall_ms is NULL while the
 * clock is not set. */
uint32_t crux_log_file_ring_put(crux_log_file_ring_t *ring, const crux_log_record_t *record,
                                const int64_t *wall_ms, const char *text, size_t length);
/* What this start says about itself, for the start after it. A control byte is kept as '?'. */
void crux_log_file_ring_describe(crux_log_file_ring_t *ring, const char *start_text);
/* The files hold every line up to this one. Nothing for 0 and for an older one than before. */
void crux_log_file_ring_saved(crux_log_file_ring_t *ring, uint32_t seq);
/* Overwrites the memory, also after a failure and after an open that failed. The ring is then empty
 * and can be used on. False when a write fails: earlier lines can still be there. */
bool crux_log_file_ring_erase(crux_log_file_ring_t *ring);

/* The next kept line. False at the end. Its text and source are in the copy. They can be those of
 * another image: they have the lengths of this one, or the line counts as missing, but can hold
 * any byte. */
bool crux_log_file_kept_next(crux_log_file_kept_t *kept, crux_log_file_kept_line_t *line);
bool crux_log_file_kept_waits(const crux_log_file_kept_t *kept);

/* Makes each control byte a '?', because the files refuse a line with a line end in it. */
void crux_log_file_printable(char *text, size_t length);

#endif
