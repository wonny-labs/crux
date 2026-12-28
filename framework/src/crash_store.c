/* SPDX-License-Identifier: Apache-2.0 */

#include "crash_store.h"

#include "crash_port.h"
#include "storage_port.h"
#include "storage_worker_port.h"

#include <crux/file.h>
#include <crux/logging.h>

#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define LOG_TAG "framework"
#define ROOT ((crux_file_root_t)STORAGE_PORT_CRASHES_ROOT)
/* The room for a name that crux_file_dir_read() needs. */
#define NAME_CAPACITY 64u
#define NAME_START "crash-"
#define NUMBER_MAX 999999999ul
/* The most entries that one listing reads and the most files that one start or one clear removes,
 * so that a file system that repeats itself does not hold the worker or the command. */
#define LISTED_MAX 1024u
#define REMOVED_MAX 64u
/* Bytes that one piece of the work copies or compares. */
#define PIECE 512u
/* Between two looks at the store that ends. */
#define CLOSE_STEP_MS 50u

_Static_assert(CRASH_TEXT_SIZE <= PIECE, "a text is one piece");

/* One user of the volume at a time: the store from its first piece to its last, a command, or for
 * good a reset. Nobody waits for it but the reset, so it is no lock. */
enum { GATE_FREE = 0, GATE_BUSY, GATE_CLOSED };
static atomic_int gate;
static atomic_bool closing;

/* The rest is used under the gate only. */
static uint8_t piece[PIECE];
static uint8_t other[PIECE];

typedef enum {
    STAGE_BEGIN = 0, /* read the RAM */
    STAGE_TIDY,      /* remove what is not whole and what is too many, then decide */
    STAGE_WRITE,
    STAGE_COMPARE,
    STAGE_TEXT,
    STAGE_END
} stage_t;

static struct {
    stage_t stage;
    bool holds_gate;
    bool wanted;  /* the RAM has a record that this start has not dealt with */
    bool counted; /* the attempt is in the RAM */
    unsigned removed;
    crash_text_t text;
    unsigned long number;
    crux_file_t *file;
    size_t at;
    size_t size;
} store;

static bool gate_take(int next)
{
    int expected = GATE_FREE;

    return atomic_compare_exchange_strong(&gate, &expected, next);
}

static void say(crux_log_level_t level, const char *text)
{
    (void)crux_log_write(level, LOG_TAG, text);
}

/* --- the files --- */

typedef struct {
    char text[NAME_CAPACITY];
} name_t;

typedef enum { FILE_OTHER, FILE_RECORD, FILE_TEXT } kind_t;

static name_t name_of(unsigned long number, kind_t kind)
{
    name_t name;

    (void)snprintf(name.text, sizeof name.text, NAME_START "%lu.%s", number,
                   kind == FILE_TEXT ? "txt" : "bin");
    return name;
}

/* Whether a file is one of the store, and its number. */
static kind_t kind_of(const char *name, unsigned long *number)
{
    const size_t start = sizeof NAME_START - 1u;
    unsigned long value = 0u;
    size_t at = start;

    if (strncmp(name, NAME_START, start) != 0 || name[start] == '0') {
        return FILE_OTHER;
    }
    for (; name[at] >= '0' && name[at] <= '9' && value <= NUMBER_MAX / 10u; at++) {
        value = value * 10u + (unsigned long)(name[at] - '0');
    }
    if (at == start || value > NUMBER_MAX) {
        return FILE_OTHER;
    }
    *number = value;
    return strcmp(&name[at], ".bin") == 0   ? FILE_RECORD
           : strcmp(&name[at], ".txt") == 0 ? FILE_TEXT
                                            : FILE_OTHER;
}

/* Read up to size bytes from the start of a file or from where the last read ended. */
static crux_file_result_t read_whole(crux_file_t *file, uint8_t *bytes, size_t size, size_t *length)
{
    crux_file_result_t result = CRUX_FILE_OK;
    size_t got = 1u;

    *length = 0u;
    while (result == CRUX_FILE_OK && got > 0u && *length < size) {
        got = 0u;
        result = crux_file_read(file, &bytes[*length], size - *length, &got);
        *length += got;
    }
    return result;
}

/* The text of a record, into other, with a terminator. *length is 0 without its last line. */
static crux_file_result_t read_text(unsigned long number, size_t *length)
{
    static const char last[] = "\nend\n";
    const size_t last_length = sizeof last - 1u;
    const name_t name = name_of(number, FILE_TEXT);
    crux_file_t *file = NULL;
    crux_file_result_t result = crux_file_open_at(ROOT, name.text, CRUX_FILE_READ, &file);

    *length = 0u;
    if (result != CRUX_FILE_OK) {
        return result;
    }
    result = read_whole(file, other, CRASH_TEXT_SIZE, length);
    (void)crux_file_close(&file);
    if (*length == CRASH_TEXT_SIZE || *length < last_length ||
        memcmp(&other[*length - last_length], last, last_length) != 0) {
        *length = 0u;
    }
    other[*length] = '\0';
    return result;
}

/* What a listing of the root found. */
typedef struct {
    unsigned long highest;
    unsigned long oldest;     /* the lowest number of a whole record, or 0 */
    unsigned long unfinished; /* a number whose record is not whole, or 0 */
    unsigned long next;       /* the lowest number of a whole record above after, or 0 */
    unsigned whole;
    unsigned same_place; /* whole records of the place of store.text */
    bool same_crash;     /* the crash of store.text is stored */
} found_t;

static void note_whole(found_t *found, unsigned long number, unsigned long after)
{
    found->whole++;
    if (found->oldest == 0u || number < found->oldest) {
        found->oldest = number;
    }
    if (number > after && (found->next == 0u || number < found->next)) {
        found->next = number;
    }
}

static crux_file_result_t note(found_t *found, const char *name, unsigned long after)
{
    unsigned long number = 0u;
    const kind_t kind = kind_of(name, &number);
    crux_file_info_t info;
    size_t length = 0u;

    if (kind == FILE_OTHER) {
        return CRUX_FILE_OK;
    }
    if (number > found->highest) {
        found->highest = number;
    }
    /* The record needs its text, and the text its record. */
    const name_t partner = name_of(number, kind == FILE_TEXT ? FILE_RECORD : FILE_TEXT);
    const crux_file_result_t result = crux_file_stat(ROOT, partner.text, &info);

    if (result == CRUX_FILE_ERR_NOT_FOUND) {
        found->unfinished = number;
        return CRUX_FILE_OK;
    }
    if (result != CRUX_FILE_OK || kind == FILE_RECORD) {
        return result;
    }
    /* A text that the volume does not give now may be good: its record counts and stays. */
    if (read_text(number, &length) == CRUX_FILE_OK && length == 0u) {
        found->unfinished = number;
        return CRUX_FILE_OK;
    }
    note_whole(found, number, after);
    if (store.wanted && length > store.text.crash) {
        found->same_place += memcmp(other, store.text.text, store.text.place) == 0 ? 1u : 0u;
        found->same_crash =
            found->same_crash || memcmp(other, store.text.text, store.text.crash) == 0;
    }
    return CRUX_FILE_OK;
}

static crux_file_result_t look(found_t *found, unsigned long after)
{
    crux_file_dir_t *dir = NULL;
    crux_file_result_t result = crux_file_dir_open(ROOT, &dir);
    bool end = false;

    *found = (found_t){0};
    if (result != CRUX_FILE_OK) {
        return result;
    }
    for (unsigned read = 0u; result == CRUX_FILE_OK && !end; read++) {
        name_t name;
        crux_file_info_t info;

        result = read < LISTED_MAX
                     ? crux_file_dir_read(dir, name.text, sizeof name.text, &info, &end)
                     : CRUX_FILE_ERR_OUT_OF_RANGE;
        if (result == CRUX_FILE_OK && !end) {
            result = note(found, name.text, after);
        }
    }
    const crux_file_result_t closed = crux_file_dir_close(&dir);

    return result == CRUX_FILE_OK ? closed : result;
}

/* The text goes first, so that a reset in between leaves a record that is not whole. */
static bool remove_record(unsigned long number)
{
    const name_t text = name_of(number, FILE_TEXT);
    const name_t record = name_of(number, FILE_RECORD);
    const crux_file_result_t first = crux_file_remove_at(ROOT, text.text);

    if (first != CRUX_FILE_OK && first != CRUX_FILE_ERR_NOT_FOUND) {
        return false;
    }
    const crux_file_result_t second = crux_file_remove_at(ROOT, record.text);

    return second == CRUX_FILE_OK || second == CRUX_FILE_ERR_NOT_FOUND;
}

/* --- the store --- */

static void count_no_attempt(void)
{
    if (store.counted) {
        store.counted = false;
        (void)crux_framework_crash_set_attempts(crux_framework_crash_port_memory(), 0u);
    }
}

/* Give up the record that is being written, and leave nothing of it on the volume. */
static void withdraw(void)
{
    if (store.file != NULL) {
        (void)crux_file_close(&store.file);
    }
    if (store.number != 0u) {
        (void)remove_record(store.number);
        store.number = 0u;
    }
    count_no_attempt();
    store.wanted = false;
    store.stage = STAGE_END;
}

static void not_stored(const char *why)
{
    char text[CRUX_LOG_TEXT_MAX];

    withdraw();
    (void)snprintf(text, sizeof text, "crash record not stored, it stays in RAM: %s", why);
    say(CRUX_LOG_WARN, text);
}

static void failed(crux_file_result_t result)
{
    char why[32];

    switch (result) {
    case CRUX_FILE_PARTIAL:
    case CRUX_FILE_ERR_NO_SPACE:
        not_stored("volume full");
        return;
    case CRUX_FILE_ERR_NOT_READY:
        not_stored("no storage");
        return;
    default:
        (void)snprintf(why, sizeof why, "storage result=%d", (int)result);
        not_stored(why);
        return;
    }
}

static void begin(void)
{
    const crash_memory_t *const memory = crux_framework_crash_port_memory();
    crash_report_t report;

    crux_framework_crash_read(memory, &report);
    store.wanted = report.cause_valid;
    if (store.wanted) {
        crux_framework_crash_text(&report, &store.text);
        store.size = CRASH_DUMP_AT + (report.dump_valid ? report.dump_stored : 0u);
    }
    store.stage = STAGE_TIDY;
}

/* The record is on the volume. */
static void settle(void)
{
    store.wanted = false;
    store.number = 0u;
#ifdef CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP
    store.counted = false;
    if (!crux_framework_crash_erase(crux_framework_crash_port_memory())) {
        say(CRUX_LOG_ERROR, "crash record in RAM not erased");
    }
#else
    count_no_attempt();
#endif
}

/* Two starts tried and were reset: the content of the dump or its size may be the reason. */
static void give_up(void)
{
    const crash_memory_t *const memory = crux_framework_crash_port_memory();

    if (store.size > CRASH_DUMP_AT) {
        (void)crux_framework_crash_drop_dump(memory);
        (void)crux_framework_crash_set_attempts(memory, 0u);
        say(CRUX_LOG_ERROR, "crash record not stored after 2 attempts, dump erased");
    } else {
        (void)crux_framework_crash_erase(memory);
        say(CRUX_LOG_ERROR, "crash record not stored after 2 attempts, erased");
    }
    store.wanted = false;
}

_Static_assert(CRASH_STORE_ATTEMPTS == 2u && CRASH_STORE_SAME_PLACE == 2u, "the log says 2");

/* What becomes of the record in the RAM. */
static void decide(const found_t *found)
{
    const crash_memory_t *const memory = crux_framework_crash_port_memory();
    const unsigned attempts = crux_framework_crash_attempts(memory);

    if (found->same_crash) {
        /* A reset came between the text and the end of the store, or the RAM is not erased. */
        store.counted = attempts > 0u;
        settle();
        return;
    }
    if (found->same_place >= CRASH_STORE_SAME_PLACE) {
        say(CRUX_LOG_WARN, "crash record not stored: 2 of the same place are stored");
        store.counted = attempts > 0u;
        count_no_attempt();
        store.wanted = false;
        return;
    }
    if (attempts >= CRASH_STORE_ATTEMPTS) {
        give_up();
        return;
    }
    if (found->highest >= NUMBER_MAX) {
        not_stored("no number is left");
        return;
    }
    store.counted = true;
    if (!crux_framework_crash_set_attempts(memory, attempts + 1u)) {
        not_stored("the RAM takes no attempt");
        return;
    }
    store.number = found->highest + 1u;
    store.at = 0u;

    const name_t name = name_of(store.number, FILE_RECORD);
    const crux_file_result_t result =
        crux_file_open_at(ROOT, name.text, CRUX_FILE_CREATE_REPLACE, &store.file);

    if (result != CRUX_FILE_OK) {
        failed(result);
        return;
    }
    store.stage = STAGE_WRITE;
}

/* Remove one record, or decide when none has to go. A removal that fails is left to the next start,
 * because a reader can hold the file. */
static void tidy(void)
{
    found_t found;
    const crux_file_result_t result = look(&found, 0u);

    if (result != CRUX_FILE_OK) {
        if (store.wanted) {
            failed(result);
        }
        store.stage = STAGE_END;
        return;
    }
    const unsigned long extra = found.unfinished != 0u ? found.unfinished
                                : found.whole > CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_FILES
                                    ? found.oldest
                                    : 0u;

    if (extra != 0u && store.removed < REMOVED_MAX) {
        store.removed = remove_record(extra) ? store.removed + 1u : REMOVED_MAX;
        return;
    }
    if (!store.wanted) {
        store.stage = STAGE_END;
        return;
    }
    decide(&found);
}

/* The size of the next piece, whose bytes are then in piece. 0 at the end, and before it when the
 * RAM does not read. */
static size_t next_piece(void)
{
    const crash_memory_t *const memory = crux_framework_crash_port_memory();
    const size_t left = store.size - store.at;
    const size_t take = left < sizeof piece ? left : sizeof piece;

    return take > 0u && memory->read(store.at, piece, take) ? take : 0u;
}

static crux_file_result_t sync_and_close(crux_file_t **file)
{
    const crux_file_result_t synced = crux_file_sync(*file);
    const crux_file_result_t closed = crux_file_close(file);

    return synced == CRUX_FILE_OK ? closed : synced;
}

static void write_piece(void)
{
    const size_t take = next_piece();
    size_t written = 0u;
    crux_file_result_t result;

    if (take > 0u) {
        result = crux_file_write(store.file, piece, take, &written);
        store.at += take;
    } else if (store.at < store.size) {
        result = CRUX_FILE_ERR_IO; /* the RAM does not read */
    } else {
        const name_t name = name_of(store.number, FILE_RECORD);

        result = sync_and_close(&store.file);
        if (result == CRUX_FILE_OK) {
            result = crux_file_open_at(ROOT, name.text, CRUX_FILE_READ, &store.file);
        }
        store.at = 0u;
        store.stage = STAGE_COMPARE;
    }
    if (result != CRUX_FILE_OK) {
        failed(result);
    }
}

/* The record on the volume is the one in the RAM, or the RAM is not erased. */
static void compare_piece(void)
{
    const size_t take = next_piece();
    size_t length = 0u;
    crux_file_result_t result = read_whole(store.file, other, take > 0u ? take : 1u, &length);

    if (result == CRUX_FILE_OK && ((take == 0u && store.at < store.size) || length != take ||
                                   memcmp(piece, other, take) != 0)) {
        result = CRUX_FILE_ERR_IO;
    }
    store.at += take;
    if (result == CRUX_FILE_OK && take == 0u) {
        result = crux_file_close(&store.file);
        store.stage = STAGE_TEXT;
    }
    if (result != CRUX_FILE_OK) {
        failed(result);
    }
}

/* The text makes the record whole. */
static void write_text(void)
{
    const name_t name = name_of(store.number, FILE_TEXT);
    crux_file_t *file = NULL;
    size_t written = 0u;
    size_t length = 0u;
    char text[CRUX_LOG_TEXT_MAX];
    crux_file_result_t result = crux_file_open_at(ROOT, name.text, CRUX_FILE_CREATE_REPLACE, &file);

    if (result == CRUX_FILE_OK) {
        result = crux_file_write(file, store.text.text, store.text.length, &written);

        const crux_file_result_t closed = sync_and_close(&file);

        result = result == CRUX_FILE_OK ? closed : result;
    }
    if (result == CRUX_FILE_OK) {
        result = read_text(store.number, &length);
    }
    if (result == CRUX_FILE_OK &&
        (length != store.text.length || memcmp(other, store.text.text, length) != 0)) {
        result = CRUX_FILE_ERR_IO;
    }
    if (result != CRUX_FILE_OK) {
        failed(result);
        return;
    }
    (void)snprintf(text, sizeof text, "crash record stored as " NAME_START "%lu.bin", store.number);
    settle();
    say(CRUX_LOG_INFO, text);
    store.stage = STAGE_TIDY; /* the oldest may be one too many now */
}

bool crux_framework_crash_store_work(void)
{
    if (store.stage == STAGE_END) {
        return false;
    }
    if (!store.holds_gate) {
        if (!gate_take(GATE_BUSY)) {
            /* A command runs, or a reset has ended the store. */
            return atomic_load(&gate) != GATE_CLOSED;
        }
        store.holds_gate = true;
    }
    if (atomic_load(&closing)) {
        withdraw();
    }
    switch (store.stage) {
    case STAGE_BEGIN:
        begin();
        break;
    case STAGE_TIDY:
        tidy();
        break;
    case STAGE_WRITE:
        write_piece();
        break;
    case STAGE_COMPARE:
        compare_piece();
        break;
    case STAGE_TEXT:
        write_text();
        break;
    case STAGE_END:
    default:
        break;
    }
    if (store.stage != STAGE_END) {
        return true;
    }
    store.holds_gate = false;
    atomic_store(&gate, GATE_FREE);
    return false;
}

/* --- the operator --- */

/* The name of the file at this place of the listing, or *end. The listing is closed before the
 * caller removes the file, because a listing is not a snapshot. */
static bool file_at(unsigned place, name_t *name, bool *end)
{
    crux_file_dir_t *dir = NULL;
    crux_file_info_t info;
    crux_file_result_t result = crux_file_dir_open(ROOT, &dir);

    *end = false;
    if (result != CRUX_FILE_OK) {
        return false;
    }
    for (unsigned read = 0u; result == CRUX_FILE_OK && !*end && read <= place; read++) {
        result = crux_file_dir_read(dir, name->text, sizeof name->text, &info, end);
    }
    return crux_file_dir_close(&dir) == CRUX_FILE_OK && result == CRUX_FILE_OK;
}

/* The root is for the crash records alone, so every file in it goes. One that cannot be removed
 * stays in the listing, and the next one is looked for behind it. */
static crash_store_result_t remove_files(crash_store_cleared_t *cleared)
{
    for (unsigned tries = 0u; tries <= REMOVED_MAX; tries++) {
        name_t name;
        bool end = false;

        if (!file_at(cleared->left, &name, &end)) {
            return CRASH_STORE_FAILED;
        }
        if (end) {
            return cleared->left == 0u ? CRASH_STORE_DONE : CRASH_STORE_INCOMPLETE;
        }
        if (tries == REMOVED_MAX) {
            break;
        }
        if (crux_file_remove_at(ROOT, name.text) == CRUX_FILE_OK) {
            cleared->removed++;
        } else {
            cleared->left++;
        }
    }
    return CRASH_STORE_INCOMPLETE;
}

crash_store_result_t crux_framework_crash_store_clear(crash_store_cleared_t *cleared)
{
    *cleared = (crash_store_cleared_t){0};
    if (!gate_take(GATE_BUSY)) {
        return CRASH_STORE_BUSY;
    }
    /* Both, whatever the first one says: what can go must go. */
    const bool erased = crux_framework_crash_erase(crux_framework_crash_port_memory());
    const crash_store_result_t result = remove_files(cleared);

    atomic_store(&gate, GATE_FREE);
    return erased ? result : CRASH_STORE_FAILED;
}

crash_store_result_t crux_framework_crash_store_next(unsigned long after,
                                                     crash_store_entry_t *entry)
{
    found_t found;
    crux_file_info_t info = {0};
    size_t length = 0u;

    entry->number = 0u;
    if (!gate_take(GATE_BUSY)) {
        return CRASH_STORE_BUSY;
    }
    crux_file_result_t result = look(&found, after);

    if (result == CRUX_FILE_OK && found.next != 0u) {
        const name_t name = name_of(found.next, FILE_RECORD);

        result = crux_file_stat(ROOT, name.text, &info);
        if (result == CRUX_FILE_OK) {
            result = read_text(found.next, &length);
        }
        if (result == CRUX_FILE_OK) {
            entry->number = found.next;
            entry->bytes = info.size;
            memcpy(entry->text, other, length + 1u);
        }
    }
    atomic_store(&gate, GATE_FREE);
    return result == CRUX_FILE_OK ? CRASH_STORE_DONE : CRASH_STORE_FAILED;
}

bool crux_framework_crash_store_close(void)
{
    const bool waits = !atomic_exchange(&closing, true);

    for (uint32_t waited = 0u;; waited += CLOSE_STEP_MS) {
        if (gate_take(GATE_CLOSED) || atomic_load(&gate) == GATE_CLOSED) {
            return true;
        }
        if (!waits || waited >= CRASH_STORE_CLOSE_MS) {
            return false;
        }
        crux_framework_worker_wait(CLOSE_STEP_MS);
    }
}
