/* GET /api/v1/events (Issue #110, decision S7): pages of the security event ring by cursor. A
 * composition that links crux::security_event names this source to crux_web_routes(), and a
 * composition that does not leaves it out, so that it has no events route at all.
 *
 * The route has the permission events.read as its access class, which the core enforces before the
 * handler and records as a denial, so it is not on the list of session-only routes. Each read
 * checks the same permission again. The handler adds no rule of its own beyond the query: it copies
 * what the reads return, in the order of the ring, and translates a refusal.
 *
 * The handler runs on the server thread. It never waits on storage, a socket or the drain: each
 * read takes the ring lock for one copy, 10 ms at most by default, and an emit is never held up by
 * more than that copy. A page ends at the end of the ring or when the next record does not fit the
 * response, and `next` then names that record, so a client that follows `next` loses nothing that
 * the ring still holds. */
#include "crux_web_adapter.h"

#include <crux/security_event.h>
#include <crux/web.h>

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* The core's response buffer, CRUX_WEB_RESPONSE_MAX. A larger body is refused by crux_web_respond.
 * The route scan refuses a CRUX_WEB_ macro defined in a route source, so the name is local. */
#define BODY_MAX 4096u
/* The longest record is about 340 bytes, with every field at its bound. */
#define RECORD_MAX 512u
/* The end of a page, `],"next":4294967295,"more":false}`, is at most this long. */
#define TAIL_MAX 40u
/* `cursor=` and ten digits, and room to see that a longer query is too long. */
#define QUERY_MAX 32u

typedef struct {
    char *data;
    size_t capacity;
    size_t used;
    bool overflow;
} writer_t;

static void put(writer_t *writer, const char *text, size_t length)
{
    if (writer->overflow || length > writer->capacity - writer->used) {
        writer->overflow = true;
        return;
    }
    memcpy(writer->data + writer->used, text, length);
    writer->used += length;
}

static void put_text(writer_t *writer, const char *text)
{
    put(writer, text, strlen(text));
}

static void put_u64(writer_t *writer, uint64_t value)
{
    char digits[21];
    size_t position = sizeof(digits);

    do {
        digits[--position] = (char)('0' + (char)(value % 10u));
        value /= 10u;
    } while (value != 0u);
    put(writer, &digits[position], sizeof(digits) - position);
}

static void put_hex(writer_t *writer, unsigned value)
{
    static const char digits[] = "0123456789abcdef";
    char text[4];
    size_t position = sizeof(text);

    do {
        text[--position] = digits[value & 0xFu];
        value >>= 4u;
    } while (value != 0u);
    put(writer, &text[position], sizeof(text) - position);
}

/* A JSON string. The event core holds names, users and subjects to character rules that need no
 * escape, so this escapes only to stay correct if a rule ever widens. */
static void put_string(writer_t *writer, const char *text)
{
    static const char digits[] = "0123456789abcdef";

    put_text(writer, "\"");
    for (const char *cursor = text; *cursor != '\0'; ++cursor) {
        unsigned char byte = (unsigned char)*cursor;

        if (byte == '"' || byte == '\\') {
            char escaped[2] = {'\\', (char)byte};
            put(writer, escaped, sizeof(escaped));
        } else if (byte < 0x20u) {
            char escaped[6] = {'\\', 'u', '0', '0', digits[byte >> 4u], digits[byte & 0xFu]};
            put(writer, escaped, sizeof(escaped));
        } else {
            put(writer, cursor, 1u);
        }
    }
    put_text(writer, "\"");
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a member name, then its value, as JSON
static void put_member(writer_t *writer, const char *name, const char *value)
{
    put_text(writer, ",\"");
    put_text(writer, name);
    put_text(writer, "\":");
    put_string(writer, value);
}

static const char *result_text(crux_security_event_result_t result)
{
    switch (result) {
    case CRUX_SECURITY_EVENT_OK:
        return "ok";
    case CRUX_SECURITY_EVENT_DENIED:
        return "denied";
    case CRUX_SECURITY_EVENT_DELAYED:
        return "delayed";
    case CRUX_SECURITY_EVENT_BUSY:
        return "busy";
    case CRUX_SECURITY_EVENT_LIMIT:
        return "limit";
    case CRUX_SECURITY_EVENT_INVALID:
        return "invalid";
    case CRUX_SECURITY_EVENT_FAILED:
    default:
        return "failed";
    }
}

static const char *clock_text(crux_security_event_clock_t clock)
{
    switch (clock) {
    case CRUX_SECURITY_EVENT_CLOCK_UNKNOWN:
        return "unknown";
    case CRUX_SECURITY_EVENT_CLOCK_RTC:
        return "rtc";
    case CRUX_SECURITY_EVENT_CLOCK_MANUAL:
        return "manual";
    case CRUX_SECURITY_EVENT_CLOCK_EXTERNAL:
        return "external";
    case CRUX_SECURITY_EVENT_CLOCK_NONE:
    default:
        return "none";
    }
}

static const char *channel_text(uint8_t channel)
{
    switch (channel) {
    case 1:
        return "serial";
    case 2:
        return "web";
    case 3:
        return "ssh";
    default:
        return NULL;
    }
}

/* The source as the log line prints it: an IPv4 address, or an IPv6 /64 prefix. */
static void put_source(writer_t *writer, const crux_security_event_record_t *record)
{
    put_text(writer, ",\"source\":\"");
    if (record->source_length == 4u) {
        for (size_t index = 0; index < 4u; ++index) {
            if (index != 0u) {
                put_text(writer, ".");
            }
            put_u64(writer, record->source[index]);
        }
    } else {
        for (size_t index = 0; index < 8u; index += 2u) {
            if (index != 0u) {
                put_text(writer, ":");
            }
            put_hex(writer, ((unsigned)record->source[index] << 8u) | record->source[index + 1u]);
        }
        put_text(writer, "::/64");
    }
    put_text(writer, "\"");
}

/* One record. An empty field is left out, as in the log line. 64-bit values are decimal text,
 * because a JSON number loses precision above 2^53 in a browser. */
static void put_record(writer_t *writer, const crux_security_event_record_t *record)
{
    const char *channel = channel_text(record->channel);

    put_text(writer, "{\"seq\":");
    put_u64(writer, record->sequence);
    put_member(writer, "event", crux_security_event_name(record->id));
    put_member(writer, "result", result_text(record->result));
    if (!record->no_uptime) {
        put_text(writer, ",\"uptime_ms\":\"");
        put_u64(writer, record->uptime_ms);
        put_text(writer, "\"");
    }
    put_member(writer, "clock", clock_text(record->clock));
    if (record->clock != CRUX_SECURITY_EVENT_CLOCK_NONE && record->wall_s >= 0) {
        put_text(writer, ",\"wall_s\":\"");
        put_u64(writer, (uint64_t)record->wall_s);
        put_text(writer, "\"");
    }
    if (channel != NULL) {
        put_member(writer, "channel", channel);
    }
    if (record->source_length == 4u || record->source_length == 8u) {
        put_source(writer, record);
    }
    if (record->user[0] != '\0') {
        put_member(writer, "user", record->user);
    }
    if (record->subject[0] != '\0') {
        put_member(writer, "subject", record->subject);
    }
    if (record->subject_truncated) {
        put_text(writer, ",\"subject_truncated\":true");
    }
    put_text(writer, "}");
}

/* The query is empty, or `cursor=` and one to ten digits for a number up to 4294967295. Anything
 * else, including another parameter, a sign or an encoded digit, is refused. */
static bool parse_cursor(const crux_web_request_t *request, uint32_t *cursor)
{
    static const char prefix[] = "cursor=";
    char query[QUERY_MAX];
    uint64_t value = 0u;
    size_t digits;

    if (crux_web_query(request, query, sizeof(query)) != CRUX_WEB_OK) {
        return false;
    }
    if (query[0] == '\0') {
        *cursor = 0u;
        return true;
    }
    if (strncmp(query, prefix, sizeof(prefix) - 1u) != 0) {
        return false;
    }
    digits = strlen(query) - (sizeof(prefix) - 1u);
    if (digits == 0u || digits > 10u) {
        return false;
    }
    for (const char *at = query + sizeof(prefix) - 1u; *at != '\0'; ++at) {
        if (*at < '0' || *at > '9') {
            return false;
        }
        value = value * 10u + (uint64_t)(*at - '0');
    }
    if (value > UINT32_MAX) {
        return false;
    }
    *cursor = (uint32_t)value;
    return true;
}

static crux_web_result_t respond_failure(crux_web_request_t *request,
                                         crux_security_event_read_result_t result)
{
    switch (result) {
    case CRUX_SECURITY_READ_ERR_SESSION_INVALID:
        return crux_web_respond_error(request, 401, "unauthorized");
    case CRUX_SECURITY_READ_ERR_DENIED:
        return crux_web_respond_error(request, 403, "permission_denied");
    case CRUX_SECURITY_READ_OK:
    case CRUX_SECURITY_READ_END:
    case CRUX_SECURITY_READ_ERR_INVALID_ARGUMENT:
    case CRUX_SECURITY_READ_ERR_NOT_READY:
    default:
        return crux_web_respond_error(request, 503, "not_ready");
    }
}

static crux_web_result_t on_events_get(crux_web_request_t *request, crux_access_session_t session,
                                       void *context)
{
    /* Static, because the server thread's stack is small and only that thread runs handlers. */
    static char body[BODY_MAX];
    static char item[RECORD_MAX];
    writer_t page = {body, sizeof(body) - TAIL_MAX, 0u, false};
    crux_security_event_record_t record;
    crux_security_event_read_result_t result;
    uint32_t cursor;
    uint32_t next;
    bool more = false;
    size_t records = 0u;

    (void)context;
    if (!parse_cursor(request, &cursor)) {
        return crux_web_respond_error(request, 400, "bad_request");
    }
    next = cursor;
    put_text(&page, "{\"events\":[");
    for (;;) {
        writer_t one = {item, sizeof(item), 0u, false};

        result = crux_security_event_read(session, &cursor, &record);
        if (result == CRUX_SECURITY_READ_END) {
            break;
        }
        if (result != CRUX_SECURITY_READ_OK) {
            return respond_failure(request, result);
        }
        if (records != 0u) {
            put_text(&one, ",");
        }
        put_record(&one, &record);
        if (one.overflow) {
            return crux_web_respond_error(request, 503, "not_ready");
        }
        if (one.used > page.capacity - page.used) {
            /* The next page starts with this record. */
            if (records == 0u) {
                return crux_web_respond_error(request, 503, "not_ready");
            }
            next = record.sequence;
            more = true;
            break;
        }
        put(&page, one.data, one.used);
        next = cursor;
        ++records;
    }
    page.capacity = sizeof(body);
    put_text(&page, "],\"next\":");
    put_u64(&page, next);
    put_text(&page, more ? ",\"more\":true}" : ",\"more\":false}");
    if (page.overflow ||
        crux_web_respond(request, 200, NULL, page.data, page.used) != CRUX_WEB_OK) {
        return crux_web_respond_error(request, 503, "not_ready");
    }
    return CRUX_WEB_OK;
}

/* The generator reads the access class as a literal, which is the value of
 * CRUX_SECURITY_EVENT_PERMISSION_READ, and the suites show it. */
CRUX_WEB_ROUTE(mgmt_events_get, "/api/v1/events", CRUX_WEB_GET, "events.read", on_events_get, NULL);
