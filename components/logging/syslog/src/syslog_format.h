/* SPDX-License-Identifier: Apache-2.0 */
/* Private to the remote syslog output: one message in the format of RFC 5424, in the framing of
 * RFC 5425. Portable and without state. */
#ifndef CRUX_SYSLOG_FORMAT_H
#define CRUX_SYSLOG_FORMAT_H

#include "logging_console_queue.h"

#include <crux/time_calendar.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The source of the lines of security events (docs/logging-contract.md). They get a facility of
 * their own. */
#define CRUX_SYSLOG_SECURITY_SOURCE "crux.security"
/* RFC 5424 section 6: the longest APP-NAME. A longer source is cut. */
#define CRUX_SYSLOG_APP_NAME_MAX 48u
/* RFC 5424 section 7.3.1: after this number comes 1. */
#define CRUX_SYSLOG_SEQUENCE_MAX 2147483647u
/* Enough for any message with a text of CRUX_LOG_QUEUE_ENTRY_MAX bytes. RFC 5425 section 4.3.1: a
 * receiver takes at least 2048. */
#define CRUX_SYSLOG_FRAME_MAX 784u

typedef struct {
    uint64_t up_ms;      /* When it was logged, since the start of the system. */
    int64_t wall_ms;     /* The same moment since 1970 in UTC, when wall_set. */
    const uint8_t *host; /* The device's four-byte IPv4 address, or NULL. */
    const char *source;  /* The log source. */
    const char *text;    /* Without control bytes, as crux_log_stage_finish_line() leaves it. */
    size_t length;       /* Of the text. */
    uint32_t sequence;   /* 1 to CRUX_SYSLOG_SEQUENCE_MAX, or 0 for a message without a number. */
    uint8_t level;       /* A crux_log_level_t. */
    bool wall_set;
    bool synchronized; /* The clock follows a time source. */
} crux_syslog_message_t;

/* crux_realtime_to_utc(), or NULL in an image without Crux Time. */
typedef crux_status_t (*crux_syslog_to_utc_t)(crux_realtime_t time, crux_datetime_t *utc);

/* Writes the frame and returns its length, or 0 when it does not fit. */
size_t crux_syslog_format(const crux_syslog_message_t *message, crux_syslog_to_utc_t to_utc,
                          char *frame, size_t capacity);

#endif
