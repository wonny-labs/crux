/* SPDX-License-Identifier: Apache-2.0 */
/* The ring of log_file_ring.h. All numbers in the memory are little-endian.
 *
 *   0    the head, two copies of HEAD_BYTES each
 *   64   what this start says about itself: checksum, length, text
 *   200  the lines, round and round, each on a multiple of 4 */
#include "log_file_ring.h"

#include <string.h>

/* A change of the layout changes this number, so that a ring of another layout is not read. */
#define LAYOUT 0x31474C43u
#define HEAD_BYTES 32u
#define HEAD_CHECKED 28u
#define START_AT ((size_t)2 * HEAD_BYTES)
#define START_HEADER 8u
#define START_BYTES (START_HEADER + (size_t)CRUX_LOG_FILE_START_TEXT_MAX)
#define LINES_AT (START_AT + START_BYTES)

/* A line: this header, the source with its NUL and the text. */
#define ENTRY_HEADER 32u
#define ENTRY_MARK 0x4C67u
#define ENTRY_CHECKED_FROM 8u
#define KIND_LINE 0u
#define KIND_RESET 1u
#define ENTRY_MAX (ENTRY_HEADER + CRUX_LOG_FILE_RING_SOURCE_MAX + 1u + CRUX_LOG_QUEUE_ENTRY_MAX)

_Static_assert(LINES_AT % 4u == 0u, "the lines start on a multiple of 4");
_Static_assert(CRUX_LOG_FILE_RING_MIN >= LINES_AT + (size_t)3 * (ENTRY_MAX + 3u),
               "the smallest memory must hold three of the longest lines");
_Static_assert(LINES_AT >= ENTRY_HEADER + 1u + (size_t)CRUX_LOG_FILE_START_TEXT_MAX + 3u,
               "a copy of the size of the memory must hold one more end of a start");

static uint32_t get32(const uint8_t *at)
{
    return (uint32_t)at[0] | ((uint32_t)at[1] << 8u) | ((uint32_t)at[2] << 16u) |
           ((uint32_t)at[3] << 24u);
}

static void put32(uint8_t *at, uint32_t value)
{
    at[0] = (uint8_t)value;
    at[1] = (uint8_t)(value >> 8u);
    at[2] = (uint8_t)(value >> 16u);
    at[3] = (uint8_t)(value >> 24u);
}

static uint64_t get64(const uint8_t *at)
{
    return (uint64_t)get32(at) | ((uint64_t)get32(&at[4]) << 32u);
}

static void put64(uint8_t *at, uint64_t value)
{
    put32(at, (uint32_t)value);
    put32(&at[4], (uint32_t)(value >> 32u));
}

/* CRC-32 (IEEE 802.3), bit by bit: a line is short, and a table would take 1 KiB. Start with 0 and
 * go on with the last result. */
static uint32_t crc32(uint32_t crc, const void *data, size_t length)
{
    const uint8_t *bytes = data;
    crc = ~crc;
    for (size_t index = 0; index < length; ++index) {
        crc ^= bytes[index];
        for (unsigned bit = 0; bit < 8u; ++bit) {
            crc = (crc & 1u) != 0u ? (crc >> 1u) ^ 0xEDB88320u : crc >> 1u;
        }
    }
    return ~crc;
}

void crux_log_file_printable(char *text, size_t length)
{
    for (size_t index = 0; index < length; ++index) {
        const unsigned char byte = (unsigned char)text[index];
        if (byte < 0x20u || byte == 0x7Fu) {
            text[index] = '?';
        }
    }
}

static uint32_t padded(uint32_t length)
{
    return (length + 3u) & ~3u;
}

static uint32_t after(uint32_t seq)
{
    return seq == UINT32_MAX ? 1u : seq + 1u;
}

/* Whether left comes before right. Right across the wrap. */
static bool is_before(uint32_t left, uint32_t right)
{
    return left != right && right - left < 0x80000000u;
}

/* The head. */

static bool head_read(crux_log_file_ring_t *ring, unsigned copy)
{
    uint8_t bytes[HEAD_BYTES];
    if (!ring->memory->read((size_t)copy * HEAD_BYTES, bytes, sizeof(bytes)) ||
        get32(bytes) != LAYOUT || get32(&bytes[HEAD_CHECKED]) != crc32(0, bytes, HEAD_CHECKED)) {
        return false;
    }
    ring->turn = get32(&bytes[4]);
    ring->first = get32(&bytes[8]);
    ring->used = get32(&bytes[12]);
    ring->next_seq = get32(&bytes[16]);
    ring->saved_seq = get32(&bytes[20]);
    /* The checksum holds, so this is a ring of another size, or one made by a defect. */
    return get32(&bytes[24]) == ring->capacity && ring->first < ring->capacity &&
           ring->used <= ring->capacity && (ring->first | ring->used) % 4u == 0u &&
           ring->turn % 2u == copy && ring->next_seq != 0u;
}

static bool head_write(crux_log_file_ring_t *ring)
{
    uint8_t bytes[HEAD_BYTES];
    ring->turn += 1u;
    put32(bytes, LAYOUT);
    put32(&bytes[4], ring->turn);
    put32(&bytes[8], ring->first);
    put32(&bytes[12], ring->used);
    put32(&bytes[16], ring->next_seq);
    put32(&bytes[20], ring->saved_seq);
    put32(&bytes[24], (uint32_t)ring->capacity);
    put32(&bytes[HEAD_CHECKED], crc32(0, bytes, HEAD_CHECKED));
    return ring->memory->write((size_t)(ring->turn % 2u) * HEAD_BYTES, bytes, sizeof(bytes));
}

/* The lines. */

static bool lines_read(const crux_log_file_ring_t *ring, size_t at, void *data, size_t length)
{
    at %= ring->capacity;
    size_t first = ring->capacity - at < length ? ring->capacity - at : length;
    return ring->memory->read(LINES_AT + at, data, first) &&
           (first == length ||
            ring->memory->read(LINES_AT, (uint8_t *)data + first, length - first));
}

static bool lines_write(const crux_log_file_ring_t *ring, size_t at, const void *data,
                        size_t length)
{
    if (length == 0u) {
        return true;
    }
    at %= ring->capacity;
    size_t first = ring->capacity - at < length ? ring->capacity - at : length;
    return ring->memory->write(LINES_AT + at, data, first) &&
           (first == length ||
            ring->memory->write(LINES_AT, (const uint8_t *)data + first, length - first));
}

/* The length of an entry from its first four bytes, or 0 when they do not start one. */
static uint32_t entry_length(const uint8_t *bytes, size_t available)
{
    uint32_t start = get32(bytes);
    uint32_t length = start >> 16u;
    return (start & 0xFFFFu) == ENTRY_MARK && length > ENTRY_HEADER && length <= ENTRY_MAX &&
                   padded(length) <= available
               ? length
               : 0u;
}

/* Takes the oldest entry out of the head in normal memory. Where a damaged entry hides its length,
 * the next one is looked for. */
static bool drop_oldest(crux_log_file_ring_t *ring)
{
    uint8_t bytes[4];
    if (!lines_read(ring, ring->first, bytes, sizeof(bytes))) {
        return false;
    }
    uint32_t length = entry_length(bytes, ring->used);
    uint32_t step = length > 0u ? padded(length) : 4u;
    ring->first = (uint32_t)((ring->first + step) % ring->capacity);
    ring->used -= step;
    return true;
}

typedef struct {
    uint8_t kind;
    uint8_t level;
    uint64_t up_ms;
    const int64_t *wall_ms;
    const char *source;
    size_t source_length;
    const char *text;
    size_t length;
} entry_t;

/* False when the memory failed: the state is then not the one in the memory. */
static bool entry_put(crux_log_file_ring_t *ring, const entry_t *entry)
{
    static const uint8_t nul = 0;
    uint8_t header[ENTRY_HEADER] = {0};
    const uint32_t length = (uint32_t)(ENTRY_HEADER + entry->source_length + 1u + entry->length);
    const uint32_t needed = padded(length);

    put32(header, ENTRY_MARK | (length << 16u));
    put32(&header[8], ring->next_seq);
    header[12] = entry->level;
    header[13] = entry->kind;
    header[14] = (uint8_t)entry->source_length;
    header[15] = entry->wall_ms != NULL ? 1u : 0u;
    put64(&header[16], entry->up_ms);
    put64(&header[24], entry->wall_ms != NULL ? (uint64_t)*entry->wall_ms : 0u);
    uint32_t crc = crc32(0, header, 4u);
    crc = crc32(crc, &header[ENTRY_CHECKED_FROM], ENTRY_HEADER - ENTRY_CHECKED_FROM);
    crc = crc32(crc, entry->source, entry->source_length);
    crc = crc32(crc, &nul, 1u);
    put32(&header[4], crc32(crc, entry->text, entry->length));

    if (ring->capacity - ring->used < needed) {
        while (ring->capacity - ring->used < needed) {
            if (!drop_oldest(ring)) {
                return false;
            }
        }
        /* Before their bytes are written over. */
        if (!head_write(ring)) {
            return false;
        }
    }
    size_t at = (size_t)ring->first + ring->used;
    if (!lines_write(ring, at, header, sizeof(header)) ||
        !lines_write(ring, at + ENTRY_HEADER, entry->source, entry->source_length) ||
        !lines_write(ring, at + ENTRY_HEADER + entry->source_length, &nul, 1u) ||
        !lines_write(ring, at + ENTRY_HEADER + entry->source_length + 1u, entry->text,
                     entry->length)) {
        return false;
    }
    ring->used += needed;
    ring->next_seq = after(ring->next_seq);
    return head_write(ring);
}

/* What a start said about itself. Returns the length of the text, 0 when there is none. */
static size_t start_read(const crux_log_file_ring_t *ring, uint8_t bytes[START_BYTES])
{
    if (!ring->memory->read(START_AT, bytes, START_BYTES)) {
        return 0;
    }
    uint32_t length = get32(&bytes[4]);
    return length <= (uint32_t)CRUX_LOG_FILE_START_TEXT_MAX &&
                   get32(bytes) == crc32(0, &bytes[4], 4u + (size_t)length)
               ? length
               : 0u;
}

static bool start_write(const crux_log_file_ring_t *ring, const char *text, size_t length)
{
    uint8_t bytes[START_BYTES] = {0};
    memcpy(&bytes[START_HEADER], text, length);
    crux_log_file_printable((char *)&bytes[START_HEADER], length);
    put32(&bytes[4], (uint32_t)length);
    put32(bytes, crc32(0, &bytes[4], 4u + length));
    return ring->memory->write(START_AT, bytes, sizeof(bytes));
}

/* Ends the start before this one, in the ring and in the copy, where there is room for it. */
static bool end_start(crux_log_file_ring_t *ring, uint8_t *copy, crux_log_file_kept_t *kept)
{
    uint8_t start[START_BYTES];
    const size_t length = start_read(ring, start);
    const entry_t entry = {.kind = KIND_RESET,
                           .source = "",
                           .text = (const char *)&start[START_HEADER],
                           .length = length};
    const uint32_t bytes = padded((uint32_t)(ENTRY_HEADER + 1u + length));
    if (!entry_put(ring, &entry) ||
        !lines_read(ring, (size_t)ring->first + ring->used - bytes, &copy[kept->used], bytes)) {
        return false;
    }
    kept->used += bytes;
    return true;
}

bool crux_log_file_ring_open(crux_log_file_ring_t *ring, const crux_log_file_memory_t *memory,
                             void *copy, crux_log_file_kept_t *kept)
{
    crux_log_file_ring_t heads[2];

    memset(ring, 0, sizeof(*ring));
    memset(kept, 0, sizeof(*kept));
    ring->memory = memory;
    if (memory->size < CRUX_LOG_FILE_RING_MIN) {
        return false;
    }
    ring->capacity = (memory->size - LINES_AT) & ~(size_t)3u;
    heads[0] = *ring;
    heads[1] = *ring;
    const bool good[2] = {head_read(&heads[0], 0u), head_read(&heads[1], 1u)};
    if (good[0] || good[1]) {
        *ring = heads[good[1] && (!good[0] || is_before(heads[0].turn, heads[1].turn)) ? 1 : 0];
    } else {
        ring->next_seq = 1u;
    }

    bool works = true;
    if (after(ring->saved_seq) != ring->next_seq && ring->used > 0u) {
        kept->bytes = copy;
        kept->used = ring->used;
        kept->next_seq = after(ring->saved_seq);
        works = lines_read(ring, ring->first, copy, ring->used) && end_start(ring, copy, kept);
    } else {
        works = head_write(ring);
    }
    ring->usable = works && start_write(ring, "", 0u);
    if (!ring->usable) {
        memset(kept, 0, sizeof(*kept));
    }
    return ring->usable;
}

uint32_t crux_log_file_ring_put(crux_log_file_ring_t *ring, const crux_log_record_t *record,
                                const int64_t *wall_ms, const char *text, size_t length)
{
    if (!ring->usable || record->source == NULL || length > CRUX_LOG_QUEUE_ENTRY_MAX) {
        return 0;
    }
    const char *end = memchr(record->source, '\0', CRUX_LOG_FILE_RING_SOURCE_MAX);
    const entry_t entry = {
        .kind = KIND_LINE,
        .level = record->level,
        .up_ms = record->up_ms,
        .wall_ms = wall_ms,
        .source = record->source,
        .source_length =
            end != NULL ? (size_t)(end - record->source) : CRUX_LOG_FILE_RING_SOURCE_MAX,
        .text = text,
        .length = length,
    };
    const uint32_t seq = ring->next_seq;
    ring->usable = entry_put(ring, &entry);
    return ring->usable ? seq : 0u;
}

void crux_log_file_ring_describe(crux_log_file_ring_t *ring, const char *start_text)
{
    if (!ring->usable) {
        return;
    }
    const char *end = memchr(start_text, '\0', (size_t)CRUX_LOG_FILE_START_TEXT_MAX);
    ring->usable = start_write(ring, start_text,
                               end != NULL ? (size_t)(end - start_text)
                                           : (size_t)CRUX_LOG_FILE_START_TEXT_MAX);
}

void crux_log_file_ring_saved(crux_log_file_ring_t *ring, uint32_t seq)
{
    if (!ring->usable || seq == 0u || !is_before(ring->saved_seq, seq) ||
        !is_before(seq, ring->next_seq)) {
        return;
    }
    ring->saved_seq = seq;
    ring->usable = head_write(ring);
}

bool crux_log_file_ring_erase(crux_log_file_ring_t *ring)
{
    static const uint8_t zeros[64];
    bool erased = ring->memory != NULL;
    /* The heads go first, so that a reset in between leaves a memory without a ring. On after a
     * failed write: what can go must go. */
    for (size_t at = 0; ring->memory != NULL && at < ring->memory->size; at += sizeof(zeros)) {
        const size_t rest = ring->memory->size - at;
        erased =
            ring->memory->write(at, zeros, rest < sizeof(zeros) ? rest : sizeof(zeros)) && erased;
    }
    ring->first = 0u;
    ring->used = 0u;
    ring->saved_seq = ring->next_seq - 1u;
    /* A memory that is too small for lines is erased all the same. */
    ring->usable = erased && ring->capacity > 0u && head_write(ring);
    return erased && (ring->usable || ring->capacity == 0u);
}

/* The copy. */

bool crux_log_file_kept_waits(const crux_log_file_kept_t *kept)
{
    return kept->at < kept->used;
}

bool crux_log_file_kept_next(crux_log_file_kept_t *kept, crux_log_file_kept_line_t *line)
{
    memset(line, 0, sizeof(*line));
    while (kept->at + ENTRY_HEADER < kept->used) {
        const uint8_t *entry = &kept->bytes[kept->at];
        const uint32_t length = entry_length(entry, kept->used - kept->at);
        if (length == 0u) {
            kept->at += 4u; /* Damaged: the next one is looked for. */
            continue;
        }
        const uint32_t crc =
            crc32(crc32(0, entry, 4u), &entry[ENTRY_CHECKED_FROM], length - ENTRY_CHECKED_FROM);
        const size_t text_at = ENTRY_HEADER + (size_t)entry[14] + 1u;
        if (crc != get32(&entry[4]) || text_at > length) {
            kept->at += 4u;
            continue;
        }
        const bool reset = entry[13] == KIND_RESET;
        if (length - text_at >
                (reset ? (size_t)CRUX_LOG_FILE_START_TEXT_MAX : CRUX_LOG_QUEUE_ENTRY_MAX) ||
            entry[14] > CRUX_LOG_FILE_RING_SOURCE_MAX || entry[text_at - 1u] != 0u) {
            kept->at += padded(length); /* Whole, but of an image with other limits. */
            continue;
        }
        const uint32_t seq = get32(&entry[8]);
        if (is_before(seq, kept->next_seq)) {
            kept->at += padded(length); /* In a file. */
            continue;
        }
        if (seq != kept->next_seq) {
            line->record.dropped = seq - kept->next_seq;
            kept->next_seq = seq;
            return true;
        }
        kept->at += padded(length);
        kept->next_seq = after(seq);
        line->record.seq = seq;
        line->record.level = entry[12];
        line->record.up_ms = get64(&entry[16]);
        line->record.source = (const char *)&entry[ENTRY_HEADER];
        line->reset = reset;
        line->wall_set = entry[15] != 0u;
        line->wall_ms = (int64_t)get64(&entry[24]);
        line->text = (const char *)&entry[text_at];
        line->length = length - text_at;
        return true;
    }
    kept->at = kept->used;
    return false;
}
