/* SPDX-License-Identifier: Apache-2.0 */
/* Private to Logging on Zephyr: a message of Zephyr's log as one line with its time, level and
 * source, for the backends that keep records (the file log and the remote syslog output). */
#ifndef CRUX_LOG_MESSAGE_H
#define CRUX_LOG_MESSAGE_H

#include "logging_console_queue.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/logging/log_msg.h>

/* Reads a message that is not less severe than the level. False when it is, or when there is
 * nothing to keep. The text is that of crux_log_stage_finish_line(), and stays until the next call.
 * On Zephyr's log thread only, in a backend's process(), and not after a panic. */
bool crux_log_message_read(struct log_msg *message, uint8_t maximum_level,
                           crux_log_record_t *record, const char **text, size_t *length);

#endif
