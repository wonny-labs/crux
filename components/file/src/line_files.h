/* SPDX-License-Identifier: Apache-2.0 */
/* Lines kept in a bounded set of files of one File root. Private: no installed header and no crux::
 * target. Users link the internal library crux_file_lines, so that an image holds the code once.
 * The security event store and the file log are two.
 *
 * Files are <prefix>NNNNNNNNNN.log, numbered modulo 2^32. Every file kept is one of the newest
 * `files` numbers. A rotation removes the number that leaves that window before it creates the next
 * one, so a cut between the two leaves fewer files, never more. Renames are not used, because
 * File's rename is not atomic across power loss.
 *
 * A line is whole only if it ends with a line feed. When the newest file is opened and its last
 * line has none, that line was cut: its first byte becomes '#', and a line feed ends it if the file
 * has room. A reader skips a line that starts with '#', so a user's lines must not start with one.
 * Nothing checks that.
 *
 * There is no lock: one thread at a time uses a crux_file_lines_t. Users with prefixes of their own
 * may share a root. */
#ifndef CRUX_FILE_LINES_H
#define CRUX_FILE_LINES_H

#include <crux/file.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* File's listing needs 64 bytes for a name. */
#define CRUX_FILE_LINES_NAME_SIZE 64u
#define CRUX_FILE_LINES_DIGITS 10u
#define CRUX_FILE_LINES_SUFFIX ".log"
/* The longest prefix whose file names fit. */
#define CRUX_FILE_LINES_PREFIX_MAX                                                                 \
    (CRUX_FILE_LINES_NAME_SIZE - CRUX_FILE_LINES_DIGITS - sizeof(CRUX_FILE_LINES_SUFFIX))

/* Fixed by the user at build time. Nothing checks it at run time. */
typedef struct {
    const char *prefix;  /* 1 to CRUX_FILE_LINES_PREFIX_MAX characters. */
    uint64_t file_bytes; /* A line that would take a file past this starts the next one. */
    /* Files kept, the current one included: 2 to 32. One open removes up to 32 stale files, which
     * covers any lowering of this number. */
    uint32_t files;
    char *text;      /* line_max + 1 bytes, for a line and its line feed. */
    size_t line_max; /* Longest line, without its line feed: below file_bytes. */
    /* true: each line is synced before crux_file_lines_write() returns. false: the lines are synced
     * once, when their file is given up: at a rotation, by crux_file_lines_close() or
     * crux_file_lines_init(), or after a write that failed. */
    bool sync_each_line;
} crux_file_lines_config_t;

/* Zero before the first crux_file_lines_init(). The buffers are here to keep them off the stack. */
typedef struct {
    const crux_file_lines_config_t *config;
    crux_file_root_t root;
    crux_file_t *file; /* The newest file, held from the first line to the close. */
    uint32_t newest;
    uint64_t size;     /* Of the held file. */
    uint32_t unsynced; /* Lines in the held file that no sync has covered. */
    /* Lines that a write accepted and that may be lost, because the sync or the close of their file
     * failed. Counted since the last crux_file_lines_init(), with what that call gave up, and
     * modulo 2^32. Always 0 with sync_each_line. */
    uint32_t lost;
    /* Called when a sync has covered the held lines, before any other File call; or NULL. Set it
     * after crux_file_lines_init(). Not called with sync_each_line. */
    void (*synced)(void *context);
    void *context;
    char name[CRUX_FILE_LINES_NAME_SIZE];
    char chunk[64];
} crux_file_lines_t;

/* Gives up a held file, as crux_file_lines_close() does, and starts over in this root. Makes no
 * other File call, so the root may still be unbound. The config must outlive the files. The result
 * is that of giving up the held file: a failure means that lines that were not synced may be lost.
 * The set starts over in either case. With sync_each_line, or with no held file, it is always
 * CRUX_FILE_OK. */
crux_file_result_t crux_file_lines_init(crux_file_lines_t *files,
                                        const crux_file_lines_config_t *config,
                                        crux_file_root_t root);

/* Appends the line and a line feed to the newest file, which the first call after a close opens.
 * INVALID_ARGUMENT, with no File call, for a line that is empty, longer than line_max or holds a
 * line feed. After any other failure the file is given up and the next line opens the files again;
 * lines that no sync had covered may then be lost. */
crux_file_result_t crux_file_lines_write(crux_file_lines_t *files, const char *line, size_t length);

/* Removes the oldest file, for a volume that is full. NOT_FOUND when no file but the newest is
 * left, which is never removed. INVALID_STATE while a file is held, so close first; a failed write
 * has already given the file up. INVALID_STATE also means that someone has the oldest file open. */
crux_file_result_t crux_file_lines_remove_oldest(crux_file_lines_t *files);

/* Gives up the held file, if there is one. The result matters only for lines that were not synced:
 * with sync_each_line it is always CRUX_FILE_OK. */
crux_file_result_t crux_file_lines_close(crux_file_lines_t *files);

#endif
