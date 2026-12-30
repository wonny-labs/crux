/* SPDX-License-Identifier: Apache-2.0 */
/* Private to Logging: the bounded queue between a Logging backend and the thread that writes the
 * text out. It has three users: a console that shares its UART with Logging
 * (CONFIG_CRUX_LOGGING_CONSOLE_BACKEND, which CONFIG_CRUX_CLI_CONSOLE_UART_SHARED selects), the
 * file log (CONFIG_CRUX_LOG_FILE) and the remote syslog output (CONFIG_CRUX_SYSLOG). Each has a
 * queue of its own.
 *
 * A Logging backend formats each message into a stage and puts it in the queue; the other thread
 * takes entries out and writes them. Portable, so that it is tested on the Host. It holds no lock
 * of its own: the caller holds one lock around each queue call, and uses the stage for one message
 * at a time. It never waits and never allocates.
 *
 * The console's queue holds text (crux_log_queue_put and _get). The others hold records: the
 * text of one line with its time, level and source (crux_log_queue_put_record and _get_record).
 * One queue holds one of the two kinds.
 *
 * Drop policy: drop new. An entry that does not fit is dropped and counted, and nothing already
 * queued is touched. The count becomes one line, "--- N log messages dropped ---", in the queue's
 * order: it is put ahead of the next entry that fits, or handed to the reader when the queue is
 * empty, so that it stands where the gap is.
 */
#ifndef CRUX_LOGGING_CONSOLE_QUEUE_H
#define CRUX_LOGGING_CONSOLE_QUEUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The longest entry, line ends included: one formatted message, or the drop line. A message that is
 * longer is cut and ends with "...". The console's buffer for one entry has this size. */
#define CRUX_LOG_QUEUE_ENTRY_MAX 512u
/* The smallest queue: room for the drop line and a longest entry, each with its header. */
#define CRUX_LOG_QUEUE_MIN 1024u

typedef struct {
    char bytes[CRUX_LOG_QUEUE_ENTRY_MAX];
    size_t length;
    bool truncated;
    bool started;
} crux_log_stage_t;

typedef struct {
    uint8_t *storage;
    size_t capacity;
    size_t head;      /* The first byte of the oldest entry. */
    size_t used;      /* Bytes in use, headers included. */
    uint32_t dropped; /* Entries dropped since the last drop line, saturating. */
} crux_log_queue_t;

/* Starts a message. */
void crux_log_stage_begin(crux_log_stage_t *stage);
/* Adds formatted text. A CR is left out, because the console sends its own line ends; any other
 * control byte but LF and TAB becomes '?', so that a message cannot carry a terminal sequence onto
 * the console. Text past the limit is dropped, and the message is marked as cut. */
void crux_log_stage_append(crux_log_stage_t *stage, const void *data, size_t length);
/* Ends the message with a LF, or with "...\n" when it was cut. Returns its length, or 0 when
 * nothing was added since the begin. */
size_t crux_log_stage_finish(crux_log_stage_t *stage);

/* Ends the message as one line of a file, in place of crux_log_stage_finish(): line ends at its end
 * are dropped, and a LF or TAB inside becomes a space, so that a message cannot make a second line.
 * A message that was cut ends with "...". Returns the length, which is 0 for a message with no
 * text. */
size_t crux_log_stage_finish_line(crux_log_stage_t *stage);

/* False when the storage is missing or smaller than CRUX_LOG_QUEUE_MIN. */
bool crux_log_queue_init(crux_log_queue_t *queue, void *storage, size_t capacity);
/* Puts one entry of 1 to CRUX_LOG_QUEUE_ENTRY_MAX bytes, whole or not at all. False means dropped
 * and counted. A session_only entry is only for a reader with a session. */
bool crux_log_queue_put(crux_log_queue_t *queue, const char *text, size_t length,
                        bool session_only);
/* Counts entries that were lost before they reached the queue. */
void crux_log_queue_add_dropped(crux_log_queue_t *queue, uint32_t count);
/* Copies the oldest entry into text, or the drop line when only a count is left, and returns its
 * length; 0 when there is nothing. With a capacity below CRUX_LOG_QUEUE_ENTRY_MAX it takes nothing.
 * Without in_session, it discards the session_only entries that it meets, and does not count them.
 */
size_t crux_log_queue_get(crux_log_queue_t *queue, char *text, size_t capacity, bool in_session);

/* What the file log and the syslog output keep with a text. */
typedef struct {
    uint64_t up_ms;     /* When the message was logged, in milliseconds since the start. */
    const char *source; /* A string that stays, because only the pointer is queued. */
    uint8_t level;
    uint32_t seq;     /* The number of the line in the ring that a reset keeps, or 0. */
    uint32_t dropped; /* Not 0: no message, but this many dropped here. The rest is not set. */
} crux_log_record_t;

/* As crux_log_queue_put(), for a record with a text of 0 to CRUX_LOG_QUEUE_ENTRY_MAX bytes. Its
 * member dropped is not read: the queue counts. */
bool crux_log_queue_put_record(crux_log_queue_t *queue, const crux_log_record_t *record,
                               const char *text, size_t length);
/* Takes the oldest record and its text, or a count of dropped messages where they are missing.
 * False when there is nothing, or when the capacity is below CRUX_LOG_QUEUE_ENTRY_MAX. */
bool crux_log_queue_get_record(crux_log_queue_t *queue, crux_log_record_t *record, char *text,
                               size_t capacity, size_t *length);

/* When a message was logged, from the 32-bit counter that stamped it. It holds when the message is
 * younger than one turn of the counter. */
uint64_t crux_log_record_up_ms(uint64_t now_ms, uint32_t now_ticks, uint32_t message_ticks,
                               uint32_t ticks_per_second);

#endif
