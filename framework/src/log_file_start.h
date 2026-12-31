/* SPDX-License-Identifier: Apache-2.0 */
#ifndef LOG_FILE_START_H
#define LOG_FILE_START_H

/*
 * Crux's file log in the framework (CONFIG_CRUX_FRAMEWORK_LOG_FILE): whether it runs, its two
 * settings, its files and its end before a factory reset. ISO C and the public Crux headers only,
 * so host tests run it against fakes. The commands over it are in log_file_commands.h.
 *
 * Order, on the start function's thread: crux_framework_log_file_start() after the core part, which
 * bound STORAGE_PORT_LOGS_ROOT, and before the application's init; crux_framework_log_file_table()
 * before the configuration service starts. No failure here refuses a step or the start: the device
 * then runs without log files, and the log and "log status" say why.
 */

#include <crux/config_service.h>
#include <crux/log_file.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* What the first line of a start says about the boot. */
typedef struct {
    uint32_t boot_counter;    /* of the safe mode decision; a stable period sets it back */
    const char *image;        /* CRUX_FRAMEWORK_IMAGE_ID_TEXT: two commits and a hash, with '-' */
    const char *version;      /* of a signed image, or NULL */
    uint32_t reset_causes;    /* CRUX_RESET_CAUSE_* bits; 0 when they are not known */
    uint64_t other_max_bytes; /* what everything else on the volume may take: the limits of the
                                 other roots, and a reserve for settings, accounts and the file
                                 system itself */
} log_file_boot_t;

/* The two settings, saved with the configuration. No role holds the permission of their entries:
 * the log commands change them, and the configuration commands do not show them. */
#define LOG_FILE_KEY_ENABLED "log.file.enabled"
#define LOG_FILE_KEY_LEVEL "log.file.level"
#define LOG_FILE_PERMISSION_PRIVATE "log.private"
#define LOG_FILE_SETTINGS 2u

/* Load the settings and start the file log, unless it is turned off or the volume has no room for
 * it. Without a volume (false) it stays off for this boot. Once. */
void crux_framework_log_file_start(const log_file_boot_t *boot, bool volume);

/* The two settings, then the entries given, for crux_config_service_start(). Borrowed for the
 * program's life. The settings come first, because a save stops at its first failure. More entries
 * than the service takes give false, and nothing of them. */
bool crux_framework_log_file_table(const crux_config_service_entry_t *others, size_t count,
                                   const crux_config_service_entry_t **table, size_t *table_count);

typedef enum {
    LOG_FILE_DONE = 0,
    LOG_FILE_BUSY,      /* another change runs, or a factory reset has begun: nothing changed */
    LOG_FILE_FAILED,    /* the configuration refused it, or the files or the file log did */
    LOG_FILE_NOT_SAVED, /* changed for this boot, but not saved: a restart brings the old value */
    LOG_FILE_INCOMPLETE /* a clear left files, or did not see the end of them */
} log_file_result_t;

/* The changes of an operator, on a thread that may wait on storage: each waits for a running write
 * of the file log, without a limit when the volume hangs. The caller has checked the permission. */
log_file_result_t crux_framework_log_file_enable(bool enabled);
log_file_result_t crux_framework_log_file_level(crux_log_level_t level);

/* What a clear did with the files. */
typedef struct {
    unsigned int removed;
    unsigned int left;
} log_file_cleared_t;

/* Remove the log files, and go on with a new one when the file log runs. A file that a reader has
 * open stays. One call removes 64 files at most, more than the file log keeps. The counts are
 * always set. */
log_file_result_t crux_framework_log_file_clear(log_file_cleared_t *cleared);

typedef struct {
    bool enabled;           /* the setting */
    crux_log_level_t level; /* the setting */
    const char *obstacle;   /* why it cannot run in this boot although it is on, or NULL */
    crux_log_file_status_t log;
} log_file_state_t;

/* Copies values. It never waits, also while the volume hangs. Any thread. */
void crux_framework_log_file_state(log_file_state_t *state);

/* Before a factory reset removes the files: stop the file log for good in this boot. False when a
 * change of an operator runs or when a write has not ended after this long; the caller then removes
 * nothing. The caller erases the lines that a reset keeps (crux_log_file_erase_kept()). A starting
 * value, not measured on a target. */
#define LOG_FILE_CLOSE_MS 5000u
bool crux_framework_log_file_close(void);

/* Before a planned reset, and before an operator's off: write what waits, for at most this long.
 * After a close it does nothing. */
#define LOG_FILE_SYNC_MS 500u
void crux_framework_log_file_sync(void);

#endif
