/* SPDX-License-Identifier: Apache-2.0 */
/* The security event store: the drain's sink over Crux File. It runs on the drain thread only, so
 * its state needs no lock, and its buffers are static to keep the drain's stack as it was.
 *
 * Files are events-NNNNNNNNNN.log, numbered modulo 2^32. Every file kept is one of the newest
 * CRUX_SECURITY_EVENT_STORE_FILES numbers. A rotation removes the number that leaves that window
 * before it creates the next one, so a cut between the two leaves fewer files, never more. Renames
 * are not used, because File's rename is not atomic across power loss. */
#include <crux/security_event.h>
#include <crux/security_event_store.h>

#include <stdint.h>
#include <string.h>

#ifndef CRUX_SECURITY_EVENT_STORE_FILE_BYTES
#define CRUX_SECURITY_EVENT_STORE_FILE_BYTES 16384
#endif
#ifndef CRUX_SECURITY_EVENT_STORE_FILES
#define CRUX_SECURITY_EVENT_STORE_FILES 4
#endif

_Static_assert(CRUX_SECURITY_EVENT_STORE_FILE_BYTES >= 1024 &&
                   CRUX_SECURITY_EVENT_STORE_FILE_BYTES <= 1048576,
               "a file holds 1 KiB to 1 MiB, so that it holds several of the longest lines");
_Static_assert(CRUX_SECURITY_EVENT_STORE_FILES >= 2 && CRUX_SECURITY_EVENT_STORE_FILES <= 32,
               "a rotation keeps at least the file before the new one");

#define FILE_BYTES ((uint64_t)CRUX_SECURITY_EVENT_STORE_FILE_BYTES)
#define FILES ((uint32_t)CRUX_SECURITY_EVENT_STORE_FILES)
#define PREFIX "events-"
#define SUFFIX ".log"
#define PREFIX_LENGTH (sizeof(PREFIX) - 1u)
#define DIGITS 10u
#define NAME_LENGTH (PREFIX_LENGTH + DIGITS + sizeof(SUFFIX) - 1u)
/* File's listing needs 64 bytes for a name. */
#define LISTED_SIZE 64u
/* Stale files removed in one open, which bounds the open's time. It is more than a lowered
 * CRUX_SECURITY_EVENT_STORE_FILES (at most 32) leaves. If more remain, the open fails and the next
 * one goes on, so a line is never kept while a stale file is left. */
#define STALE_PER_OPEN 32u

typedef struct {
    crux_file_root_t root;
    crux_file_t *file; /* The newest file, held from a pass's first line to its close. */
    uint32_t newest;
    uint64_t size; /* Of the held file. */
} store_t;

static store_t store;
static char text[CRUX_SECURITY_EVENT_LINE_MAX + 1u];
static char listed[LISTED_SIZE];
static char chunk[64];

static void name_of(uint32_t number, char name[NAME_LENGTH + 1u])
{
    memcpy(name, PREFIX, PREFIX_LENGTH);
    for (size_t index = DIGITS; index > 0u; --index) {
        name[PREFIX_LENGTH + index - 1u] = (char)('0' + (char)(number % 10u));
        number /= 10u;
    }
    memcpy(&name[PREFIX_LENGTH + DIGITS], SUFFIX, sizeof(SUFFIX));
}

/* Only a name that name_of() makes is a store file. */
static bool number_of(const char *name, uint32_t *number)
{
    if (strlen(name) != NAME_LENGTH || memcmp(name, PREFIX, PREFIX_LENGTH) != 0 ||
        memcmp(&name[PREFIX_LENGTH + DIGITS], SUFFIX, sizeof(SUFFIX) - 1u) != 0) {
        return false;
    }
    uint64_t value = 0;
    for (size_t index = 0; index < DIGITS; ++index) {
        char digit = name[PREFIX_LENGTH + index];
        if (digit < '0' || digit > '9') {
            return false;
        }
        value = value * 10u + (uint64_t)(digit - '0');
    }
    if (value > UINT32_MAX) {
        return false;
    }
    *number = (uint32_t)value;
    return true;
}

/* Numbers compare across the wrap, as sequence numbers do. */
/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the order is the comparison. */
static bool number_before(uint32_t left, uint32_t right)
{
    return (int32_t)(left - right) < 0;
}

static bool in_window(uint32_t number)
{
    return store.newest - number < FILES;
}

static void release(void)
{
    if (store.file != NULL) {
        /* Each line was synced, so a close error loses nothing that was reported kept. */
        (void)crux_file_close(&store.file);
    }
}

/* The newest store file in the root, if there is one. */
static crux_file_result_t find_newest(bool *found)
{
    crux_file_dir_t *dir = NULL;
    crux_file_info_t info;
    bool end = false;
    *found = false;
    crux_file_result_t result = crux_file_dir_open(store.root, &dir);
    while (result == CRUX_FILE_OK) {
        result = crux_file_dir_read(dir, listed, sizeof(listed), &info, &end);
        if (result != CRUX_FILE_OK || end) {
            break;
        }
        uint32_t number = 0;
        if (number_of(listed, &number) && (!*found || number_before(store.newest, number))) {
            store.newest = number;
            *found = true;
        }
    }
    if (dir != NULL) {
        crux_file_result_t closed = crux_file_dir_close(&dir);
        result = result == CRUX_FILE_OK ? closed : result;
    }
    return result;
}

/* Finds one store file outside the window and leaves its name in listed. The listing is closed
 * before the caller removes it, because a listing is not a snapshot. */
static crux_file_result_t find_stale(bool *found)
{
    crux_file_dir_t *dir = NULL;
    crux_file_info_t info;
    bool end = false;
    *found = false;
    crux_file_result_t result = crux_file_dir_open(store.root, &dir);
    while (result == CRUX_FILE_OK && !*found) {
        result = crux_file_dir_read(dir, listed, sizeof(listed), &info, &end);
        uint32_t number = 0;
        if (result != CRUX_FILE_OK || end) {
            break;
        }
        *found = number_of(listed, &number) && !in_window(number);
    }
    if (dir != NULL) {
        crux_file_result_t closed = crux_file_dir_close(&dir);
        result = result == CRUX_FILE_OK ? closed : result;
    }
    return result;
}

/* Removes the store files outside the window, up to STALE_PER_OPEN. Succeeds only when none is
 * left, so that a line is kept only within the bound. */
static crux_file_result_t remove_stale(void)
{
    crux_file_result_t result = CRUX_FILE_OK;
    for (unsigned removed = 0; result == CRUX_FILE_OK; ++removed) {
        bool found = false;
        result = find_stale(&found);
        if (result != CRUX_FILE_OK || !found) {
            break;
        }
        if (removed == STALE_PER_OPEN) {
            result = CRUX_FILE_ERR_INVALID_STATE;
            break;
        }
        result = crux_file_remove_at(store.root, listed);
    }
    return result;
}

static crux_file_result_t write_all(const void *data, size_t length)
{
    size_t transferred = 0;
    crux_file_result_t result = crux_file_write(store.file, data, length, &transferred);
    if (result == CRUX_FILE_OK && transferred != length) {
        result = CRUX_FILE_PARTIAL;
    }
    return result == CRUX_FILE_OK ? crux_file_sync(store.file) : result;
}

/* Where the last line of the held file starts: just after its last line feed. */
static crux_file_result_t last_line_start(uint64_t *start)
{
    uint64_t position = 0;
    *start = 0;
    crux_file_result_t result = crux_file_seek(store.file, 0);
    while (result == CRUX_FILE_OK && position < store.size) {
        size_t count = 0;
        uint64_t left = store.size - position;
        size_t want = left < sizeof(chunk) ? (size_t)left : sizeof(chunk);
        result = crux_file_read(store.file, chunk, want, &count);
        if (result == CRUX_FILE_OK && count == 0u) {
            result = CRUX_FILE_ERR_IO; /* The file is shorter than its size said. */
        }
        for (size_t index = 0; result == CRUX_FILE_OK && index < count; ++index) {
            if (chunk[index] == '\n') {
                *start = position + index + 1u;
            }
        }
        position += count;
    }
    return result;
}

/* The framing rule (docs/security-event-contract.md, "File store"): a line is an event only if it
 * ends with a line feed and does not start with '#'. A last line with no line feed was cut, so its
 * first byte becomes '#' and a line feed ends it. The two writes are synced in this order, so a cut
 * between them leaves a line that still has no line feed, which the next open closes again. A file
 * with no room for the line feed keeps the '#' line without one, which a reader skips either way;
 * the next line then starts a new file, so nothing is appended to it. */
static crux_file_result_t close_torn_line(void)
{
    if (store.size == 0u) {
        return CRUX_FILE_OK;
    }
    size_t count = 0;
    crux_file_result_t result = crux_file_seek(store.file, store.size - 1u);
    if (result == CRUX_FILE_OK) {
        result = crux_file_read(store.file, chunk, 1u, &count);
    }
    if (result == CRUX_FILE_OK && count != 1u) {
        result = CRUX_FILE_ERR_IO;
    }
    if (result != CRUX_FILE_OK || chunk[0] == '\n') {
        return result;
    }
    uint64_t start = 0;
    result = last_line_start(&start);
    if (result == CRUX_FILE_OK) {
        result = crux_file_seek(store.file, start);
    }
    if (result == CRUX_FILE_OK) {
        result = write_all("#", 1u);
    }
    if (result != CRUX_FILE_OK || store.size >= FILE_BYTES) {
        return result;
    }
    result = crux_file_seek(store.file, store.size);
    if (result == CRUX_FILE_OK) {
        result = write_all("\n", 1u);
    }
    if (result == CRUX_FILE_OK) {
        store.size += 1u;
    }
    return result;
}

/* Holds the newest file, positioned at its end, or makes the first one. */
static crux_file_result_t open_newest(void)
{
    bool found = false;
    crux_file_result_t result = find_newest(&found);
    if (result == CRUX_FILE_OK && found) {
        result = remove_stale();
    }
    if (result != CRUX_FILE_OK) {
        return result;
    }
    char name[NAME_LENGTH + 1u];
    if (!found) {
        store.newest = 1u;
        store.size = 0u;
        name_of(store.newest, name);
        return crux_file_open_at(store.root, name, CRUX_FILE_CREATE_REPLACE, &store.file);
    }
    name_of(store.newest, name);
    result = crux_file_open_at(store.root, name, CRUX_FILE_READ_WRITE, &store.file);
    if (result == CRUX_FILE_OK) {
        result = crux_file_size(store.file, &store.size);
    }
    if (result == CRUX_FILE_OK) {
        result = close_torn_line();
    }
    if (result == CRUX_FILE_OK) {
        result = crux_file_seek(store.file, store.size);
    }
    return result;
}

/* Starts the next file. The number that leaves the window goes first. */
static crux_file_result_t rotate(void)
{
    char name[NAME_LENGTH + 1u];
    uint32_t next = store.newest + 1u;
    release();
    name_of(next - FILES, name);
    crux_file_result_t result = crux_file_remove_at(store.root, name);
    if (result != CRUX_FILE_OK && result != CRUX_FILE_ERR_NOT_FOUND) {
        return result;
    }
    name_of(next, name);
    result = crux_file_open_at(store.root, name, CRUX_FILE_CREATE_REPLACE, &store.file);
    if (result == CRUX_FILE_OK) {
        store.newest = next;
        store.size = 0u;
    }
    return result;
}

/* After any failure the handle is given up, and the next line opens the files again: File keeps no
 * promise about a handle after an error, and a LittleFS handle keeps its first error. */
static bool store_write(void *context, const char *line, size_t length)
{
    (void)context;
    if (length == 0u || length > CRUX_SECURITY_EVENT_LINE_MAX ||
        memchr(line, '\n', length) != NULL) {
        return false;
    }
    crux_file_result_t result = CRUX_FILE_OK;
    if (store.file == NULL) {
        result = open_newest();
    }
    if (result == CRUX_FILE_OK && store.size > 0u && store.size + length + 1u > FILE_BYTES) {
        result = rotate();
    }
    if (result == CRUX_FILE_OK) {
        memcpy(text, line, length);
        text[length] = '\n';
        result = write_all(text, length + 1u);
    }
    if (result != CRUX_FILE_OK) {
        release();
        return false;
    }
    store.size += length + 1u;
    return true;
}

static void store_close(void *context)
{
    (void)context;
    release();
}

static const crux_security_event_sink_t store_sink = {store_write, store_close, NULL};

crux_status_t crux_security_event_store_attach(crux_file_root_t root)
{
    crux_status_t status = crux_security_event_set_sink(&store_sink);
    if (status == CRUX_OK) {
        /* The drain has not started, so nothing else uses the store. */
        release();
        store.root = root;
        store.newest = 0u;
        store.size = 0u;
    }
    return status;
}
