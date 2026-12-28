/* SPDX-License-Identifier: Apache-2.0 */
/* The mechanism of line_files.h: numbered files, rotation, stale files and torn lines. */
#include "line_files.h"

#include <string.h>

#define DIGITS CRUX_FILE_LINES_DIGITS
#define SUFFIX CRUX_FILE_LINES_SUFFIX
/* Stale files removed in one open, which bounds the open's time. It is more than a lowered number
 * of files (at most 32) leaves. If more remain, the open fails and the next one goes on, so a line
 * is never kept while a stale file is left. */
#define STALE_PER_OPEN 32u

/* Leaves the name of the file with this number in files->name. */
static void name_of(crux_file_lines_t *files, uint32_t number)
{
    size_t prefix = strlen(files->config->prefix);
    memcpy(files->name, files->config->prefix, prefix);
    for (size_t index = DIGITS; index > 0u; --index) {
        files->name[prefix + index - 1u] = (char)('0' + (char)(number % 10u));
        number /= 10u;
    }
    memcpy(&files->name[prefix + DIGITS], SUFFIX, sizeof(SUFFIX));
}

/* The number of the listed name. Only a name that name_of() makes is one of these files. */
static bool number_of(const crux_file_lines_t *files, uint32_t *number)
{
    const char *name = files->name;
    size_t prefix = strlen(files->config->prefix);
    if (strlen(name) != prefix + DIGITS + sizeof(SUFFIX) - 1u ||
        memcmp(name, files->config->prefix, prefix) != 0 ||
        memcmp(&name[prefix + DIGITS], SUFFIX, sizeof(SUFFIX) - 1u) != 0) {
        return false;
    }
    uint64_t value = 0;
    for (size_t index = 0; index < DIGITS; ++index) {
        char digit = name[prefix + index];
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

static bool in_window(const crux_file_lines_t *files, uint32_t number)
{
    return files->newest - number < files->config->files;
}

static crux_file_result_t release(crux_file_lines_t *files)
{
    if (files->file == NULL) {
        return CRUX_FILE_OK;
    }
    if (files->unsynced == 0u) {
        /* Each line was synced, so a close error loses nothing that was reported kept. */
        (void)crux_file_close(&files->file);
        return CRUX_FILE_OK;
    }
    uint32_t lines = files->unsynced;
    files->unsynced = 0u;
    crux_file_result_t result = crux_file_sync(files->file);
    if (result == CRUX_FILE_OK && files->synced != NULL) {
        files->synced(files->context);
    }
    crux_file_result_t closed = crux_file_close(&files->file);
    result = result == CRUX_FILE_OK ? closed : result;
    if (result != CRUX_FILE_OK) {
        files->lost += lines;
    }
    return result;
}

/* The newest file in the root, if there is one, and the number of the oldest. */
static crux_file_result_t find_newest(crux_file_lines_t *files, uint32_t *oldest, bool *found)
{
    crux_file_dir_t *dir = NULL;
    crux_file_info_t info;
    bool end = false;
    *found = false;
    crux_file_result_t result = crux_file_dir_open(files->root, &dir);
    while (result == CRUX_FILE_OK) {
        result = crux_file_dir_read(dir, files->name, sizeof(files->name), &info, &end);
        if (result != CRUX_FILE_OK || end) {
            break;
        }
        uint32_t number = 0;
        if (!number_of(files, &number)) {
            continue;
        }
        if (!*found || number_before(files->newest, number)) {
            files->newest = number;
        }
        if (!*found || number_before(number, *oldest)) {
            *oldest = number;
        }
        *found = true;
    }
    if (dir != NULL) {
        crux_file_result_t closed = crux_file_dir_close(&dir);
        result = result == CRUX_FILE_OK ? closed : result;
    }
    return result;
}

/* Finds one file outside the window and leaves its name in files->name. The listing is closed
 * before the caller removes it, because a listing is not a snapshot. */
static crux_file_result_t find_stale(crux_file_lines_t *files, bool *found)
{
    crux_file_dir_t *dir = NULL;
    crux_file_info_t info;
    bool end = false;
    *found = false;
    crux_file_result_t result = crux_file_dir_open(files->root, &dir);
    while (result == CRUX_FILE_OK && !*found) {
        result = crux_file_dir_read(dir, files->name, sizeof(files->name), &info, &end);
        uint32_t number = 0;
        if (result != CRUX_FILE_OK || end) {
            break;
        }
        *found = number_of(files, &number) && !in_window(files, number);
    }
    if (dir != NULL) {
        crux_file_result_t closed = crux_file_dir_close(&dir);
        result = result == CRUX_FILE_OK ? closed : result;
    }
    return result;
}

/* Removes the files outside the window, up to STALE_PER_OPEN. Succeeds only when none is
 * left, so that a line is kept only within the bound. */
static crux_file_result_t remove_stale(crux_file_lines_t *files)
{
    crux_file_result_t result = CRUX_FILE_OK;
    for (unsigned removed = 0; result == CRUX_FILE_OK; ++removed) {
        bool found = false;
        result = find_stale(files, &found);
        if (result != CRUX_FILE_OK || !found) {
            break;
        }
        if (removed == STALE_PER_OPEN) {
            result = CRUX_FILE_ERR_INVALID_STATE;
            break;
        }
        result = crux_file_remove_at(files->root, files->name);
    }
    return result;
}

static crux_file_result_t write_all(crux_file_lines_t *files, const void *data, size_t length,
                                    bool sync)
{
    size_t transferred = 0;
    crux_file_result_t result = crux_file_write(files->file, data, length, &transferred);
    if (result == CRUX_FILE_OK && transferred != length) {
        result = CRUX_FILE_PARTIAL;
    }
    if (result != CRUX_FILE_OK) {
        return result;
    }
    if (!sync) {
        files->unsynced += 1u;
        return CRUX_FILE_OK;
    }
    return crux_file_sync(files->file);
}

/* Where the last line of the held file starts: just after its last line feed. */
static crux_file_result_t last_line_start(crux_file_lines_t *files, uint64_t *start)
{
    uint64_t position = 0;
    *start = 0;
    crux_file_result_t result = crux_file_seek(files->file, 0);
    while (result == CRUX_FILE_OK && position < files->size) {
        size_t count = 0;
        uint64_t left = files->size - position;
        size_t want = left < sizeof(files->chunk) ? (size_t)left : sizeof(files->chunk);
        result = crux_file_read(files->file, files->chunk, want, &count);
        if (result == CRUX_FILE_OK && count == 0u) {
            result = CRUX_FILE_ERR_IO; /* The file is shorter than its size said. */
        }
        for (size_t index = 0; result == CRUX_FILE_OK && index < count; ++index) {
            if (files->chunk[index] == '\n') {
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
static crux_file_result_t close_torn_line(crux_file_lines_t *files)
{
    if (files->size == 0u) {
        return CRUX_FILE_OK;
    }
    size_t count = 0;
    crux_file_result_t result = crux_file_seek(files->file, files->size - 1u);
    if (result == CRUX_FILE_OK) {
        result = crux_file_read(files->file, files->chunk, 1u, &count);
    }
    if (result == CRUX_FILE_OK && count != 1u) {
        result = CRUX_FILE_ERR_IO;
    }
    if (result != CRUX_FILE_OK || files->chunk[0] == '\n') {
        return result;
    }
    uint64_t start = 0;
    result = last_line_start(files, &start);
    if (result == CRUX_FILE_OK) {
        result = crux_file_seek(files->file, start);
    }
    if (result == CRUX_FILE_OK) {
        result = write_all(files, "#", 1u, true);
    }
    if (result != CRUX_FILE_OK || files->size >= files->config->file_bytes) {
        return result;
    }
    result = crux_file_seek(files->file, files->size);
    if (result == CRUX_FILE_OK) {
        result = write_all(files, "\n", 1u, true);
    }
    if (result == CRUX_FILE_OK) {
        files->size += 1u;
    }
    return result;
}

/* Holds the newest file, positioned at its end, or makes the first one. */
static crux_file_result_t open_newest(crux_file_lines_t *files)
{
    bool found = false;
    uint32_t oldest = 0;
    crux_file_result_t result = find_newest(files, &oldest, &found);
    if (result == CRUX_FILE_OK && found) {
        result = remove_stale(files);
    }
    if (result != CRUX_FILE_OK) {
        return result;
    }
    if (!found) {
        files->newest = 1u;
        files->size = 0u;
        name_of(files, files->newest);
        return crux_file_open_at(files->root, files->name, CRUX_FILE_CREATE_REPLACE, &files->file);
    }
    name_of(files, files->newest);
    result = crux_file_open_at(files->root, files->name, CRUX_FILE_READ_WRITE, &files->file);
    if (result == CRUX_FILE_OK) {
        result = crux_file_size(files->file, &files->size);
    }
    if (result == CRUX_FILE_OK) {
        result = close_torn_line(files);
    }
    if (result == CRUX_FILE_OK) {
        result = crux_file_seek(files->file, files->size);
    }
    return result;
}

/* Starts the next file. The number that leaves the window goes first. */
static crux_file_result_t rotate(crux_file_lines_t *files)
{
    uint32_t next = files->newest + 1u;
    crux_file_result_t result = release(files);
    if (result != CRUX_FILE_OK) {
        return result;
    }
    name_of(files, next - files->config->files);
    result = crux_file_remove_at(files->root, files->name);
    if (result != CRUX_FILE_OK && result != CRUX_FILE_ERR_NOT_FOUND) {
        return result;
    }
    name_of(files, next);
    result = crux_file_open_at(files->root, files->name, CRUX_FILE_CREATE_REPLACE, &files->file);
    if (result == CRUX_FILE_OK) {
        files->newest = next;
        files->size = 0u;
    }
    return result;
}

/* After any failure the handle is given up, and the next line opens the files again: File keeps no
 * promise about a handle after an error, and a LittleFS handle keeps its first error. */
crux_file_result_t crux_file_lines_write(crux_file_lines_t *files, const char *line, size_t length)
{
    const crux_file_lines_config_t *config = files->config;
    if (length == 0u || length > config->line_max || memchr(line, '\n', length) != NULL) {
        return CRUX_FILE_ERR_INVALID_ARGUMENT;
    }
    crux_file_result_t result = CRUX_FILE_OK;
    if (files->file == NULL) {
        result = open_newest(files);
    }
    if (result == CRUX_FILE_OK && files->size > 0u &&
        files->size + length + 1u > config->file_bytes) {
        result = rotate(files);
    }
    if (result == CRUX_FILE_OK) {
        memcpy(config->text, line, length);
        config->text[length] = '\n';
        result = write_all(files, config->text, length + 1u, config->sync_each_line);
    }
    if (result != CRUX_FILE_OK) {
        (void)release(files);
        return result;
    }
    files->size += length + 1u;
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_lines_close(crux_file_lines_t *files)
{
    return release(files);
}

crux_file_result_t crux_file_lines_init(crux_file_lines_t *files,
                                        const crux_file_lines_config_t *config,
                                        crux_file_root_t root)
{
    files->lost = 0u;
    crux_file_result_t result = release(files);
    files->config = config;
    files->root = root;
    files->newest = 0u;
    files->size = 0u;
    files->synced = NULL;
    files->context = NULL;
    return result;
}

crux_file_result_t crux_file_lines_remove_oldest(crux_file_lines_t *files)
{
    if (files->file != NULL) {
        return CRUX_FILE_ERR_INVALID_STATE;
    }
    bool found = false;
    uint32_t oldest = 0;
    crux_file_result_t result = find_newest(files, &oldest, &found);
    if (result != CRUX_FILE_OK) {
        return result;
    }
    if (!found || oldest == files->newest) {
        return CRUX_FILE_ERR_NOT_FOUND;
    }
    name_of(files, oldest);
    return crux_file_remove_at(files->root, files->name);
}
