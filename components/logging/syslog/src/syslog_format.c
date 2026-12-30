/* SPDX-License-Identifier: Apache-2.0 */
/* The frames of syslog_format.h. */
#include "syslog_format.h"

#include <crux/logging.h>

#include <stdio.h>
#include <string.h>

/* RFC 5424 section 6.2.1. */
#define FACILITY_SECURITY 10u
#define FACILITY_LOCAL0 16u

#define TIME_BYTES sizeof("YYYY-MM-DDThh:mm:ss.sssZ")
#define HOST_BYTES sizeof("255.255.255.255")
#define SEQUENCE_BYTES sizeof("sequenceId=\"2147483647\" ")
#define HEADER_BYTES                                                                               \
    (sizeof("<191>1      - - [timeQuality tzKnown=\"1\" isSynced=\"1\"]"                           \
            "[meta sysUpTime=\"4294967295\"]") +                                                   \
     TIME_BYTES + HOST_BYTES + CRUX_SYSLOG_APP_NAME_MAX + SEQUENCE_BYTES)
/* "MSG-LEN SP" of a message below 1000 bytes. */
#define COUNT_BYTES sizeof("999 ")

_Static_assert(CRUX_SYSLOG_FRAME_MAX >= COUNT_BYTES + HEADER_BYTES + 1u + CRUX_LOG_QUEUE_ENTRY_MAX,
               "the longest message must fit its frame");
_Static_assert(CRUX_SYSLOG_FRAME_MAX < 1000u, "MSG-LEN has three digits at most");

static unsigned severity(uint8_t level)
{
    switch (level) {
    case CRUX_LOG_ERROR:
        return 3u;
    case CRUX_LOG_WARN:
        return 4u;
    case CRUX_LOG_INFO:
        return 6u;
    default:
        return 7u;
    }
}

/* False, with the value for "none", where there is no time to show. */
static bool put_time(const crux_syslog_message_t *message, crux_syslog_to_utc_t to_utc,
                     char out[TIME_BYTES])
{
    crux_datetime_t utc;
    out[0] = '-';
    out[1] = '\0';
    if (!message->wall_set || message->wall_ms < 0 || to_utc == NULL) {
        return false;
    }
    unsigned milliseconds = (unsigned)(message->wall_ms % 1000);
    if (to_utc((crux_realtime_t){.seconds = message->wall_ms / 1000}, &utc) != CRUX_OK) {
        return false;
    }
    int length = snprintf(out, TIME_BYTES, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
                          (unsigned)utc.year % 10000u, (unsigned)utc.month % 100u,
                          (unsigned)utc.day % 100u, (unsigned)utc.hour % 100u,
                          (unsigned)utc.minute % 100u, (unsigned)utc.second % 100u, milliseconds);
    return length > 0;
}

/* The source in the characters of a header field, so that it cannot end the field. */
static void put_app_name(const char *source, char out[CRUX_SYSLOG_APP_NAME_MAX + 1u])
{
    size_t length = 0;
    for (; length < CRUX_SYSLOG_APP_NAME_MAX && source[length] != '\0'; ++length) {
        unsigned char byte = (unsigned char)source[length];
        out[length] = '?';
        if (byte > 0x20u && byte < 0x7Fu) {
            out[length] = source[length];
        }
    }
    if (length == 0u) {
        out[0] = '-';
        length = 1u;
    }
    out[length] = '\0';
}

size_t crux_syslog_format(const crux_syslog_message_t *message, crux_syslog_to_utc_t to_utc,
                          char *frame, size_t capacity)
{
    char time[TIME_BYTES];
    char host[HOST_BYTES] = "-";
    char app_name[CRUX_SYSLOG_APP_NAME_MAX + 1u];
    char sequence[SEQUENCE_BYTES] = "";
    char header[HEADER_BYTES];
    char count[COUNT_BYTES];

    unsigned facility = strcmp(message->source, CRUX_SYSLOG_SECURITY_SOURCE) == 0
                            ? FACILITY_SECURITY
                            : FACILITY_LOCAL0;
    bool timed = put_time(message, to_utc, time);
    put_app_name(message->source, app_name);
    if (message->host != NULL) {
        (void)snprintf(host, sizeof(host), "%u.%u.%u.%u", message->host[0], message->host[1],
                       message->host[2], message->host[3]);
    }
    if (message->sequence != 0u) {
        (void)snprintf(sequence, sizeof(sequence), "sequenceId=\"%lu\" ",
                       (unsigned long)message->sequence);
    }
    int header_length = snprintf(header, sizeof(header),
                                 "<%u>1 %s %s %s - - [timeQuality tzKnown=\"1\" isSynced=\"%u\"]"
                                 "[meta %ssysUpTime=\"%lu\"]",
                                 (facility * 8u) + severity(message->level), time, host, app_name,
                                 timed && message->synchronized ? 1u : 0u, sequence,
                                 (unsigned long)(uint32_t)(message->up_ms / 10u));
    if (header_length <= 0 || (size_t)header_length >= sizeof(header) ||
        message->length > CRUX_LOG_QUEUE_ENTRY_MAX) {
        return 0;
    }
    size_t used = (size_t)header_length;
    size_t length = used + (message->length > 0u ? 1u + message->length : 0u);
    int count_length = snprintf(count, sizeof(count), "%u ", (unsigned)length);
    if (count_length <= 0 || (size_t)count_length >= sizeof(count) ||
        capacity < (size_t)count_length + length) {
        return 0;
    }
    memcpy(frame, count, (size_t)count_length);
    frame += count_length;
    memcpy(frame, header, used);
    if (message->length > 0u) {
        frame[used] = ' ';
        memcpy(&frame[used + 1u], message->text, message->length);
    }
    return (size_t)count_length + length;
}
