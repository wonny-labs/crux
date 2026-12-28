/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file
 * @brief Log messages kept in a bounded set of files, so that they survive a reset.
 *
 * Status: Experimental (ADR-0001 decision 4). A change is listed in the release notes.
 *
 * The file log is a second output of the image's log, next to the console or UART. It takes the
 * messages of Crux Logging, of Zephyr's LOG macros and, where the image logs printk, of printk.
 * They wait in a queue in RAM from the start of the system, and a thread of its own appends them to
 * files in a File root that the composition binds. Logging never waits for a file.
 *
 * It is not an audit log: messages can be dropped, which is counted, and the files are neither
 * signed nor encrypted. What was logged in the last 30 seconds before a power cut can be missing.
 * So can what was logged just before a crash. With CONFIG_CRUX_LOG_FILE_KEEP a reset that keeps
 * that RAM loses only what Zephyr's log thread had not handed over yet, and the oldest of the
 * waiting lines when they are more than the RAM holds. See docs/logging-contract.md.
 *
 * Every function is for thread context, and may be called from any thread but the log thread.
 */
#ifndef CRUX_LOG_FILE_H
#define CRUX_LOG_FILE_H

#include <crux/file.h>
#include <crux/logging.h>
#include <crux/status.h>

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { CRUX_LOG_FILE_START_TEXT_MAX = 128 };

typedef enum {
    CRUX_LOG_FILE_OFF = 0,     /**< Not started, or stopped: messages wait in the queue. Also after
                                    a fatal error, for good. */
    CRUX_LOG_FILE_WAITING = 1, /**< Started. Nothing written yet, or the root or a file is not
                                    available now, such as while a reader has the file open. */
    CRUX_LOG_FILE_RUNNING = 2, /**< The last write succeeded. */
    CRUX_LOG_FILE_FAILED = 3   /**< The last write failed. It is tried again every minute. */
} crux_log_file_state_t;

typedef struct {
    crux_log_file_state_t state;
    crux_file_result_t error;  /**< Why the state is WAITING or FAILED, else CRUX_FILE_OK. */
    uint32_t messages_written; /**< Since the start of the system, modulo 2^32. */
    uint32_t messages_dropped; /**< Lost since the start of the system, saturating. */
    uint32_t queued_bytes;     /**< Of CONFIG_CRUX_LOG_FILE_QUEUE_BYTES. */
    uint32_t progress_age_ms;  /**< Since the writing thread last showed progress, saturating. It
                                    does so at least once a minute, unless a File call hangs. */
} crux_log_file_status_t;

/**
 * Start writing the waiting and all later messages to files in this root.
 *
 * Makes no File call, so the root may still be unbound: messages then wait until it is bound.
 *
 * @param root A File root that the composition binds for these files alone.
 * @param start_text What the first line says about this start, such as the boot count, the image
 * version and the reset cause: NUL-terminated, at most CRUX_LOG_FILE_START_TEXT_MAX bytes, copied.
 * A control byte is written as '?'. NULL is INVALID_ARGUMENT.
 * @retval CRUX_OK Started.
 * @retval CRUX_ERR_INVALID_ARGUMENT start_text is NULL or too long.
 * @retval CRUX_ERR_INVALID_STATE Already started.
 * @retval CRUX_ERR_NOT_READY After a fatal error.
 * @retval CRUX_ERR_NOT_SUPPORTED Not in thread context.
 */
crux_status_t crux_log_file_start(crux_file_root_t root, const char *start_text);

/**
 * Stop writing and leave no file open, for example before the root's files are erased. After a
 * fatal error it makes no File call, so a file can stay open.
 *
 * Waits for a write that is running, for as long as its File calls take. Messages that were not
 * written stay in the queue for a later start. Does nothing when not started.
 *
 * @retval CRUX_OK Stopped.
 * @retval CRUX_ERR_NOT_SUPPORTED Not in thread context.
 */
crux_status_t crux_log_file_stop(void);

/**
 * Erase the lines that a reset would keep, for example together with the files.
 *
 * With CONFIG_CRUX_LOG_FILE_KEEP the lines that no file holds yet are also in RAM that a reset does
 * not clear, and the next start of the system writes them. This erases that RAM, forgets the lines
 * of earlier starts that are not written yet, and keeps no line until the next
 * crux_log_file_start(). It makes no File call and leaves the files and the waiting messages of
 * this start alone. Without that option it does nothing.
 *
 * @retval CRUX_OK No line is kept now.
 * @retval CRUX_ERR_INVALID_STATE Started: call crux_log_file_stop() first.
 * @retval CRUX_ERR_IO The memory could not be written, so earlier lines can still be in it. A later
 * call tries again. It stays so while the driver of that memory is not ready. A caller that also
 * erases other data must go on with it, and report this: a power cycle clears RAM.
 * @retval CRUX_ERR_NOT_READY After a fatal error.
 * @retval CRUX_ERR_NOT_SUPPORTED Not in thread context.
 */
crux_status_t crux_log_file_erase_kept(void);

/**
 * Write what was logged before this call now, for example before a planned restart.
 *
 * It waits for Zephyr's log thread, which hands the messages over, and then for the write. Messages
 * that were dropped or lost before the call are not written; the status counts them. What Zephyr's
 * own full log buffer dropped is counted later, see CONFIG_LOG_FAILURE_REPORT_PERIOD.
 *
 * @param timeout_ms The longest wait. The write goes on after a timeout.
 * @retval CRUX_OK Written and synced, and no loss of a message was reported during the call.
 * @retval CRUX_ERR_TIMEOUT Not finished in time: the log thread still had messages, or the write
 * was still running.
 * @retval CRUX_ERR_IO This write did not succeed. Either a File call failed (state FAILED), or the
 * files are not available now, because the root is not bound, a reader has a file open or no File
 * handle is free (state WAITING). crux_log_file_get_status() gives the File error. Also when
 * messages were dropped or lost during the call (messages_dropped), although the write succeeded.
 * Limit: once messages_dropped has reached 4294967295, where it stays, such a loss no longer shows
 * here.
 * @retval CRUX_ERR_NOT_READY Not started, stopped before the write, or after a fatal error. A call
 * that already waits for a File call that hangs still ends with CRUX_ERR_TIMEOUT after a fatal
 * error.
 * @retval CRUX_ERR_NOT_SUPPORTED Not in thread context.
 */
crux_status_t crux_log_file_sync(uint32_t timeout_ms);

/**
 * Set the least severe level that is written, initially CRUX_LOG_INFO.
 *
 * It is applied when Zephyr's log thread hands a message over, shortly after it was logged. So the
 * last messages before this call can still follow the new level: call crux_log_file_sync() first
 * where that matters. It applies to this output only. It cannot bring back what
 * crux_log_set_level() or a module's own log level leaves out. printk text is CRUX_LOG_INFO.
 *
 * @retval CRUX_OK Set.
 * @retval CRUX_ERR_INVALID_ARGUMENT Not a crux_log_level_t.
 */
crux_status_t crux_log_file_set_level(crux_log_level_t maximum_level);

/**
 * Read the state and the counts.
 *
 * @param[out] out Assigned only on success.
 * @retval CRUX_OK Read.
 * @retval CRUX_ERR_INVALID_ARGUMENT out is NULL.
 */
crux_status_t crux_log_file_get_status(crux_log_file_status_t *out);

#ifdef __cplusplus
}
#endif

#endif
