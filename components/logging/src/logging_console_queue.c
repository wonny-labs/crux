/* SPDX-License-Identifier: Apache-2.0 */
#include "logging_console_queue.h"

#include <string.h>

/* Each text entry is a two-byte length, least significant byte first, and its text. The top bit of
 * the length marks a session_only entry. */
#define ENTRY_HEADER 2u
#define ENTRY_SESSION_ONLY 0x8000u
/* Each record is this header and its text. A header without a source is a count of dropped
 * messages, in up_ms, and has no text. */
typedef struct {
    uint64_t up_ms;
    const char *source;
    uint32_t seq;
    uint16_t length;
    uint8_t level;
} record_header_t;
#define CUT_MARK "...\n"
#define CUT_MARK_LENGTH 4u
/* "--- 4294967295 log messages dropped ---\n" and a spare byte. */
#define DROP_LINE_MAX 48u

_Static_assert(CRUX_LOG_QUEUE_ENTRY_MAX < ENTRY_SESSION_ONLY,
               "an entry's length must fit its header beside the mark");
_Static_assert(CRUX_LOG_QUEUE_MIN >= 2u * ENTRY_HEADER + DROP_LINE_MAX + CRUX_LOG_QUEUE_ENTRY_MAX,
               "the smallest queue must hold the drop line and a longest entry");
_Static_assert(CRUX_LOG_QUEUE_MIN >= 2u * sizeof(record_header_t) + CRUX_LOG_QUEUE_ENTRY_MAX,
               "the smallest queue must hold a count and a longest record");

void crux_log_stage_begin(crux_log_stage_t *stage)
{
    stage->length = 0;
    stage->truncated = false;
    stage->started = false;
}

void crux_log_stage_append(crux_log_stage_t *stage, const void *data, size_t length)
{
    const unsigned char *bytes = data;
    for (size_t index = 0; index < length; ++index) {
        unsigned char byte = bytes[index];
        stage->started = true;
        if (byte == '\r') {
            continue;
        }
        if ((byte < 0x20u && byte != '\n' && byte != '\t') || byte == 0x7Fu) {
            byte = '?';
        }
        /* The last bytes are kept for the line end or the cut mark. */
        if (stage->length >= CRUX_LOG_QUEUE_ENTRY_MAX - CUT_MARK_LENGTH) {
            stage->truncated = true;
            return;
        }
        stage->bytes[stage->length] = (char)byte;
        stage->length += 1;
    }
}

size_t crux_log_stage_finish(crux_log_stage_t *stage)
{
    if (!stage->started) {
        return 0;
    }
    if (stage->truncated) {
        memcpy(&stage->bytes[stage->length], CUT_MARK, CUT_MARK_LENGTH);
        stage->length += CUT_MARK_LENGTH;
    } else if (stage->length == 0 || stage->bytes[stage->length - 1u] != '\n') {
        stage->bytes[stage->length] = '\n';
        stage->length += 1;
    }
    return stage->length;
}

size_t crux_log_stage_finish_line(crux_log_stage_t *stage)
{
    while (!stage->truncated && stage->length > 0 && stage->bytes[stage->length - 1u] == '\n') {
        stage->length -= 1;
    }
    for (size_t index = 0; index < stage->length; ++index) {
        if (stage->bytes[index] == '\n' || stage->bytes[index] == '\t') {
            stage->bytes[index] = ' ';
        }
    }
    if (stage->truncated) {
        memcpy(&stage->bytes[stage->length], CUT_MARK, CUT_MARK_LENGTH - 1u);
        stage->length += CUT_MARK_LENGTH - 1u;
    }
    return stage->length;
}

bool crux_log_queue_init(crux_log_queue_t *queue, void *storage, size_t capacity)
{
    if (queue == NULL || storage == NULL || capacity < CRUX_LOG_QUEUE_MIN) {
        return false;
    }
    queue->storage = storage;
    queue->capacity = capacity;
    queue->head = 0;
    queue->used = 0;
    queue->dropped = 0;
    return true;
}

static size_t free_bytes(const crux_log_queue_t *queue)
{
    return queue->capacity - queue->used;
}

static void ring_write(crux_log_queue_t *queue, const void *data, size_t length)
{
    size_t tail = (queue->head + queue->used) % queue->capacity;
    size_t first = queue->capacity - tail < length ? queue->capacity - tail : length;
    memcpy(&queue->storage[tail], data, first);
    memcpy(queue->storage, (const uint8_t *)data + first, length - first);
    queue->used += length;
}

static void skip(crux_log_queue_t *queue, size_t length)
{
    queue->head = (queue->head + length) % queue->capacity;
    queue->used -= length;
}

static void ring_read(crux_log_queue_t *queue, void *data, size_t length)
{
    size_t first = queue->capacity - queue->head < length ? queue->capacity - queue->head : length;
    memcpy(data, &queue->storage[queue->head], first);
    memcpy((uint8_t *)data + first, queue->storage, length - first);
    skip(queue, length);
}

static void write_entry(crux_log_queue_t *queue, const char *text, size_t length, bool session_only)
{
    size_t marked = length | (session_only ? ENTRY_SESSION_ONLY : 0u);
    const uint8_t header[ENTRY_HEADER] = {(uint8_t)(marked & 0xFFu), (uint8_t)(marked >> 8u)};
    ring_write(queue, header, sizeof(header));
    ring_write(queue, text, length);
}

static size_t format_drop_line(char *text, uint32_t count)
{
    static const char start[] = "--- ";
    static const char end[] = " log messages dropped ---\n";
    char reversed[10];
    size_t digits = 0;
    do {
        reversed[digits] = (char)('0' + (count % 10u));
        count /= 10u;
        digits += 1;
    } while (count != 0);
    size_t length = sizeof(start) - 1u;
    memcpy(text, start, length);
    while (digits > 0) {
        digits -= 1;
        text[length] = reversed[digits];
        length += 1;
    }
    memcpy(&text[length], end, sizeof(end) - 1u);
    return length + sizeof(end) - 1u;
}

void crux_log_queue_add_dropped(crux_log_queue_t *queue, uint32_t count)
{
    queue->dropped = count > UINT32_MAX - queue->dropped ? UINT32_MAX : queue->dropped + count;
}

bool crux_log_queue_put(crux_log_queue_t *queue, const char *text, size_t length, bool session_only)
{
    if (length == 0 || length > CRUX_LOG_QUEUE_ENTRY_MAX) {
        crux_log_queue_add_dropped(queue, 1u);
        return false;
    }
    size_t needed = ENTRY_HEADER + length;
    char drop_line[DROP_LINE_MAX];
    size_t drop_length = 0;
    if (queue->dropped > 0) {
        drop_length = format_drop_line(drop_line, queue->dropped);
        needed += ENTRY_HEADER + drop_length;
    }
    if (free_bytes(queue) < needed) {
        crux_log_queue_add_dropped(queue, 1u);
        return false;
    }
    if (drop_length > 0) {
        write_entry(queue, drop_line, drop_length, false);
        queue->dropped = 0;
    }
    write_entry(queue, text, length, session_only);
    return true;
}

size_t crux_log_queue_get(crux_log_queue_t *queue, char *text, size_t capacity, bool in_session)
{
    if (capacity < CRUX_LOG_QUEUE_ENTRY_MAX) {
        return 0;
    }
    while (queue->used >= ENTRY_HEADER) {
        uint8_t header[ENTRY_HEADER];
        ring_read(queue, header, sizeof(header));
        size_t marked = (size_t)header[0] | ((size_t)header[1] << 8u);
        size_t length = marked & ~(size_t)ENTRY_SESSION_ONLY;
        if (length == marked || in_session) {
            ring_read(queue, text, length);
            return length;
        }
        skip(queue, length);
    }
    if (queue->dropped > 0) {
        size_t length = format_drop_line(text, queue->dropped);
        queue->dropped = 0;
        return length;
    }
    return 0;
}

bool crux_log_queue_put_record(crux_log_queue_t *queue, const crux_log_record_t *record,
                               const char *text, size_t length)
{
    record_header_t header;
    size_t needed = sizeof(header) + length;
    if (queue->dropped > 0) {
        needed += sizeof(header);
    }
    if (record->source == NULL || length > CRUX_LOG_QUEUE_ENTRY_MAX || free_bytes(queue) < needed) {
        crux_log_queue_add_dropped(queue, 1u);
        return false;
    }
    memset(&header, 0, sizeof(header));
    if (queue->dropped > 0) {
        header.up_ms = queue->dropped;
        ring_write(queue, &header, sizeof(header));
        queue->dropped = 0;
    }
    header.up_ms = record->up_ms;
    header.source = record->source;
    header.seq = record->seq;
    header.length = (uint16_t)length;
    header.level = record->level;
    ring_write(queue, &header, sizeof(header));
    ring_write(queue, text, length);
    return true;
}

bool crux_log_queue_get_record(crux_log_queue_t *queue, crux_log_record_t *record, char *text,
                               size_t capacity, size_t *length)
{
    record_header_t header = {0};
    *length = 0;
    if (capacity < CRUX_LOG_QUEUE_ENTRY_MAX || (queue->used == 0 && queue->dropped == 0)) {
        return false;
    }
    if (queue->used > 0) {
        ring_read(queue, &header, sizeof(header));
    } else {
        header.up_ms = queue->dropped;
        queue->dropped = 0;
    }
    if (header.source == NULL) {
        *record = (crux_log_record_t){.dropped = (uint32_t)header.up_ms};
        return true;
    }
    ring_read(queue, text, header.length);
    *record = (crux_log_record_t){
        .up_ms = header.up_ms, .source = header.source, .level = header.level, .seq = header.seq};
    *length = header.length;
    return true;
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): named at each call. */
uint64_t crux_log_record_up_ms(uint64_t now_ms, uint32_t now_ticks, uint32_t message_ticks,
                               uint32_t ticks_per_second)
{
    if (ticks_per_second == 0u) {
        return now_ms;
    }
    uint32_t ticks = now_ticks - message_ticks; /* Modulo 2^32, so right across the wrap. */
    uint64_t age_ms = (uint64_t)ticks * 1000u / ticks_per_second;
    return age_ms < now_ms ? now_ms - age_ms : 0u;
}
