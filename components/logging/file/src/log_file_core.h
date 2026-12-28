/* SPDX-License-Identifier: Apache-2.0 */
/* Private to the file log: when to write, what a line says and what happens after a failure.
 * Portable, so that it is tested on the Host with a clock that the test sets.
 *
 * Two objects. The inbox is the queue with what decides when to write; the logging thread puts and
 * the writing thread takes, each under one lock of the caller's. The core belongs to the writing
 * thread, or to whoever holds the caller's lock for it, and it makes the File calls.
 *
 * The writing thread waits until crux_log_file_core_due(), then calls crux_log_file_inbox_begin()
 * and crux_log_file_core_pass(). A pass opens the newest file, appends what was in the queue when
 * it began, syncs once and closes. It leaves no file open, so that a reader can open them all.
 *
 * A message leaves the queue only when no earlier one is left to write. After a failure the line
 * that failed is kept and written first by the next pass, and the queue behind it fills up and
 * drops what is new. Lines that were written and then lost by a failed sync are counted.
 *
 * The lines that a reset kept (log_file_ring.h) go before everything else, and the first pass
 * starts at once for them, so that a device that resets again soon still leaves them in a file.
 * After the lines of each earlier start stands a line that says so. */
#ifndef CRUX_LOG_FILE_CORE_H
#define CRUX_LOG_FILE_CORE_H

#include "line_files.h"
#include "log_file_ring.h"
#include "logging_console_queue.h"

#include <crux/log_file.h>
#include <crux/time_calendar.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A pass starts this long after the first waiting message, */
#define CRUX_LOG_FILE_DELAY_MS 30000u
/* or at once for an error or a half-full queue, but this long after the last pass at least, which
 * bounds the writes to the storage in a flood. */
#define CRUX_LOG_FILE_GAP_MS 10000u
/* After a failure that is not only "not now", the next pass waits this long. */
#define CRUX_LOG_FILE_RETRY_MS 60000u

/* "up=<20 digits> wall=YYYY-MM-DDThh:mm:ss.sssZ inf <source>: " with a source of at most 64
 * characters. */
#define CRUX_LOG_FILE_SOURCE_MAX 64u
#define CRUX_LOG_FILE_PREFIX_MAX 128u
/* The start of the start line's text. */
#define CRUX_LOG_FILE_START "start: "
#define CRUX_LOG_FILE_LINE_MAX (CRUX_LOG_FILE_PREFIX_MAX + CRUX_LOG_QUEUE_ENTRY_MAX)

typedef struct {
    crux_log_queue_t queue;
    uint64_t first_ms; /* When the oldest message that no pass has seen came. */
    size_t budget;     /* What the running pass may still take, in bytes of the queue. */
    uint32_t dropped;  /* Since the start, saturating. */
    bool count_due;    /* The running pass may take a count that stands alone, once. */
    bool urgent;       /* An error, or a half-full queue. */
} crux_log_file_inbox_t;

/* False when the storage is missing or smaller than CRUX_LOG_QUEUE_MIN. */
bool crux_log_file_inbox_init(crux_log_file_inbox_t *inbox, void *storage, size_t capacity);
/* Both return true when the writing thread must look at crux_log_file_core_due() again. */
bool crux_log_file_inbox_put(crux_log_file_inbox_t *inbox, const crux_log_record_t *record,
                             const char *text, size_t length);
bool crux_log_file_inbox_add_dropped(crux_log_file_inbox_t *inbox, uint32_t count, uint64_t now_ms);
/* A pass takes what is in the queue now and no more, so that it ends in a flood too. */
void crux_log_file_inbox_begin(crux_log_file_inbox_t *inbox, uint64_t now_ms);
bool crux_log_file_inbox_take(crux_log_file_inbox_t *inbox, crux_log_record_t *record, char *text,
                              size_t capacity, size_t *length);

/* When a message was logged, from the 32-bit counter that stamped it. It holds when the message is
 * younger than one turn of the counter. */
uint64_t crux_log_file_up_ms(uint64_t now_ms, uint32_t now_ticks, uint32_t message_ticks,
                             uint32_t ticks_per_second);

typedef struct {
    uint64_t (*up_ms)(void);
    /* Milliseconds since 1970 in UTC. False while the clock is not set. */
    bool (*wall_ms)(int64_t *wall_ms);
    /* crux_realtime_to_utc(), or NULL in an image without Crux Time. wall_ms() is always false
     * there, and a line that an image with it kept is written without its wall time. */
    crux_status_t (*to_utc)(crux_realtime_t time, crux_datetime_t *utc);
    /* crux_log_file_inbox_take() under the caller's lock. */
    bool (*take)(crux_log_record_t *record, char *text, size_t capacity, size_t *length);
    /* True for good after a panic. The File operation that is running, such as a line with the
     * change to a new file that it needs, is finished. No other line, sync or close begins. The
     * state is OFF after that. */
    bool (*halted)(void);
    /* The files hold every line up to this number (crux_log_file_ring_saved()), or NULL when no
     * lines are kept. Called between two File calls. */
    void (*saved)(uint32_t seq);
} crux_log_file_ports_t;

/* What a line holds, so that a lost line can be counted or written again. */
typedef struct {
    uint32_t messages;
    uint32_t dropped; /* The sum of the drop lines, and the lines of earlier starts. */
    uint32_t seq;     /* The last line of the ring, or 0. */
    bool kept;        /* Of an earlier start: it goes before the start line. */
    bool start;
    bool clock;
} crux_log_file_content_t;

typedef struct {
    const crux_log_file_ports_t *ports;
    crux_log_file_kept_t *kept; /* The lines of earlier starts, or NULL. The caller sets it before
                                   the first start. */
    crux_file_lines_t files;
    crux_log_file_state_t state;
    crux_file_result_t error;
    uint32_t written;
    uint32_t lost;                    /* Messages lost after they left the queue, saturating. */
    uint32_t lost_unreported;         /* Not yet in a drop line. */
    uint32_t files_lost;              /* files.lost as last seen. */
    crux_log_file_content_t unsynced; /* What the open file holds that no sync has covered. */
    uint64_t start_ms;
    uint64_t last_ms; /* When the last pass ended. */
    uint32_t wait_ms; /* The least time from there to the next pass. */
    bool start_due;   /* The first line of this start is not written. It goes before any other. */
    bool clock_due;   /* A line was written without the wall time. */
    bool line_held;   /* The line below is not written. */
    bool kept_due;    /* Kept lines may be left. */
    uint32_t kept_lines; /* Of the earlier start that they are from, so far. */
    crux_log_file_content_t line_content;
    size_t line_start;
    size_t line_length;
    size_t start_length; /* Of the start line's text, which is at CRUX_LOG_FILE_PREFIX_MAX. */
    size_t start_prefix; /* Of what is in front of it, 0 until the first attempt to write it. */
    /* A buffer of its own, because the line below can hold a message of an earlier start. */
    char start_line[CRUX_LOG_FILE_PREFIX_MAX + sizeof(CRUX_LOG_FILE_START) +
                    CRUX_LOG_FILE_START_TEXT_MAX];
    char line[CRUX_LOG_FILE_LINE_MAX];
} crux_log_file_core_t;

/* Zero the core before the first call. start_text is checked by the caller. */
void crux_log_file_core_start(crux_log_file_core_t *core, const crux_log_file_ports_t *ports,
                              const crux_file_lines_config_t *config, crux_file_root_t root,
                              const char *start_text);
void crux_log_file_core_stop(crux_log_file_core_t *core);

/* Forgets the lines of earlier starts that are not written yet. Only while it is stopped. */
void crux_log_file_core_forget_kept(crux_log_file_core_t *core);
/* When the next pass starts, or UINT64_MAX when there is nothing to write. */
uint64_t crux_log_file_core_due(const crux_log_file_core_t *core,
                                const crux_log_file_inbox_t *inbox);
void crux_log_file_core_pass(crux_log_file_core_t *core);

#endif
