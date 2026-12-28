/* SPDX-License-Identifier: Apache-2.0 */
/* The syslog frames, against RFC 5424 (the message) and RFC 5425 (the length in front of it). */
#include "check.h"
#include "syslog_format.h"

#include <crux/logging.h>

#include <stdlib.h>
#include <string.h>

static char frame[CRUX_SYSLOG_FRAME_MAX + 1u];
static const uint8_t host[4] = {192, 0, 2, 17};

static crux_syslog_message_t message(const char *text)
{
    return (crux_syslog_message_t){.up_ms = 81234,
                                   .wall_ms = INT64_C(1766532081234), /* 2025-12-23T23:21:21.234Z */
                                   .host = host,
                                   .source = "crux.network",
                                   .text = text,
                                   .length = strlen(text),
                                   .sequence = 7,
                                   .level = CRUX_LOG_INFO,
                                   .wall_set = true,
                                   .synchronized = true};
}

static size_t format(const crux_syslog_message_t *input)
{
    memset(frame, 0, sizeof(frame));
    return crux_syslog_format(input, crux_realtime_to_utc, frame, sizeof(frame) - 1u);
}

/* The message behind "MSG-LEN SP", after a check of that length. */
static const char *body(const crux_syslog_message_t *input)
{
    size_t length = format(input);
    char *end = NULL;
    unsigned long counted = strtoul(frame, &end, 10);
    CHECK(length > 0u && frame[0] >= '1' && frame[0] <= '9' && *end == ' ');
    if (*end != ' ') {
        return "?";
    }
    CHECK(counted == strlen(end + 1) && counted + (size_t)(end + 1 - frame) == length);
    return end + 1;
}

static bool has(const crux_syslog_message_t *input, const char *part)
{
    return strstr(body(input), part) != NULL;
}

static void test_a_whole_frame(void)
{
    crux_syslog_message_t input = message("link up");
    size_t length = format(&input);
    static const char expected[] =
        "144 <134>1 2025-12-23T23:21:21.234Z 192.0.2.17 crux.network - - "
        "[timeQuality tzKnown=\"1\" isSynced=\"1\"][meta sequenceId=\"7\" sysUpTime=\"8123\"] "
        "link up";
    CHECK(strcmp(frame, expected) == 0);
    CHECK(length == sizeof(expected) - 1u);
}

static void test_priority(void)
{
    static const struct {
        const char *source;
        const char *priority;
        crux_log_level_t level;
    } cases[] = {
        {"app", "<131>1 ", CRUX_LOG_ERROR},
        {"app", "<132>1 ", CRUX_LOG_WARN},
        {"app", "<134>1 ", CRUX_LOG_INFO},
        {"app", "<135>1 ", CRUX_LOG_DEBUG},
        {"crux.security", "<83>1 ", CRUX_LOG_ERROR},
        {"crux.security", "<86>1 ", CRUX_LOG_INFO},
        {"crux.security2", "<134>1 ", CRUX_LOG_INFO},
    };
    for (size_t index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        crux_syslog_message_t input = message("x");
        input.source = cases[index].source;
        input.level = (uint8_t)cases[index].level;
        const char *text = body(&input);
        CHECK(strncmp(text, cases[index].priority, strlen(cases[index].priority)) == 0);
    }
}

static void test_missing_values(void)
{
    crux_syslog_message_t input = message("x");
    input.wall_set = false;
    input.host = NULL;
    input.source = "";
    input.sequence = 0;
    CHECK(strcmp(body(&input), "<134>1 - - - - - [timeQuality tzKnown=\"1\" isSynced=\"0\"]"
                               "[meta sysUpTime=\"8123\"] x") == 0);
}

static void test_time(void)
{
    crux_syslog_message_t input = message("x");
    input.wall_ms = INT64_C(946684800009);
    CHECK(has(&input, " 2000-01-01T00:00:00.009Z "));
    input.synchronized = false;
    CHECK(has(&input, " 2000-01-01T00:00:00.009Z ") && has(&input, "isSynced=\"0\""));
    /* A year that Crux Time cannot convert is no time at all, so not a synchronized one. */
    input.synchronized = true;
    input.wall_ms = INT64_C(946684799999);
    CHECK(has(&input, "<134>1 - 192.0.2.17 ") && has(&input, "isSynced=\"0\""));
    input.wall_ms = -1;
    CHECK(has(&input, "<134>1 - 192.0.2.17 "));
    /* sysUpTime counts hundredths of a second modulo 2^32 (RFC 3418). */
    input.up_ms = UINT64_C(42949672960) + 50u;
    CHECK(has(&input, "sysUpTime=\"5\""));
    /* An image without Crux Time has no conversion. */
    input = message("x");
    CHECK(crux_syslog_format(&input, NULL, frame, sizeof(frame)) > 0u &&
          strstr(frame, "<134>1 - 192.0.2.17 ") != NULL);
}

static void test_app_name(void)
{
    crux_syslog_message_t input = message("x");
    input.source = "a b\n\x7f\xc3]\"";
    CHECK(has(&input, " 192.0.2.17 a?b???]\" - - ["));
    char longest[65];
    memset(longest, 'n', sizeof(longest) - 1u);
    longest[64] = '\0';
    input.source = longest;
    const char *name = strstr(body(&input), " nnn");
    CHECK(name != NULL && strcspn(name + 1, " ") == CRUX_SYSLOG_APP_NAME_MAX);
}

static void test_text(void)
{
    /* No text: the structured data ends the message, with no space (RFC 5424 section 6). */
    crux_syslog_message_t input = message("");
    const char *text = body(&input);
    CHECK(text[strlen(text) - 1u] == ']');
    /* The length counts bytes, and the text is passed on as it is. */
    input = message("caf\xc3\xa9 [x sequenceId=\"9\"] 12 <134>1 -");
    text = body(&input);
    CHECK(strlen(text) > input.length &&
          strcmp(text + strlen(text) - input.length, input.text) == 0);
}

static void test_the_longest_message(void)
{
    static char longest[CRUX_LOG_QUEUE_ENTRY_MAX + 1u];
    memset(longest, 't', sizeof(longest) - 1u);
    crux_syslog_message_t input = message(longest);
    static const uint8_t longest_host[4] = {255, 255, 255, 255};
    char name[CRUX_SYSLOG_APP_NAME_MAX + 1u];
    memset(name, 'n', sizeof(name) - 1u);
    name[sizeof(name) - 1u] = '\0';
    input.host = longest_host;
    input.source = name;
    input.sequence = CRUX_SYSLOG_SEQUENCE_MAX;
    input.up_ms = UINT64_C(42949672959);
    CHECK(has(&input, "sequenceId=\"2147483647\" sysUpTime=\"4294967295\""));
    size_t length = format(&input);
    CHECK(length > 0u && length <= CRUX_SYSLOG_FRAME_MAX);
    /* Whole or not at all. */
    CHECK(crux_syslog_format(&input, crux_realtime_to_utc, frame, length) == length);
    CHECK(crux_syslog_format(&input, crux_realtime_to_utc, frame, length - 1u) == 0u);
    CHECK(crux_syslog_format(&input, crux_realtime_to_utc, frame, 0u) == 0u);
}

int main(void)
{
    test_a_whole_frame();
    test_priority();
    test_missing_values();
    test_time();
    test_app_name();
    test_text();
    test_the_longest_message();
    printf("%u checks, %u failures\n", checks, failures);
    return failures == 0u ? 0 : 1;
}
