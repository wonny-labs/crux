/* SPDX-License-Identifier: Apache-2.0 */
/* The decisions of log_file_core.h. */
#include "log_file_core.h"

#include <string.h>

#define OWN_SOURCE "crux_log_file"
#define DIGITS_MAX 20u

_Static_assert(CRUX_LOG_FILE_PREFIX_MAX >= sizeof("up= wall=YYYY-MM-DDThh:mm:ss.sssZ inf : ") +
                                               (size_t)DIGITS_MAX + CRUX_LOG_FILE_SOURCE_MAX,
               "the longest start of a line must fit");
_Static_assert(CRUX_LOG_QUEUE_ENTRY_MAX >=
                   sizeof(CRUX_LOG_FILE_START) + (size_t)CRUX_LOG_FILE_START_TEXT_MAX,
               "the start line must fit");

static uint32_t add_saturating(uint32_t left, uint32_t right)
{
    return right > UINT32_MAX - left ? UINT32_MAX : left + right;
}

/* The inbox. */

static bool inbox_waits(const crux_log_file_inbox_t *inbox)
{
    return inbox->queue.used > 0u || inbox->queue.dropped > 0u;
}

bool crux_log_file_inbox_init(crux_log_file_inbox_t *inbox, void *storage, size_t capacity)
{
    memset(inbox, 0, sizeof(*inbox));
    return crux_log_queue_init(&inbox->queue, storage, capacity);
}

/* Something came: true when it is the first, or the first that is urgent. */
static bool inbox_changed(crux_log_file_inbox_t *inbox, bool waited, bool urgent, uint64_t now_ms)
{
    bool wake = false;
    if (!waited) {
        inbox->first_ms = now_ms;
        wake = true;
    }
    if (urgent && !inbox->urgent) {
        inbox->urgent = true;
        wake = true;
    }
    return wake;
}

bool crux_log_file_inbox_put(crux_log_file_inbox_t *inbox, const crux_log_record_t *record,
                             const char *text, size_t length)
{
    bool waited = inbox_waits(inbox);
    if (!crux_log_queue_put_record(&inbox->queue, record, text, length)) {
        inbox->dropped = add_saturating(inbox->dropped, 1u);
    }
    bool urgent =
        record->level == (uint8_t)CRUX_LOG_ERROR || inbox->queue.used >= inbox->queue.capacity / 2u;
    return inbox_changed(inbox, waited, urgent, record->up_ms);
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a count, then its time */
bool crux_log_file_inbox_add_dropped(crux_log_file_inbox_t *inbox, uint32_t count, uint64_t now_ms)
{
    if (count == 0u) {
        return false;
    }
    bool waited = inbox_waits(inbox);
    crux_log_queue_add_dropped(&inbox->queue, count);
    inbox->dropped = add_saturating(inbox->dropped, count);
    return inbox_changed(inbox, waited, false, now_ms);
}

void crux_log_file_inbox_begin(crux_log_file_inbox_t *inbox, uint64_t now_ms)
{
    inbox->budget = inbox->queue.used;
    inbox->count_due = inbox->queue.dropped > 0u;
    /* What this pass leaves behind came after now. */
    inbox->first_ms = now_ms;
    inbox->urgent = false;
}

bool crux_log_file_inbox_take(crux_log_file_inbox_t *inbox, crux_log_record_t *record, char *text,
                              size_t capacity, size_t *length)
{
    size_t before = inbox->queue.used;
    if (inbox->budget == 0u) {
        /* A count of dropped messages behind the last message takes no bytes of the queue. If a
         * new message has come after it, the two wait for the next pass together. */
        if (!inbox->count_due || before > 0u) {
            return false;
        }
        inbox->count_due = false;
    }
    if (!crux_log_queue_get_record(&inbox->queue, record, text, capacity, length)) {
        return false;
    }
    inbox->budget -= before - inbox->queue.used; /* Records leave whole, in their order. */
    return true;
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): named at each call. */
uint64_t crux_log_file_up_ms(uint64_t now_ms, uint32_t now_ticks, uint32_t message_ticks,
                             uint32_t ticks_per_second)
{
    if (ticks_per_second == 0u) {
        return now_ms;
    }
    uint32_t ticks = now_ticks - message_ticks; /* Modulo 2^32, so right across the wrap. */
    uint64_t age_ms = (uint64_t)ticks * 1000u / ticks_per_second;
    return age_ms < now_ms ? now_ms - age_ms : 0u;
}

/* The lines. */

static size_t append_text(char *line, size_t used, const char *text, size_t limit)
{
    for (size_t index = 0; index < limit && text[index] != '\0'; ++index) {
        line[used] = text[index];
        ++used;
    }
    return used;
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): as in append_text() */
static size_t append_number(char *line, size_t used, uint64_t value)
{
    char reversed[DIGITS_MAX];
    size_t digits = 0;
    do {
        reversed[digits] = (char)('0' + (char)(value % 10u));
        value /= 10u;
        ++digits;
    } while (value != 0u);
    while (digits > 0u) {
        --digits;
        line[used] = reversed[digits];
        ++used;
    }
    return used;
}

/* The separator, then the value with zeros in front: digits + 1 bytes for any value. */
/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): in the order of the line */
static size_t append_field(char *line, size_t used, char separator, uint32_t value, size_t digits)
{
    line[used] = separator;
    for (size_t index = digits; index > 0u; --index) {
        line[used + index] = (char)('0' + (char)(value % 10u));
        value /= 10u;
    }
    return used + digits + 1u;
}

/* The wall time of the message in the format of RFC 3339, in UTC. Nothing when the message is from
 * outside the years of Crux Time, which can be when it is older than the first of them, and in an
 * image without Crux Time, which can hold kept lines of an image with it. */
/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): named by their units */
static size_t append_wall(const crux_log_file_core_t *core, char *line, size_t used,
                          int64_t wall_ms, uint64_t age_ms)
{
    if (core->ports->to_utc == NULL || wall_ms < 0 || age_ms > (uint64_t)wall_ms) {
        return used;
    }
    uint64_t then_ms = (uint64_t)wall_ms - age_ms;
    uint32_t milliseconds = (uint32_t)(then_ms % 1000u);
    crux_datetime_t utc;
    if (core->ports->to_utc((crux_realtime_t){.seconds = (int64_t)(then_ms / 1000u),
                                              .nanoseconds = milliseconds * 1000000u},
                            &utc) != CRUX_OK) {
        return used;
    }
    used = append_text(line, used, " wall", SIZE_MAX);
    used = append_field(line, used, '=', (uint32_t)utc.year, 4u);
    used = append_field(line, used, '-', (uint32_t)utc.month, 2u);
    used = append_field(line, used, '-', (uint32_t)utc.day, 2u);
    used = append_field(line, used, 'T', (uint32_t)utc.hour, 2u);
    used = append_field(line, used, ':', (uint32_t)utc.minute, 2u);
    used = append_field(line, used, ':', (uint32_t)utc.second, 2u);
    used = append_field(line, used, '.', milliseconds, 3u);
    return append_text(line, used, "Z", SIZE_MAX);
}

static const char *level_name(uint8_t level)
{
    switch (level) {
    case CRUX_LOG_ERROR:
        return " err ";
    case CRUX_LOG_WARN:
        return " wrn ";
    case CRUX_LOG_INFO:
        return " inf ";
    default:
        return " dbg ";
    }
}

/* The wall time of a line: that of a clock, and the age of the line then. */
typedef struct {
    bool set;
    int64_t wall_ms;
    uint64_t age_ms;
} line_time_t;

/* For a line of this start, by the clock as it is now. */
static line_time_t time_by_now(crux_log_file_core_t *core, uint64_t up_ms)
{
    line_time_t time = {.age_ms = core->ports->up_ms() - up_ms};
    time.set = core->ports->wall_ms(&time.wall_ms);
    core->clock_due = core->clock_due || !time.set;
    return time;
}

/* Puts the start of the line in front of the text, which is at CRUX_LOG_FILE_PREFIX_MAX in the
 * line's buffer, and returns its length. A line without a source is one about the log itself. */
static size_t put_prefix(const crux_log_file_core_t *core, const crux_log_record_t *record,
                         const line_time_t *time, char *line)
{
    char prefix[CRUX_LOG_FILE_PREFIX_MAX];
    size_t used = append_text(prefix, 0, "up=", SIZE_MAX);
    used = append_number(prefix, used, record->up_ms);
    if (time->set) {
        used = append_wall(core, prefix, used, time->wall_ms, time->age_ms);
    }
    if (record->source == NULL) {
        used = append_text(prefix, used, " ", SIZE_MAX);
    } else {
        used = append_text(prefix, used, level_name(record->level), SIZE_MAX);
        used = append_text(prefix, used, record->source, CRUX_LOG_FILE_SOURCE_MAX);
        used = append_text(prefix, used, ": ", SIZE_MAX);
    }
    memcpy(&line[CRUX_LOG_FILE_PREFIX_MAX - used], prefix, used);
    return used;
}

static void hold_line_of(crux_log_file_core_t *core, const crux_log_record_t *record,
                         const line_time_t *time, size_t length)
{
    size_t used = put_prefix(core, record, time, core->line);
    core->line_start = CRUX_LOG_FILE_PREFIX_MAX - used;
    core->line_length = used + length;
    core->line_held = true;
}

static void hold_line(crux_log_file_core_t *core, const crux_log_record_t *record, size_t length)
{
    const line_time_t time = time_by_now(core, record->up_ms);
    hold_line_of(core, record, &time, length);
}

static void hold_drop_line(crux_log_file_core_t *core, uint32_t count)
{
    char *text = &core->line[CRUX_LOG_FILE_PREFIX_MAX];
    size_t length = append_text(text, 0, "--- ", SIZE_MAX);
    length = append_number(text, length, count);
    length = append_text(text, length, " log messages dropped ---", SIZE_MAX);
    core->line_content.dropped = count;
    hold_line(core, &(crux_log_record_t){.up_ms = core->ports->up_ms()}, length);
}

static crux_log_record_t own_record(const crux_log_file_core_t *core)
{
    return (crux_log_record_t){
        .up_ms = core->ports->up_ms(), .source = OWN_SOURCE, .level = (uint8_t)CRUX_LOG_INFO};
}

static void hold_clock_line(crux_log_file_core_t *core)
{
    size_t length = append_text(&core->line[CRUX_LOG_FILE_PREFIX_MAX], 0, "clock set", SIZE_MAX);
    const crux_log_record_t record = own_record(core);
    hold_line(core, &record, length);
}

/* The line after the lines of an earlier start, with what that start said about itself. */
static void hold_reset_line(crux_log_file_core_t *core, const crux_log_file_kept_line_t *line)
{
    char *text = &core->line[CRUX_LOG_FILE_PREFIX_MAX];
    size_t length = append_text(text, 0, "--- ", SIZE_MAX);
    length = append_number(text, length, core->kept_lines);
    length = append_text(text, length, " lines above kept in RAM over a reset", SIZE_MAX);
    if (line->length > 0u) {
        length = append_text(text, length, ", " CRUX_LOG_FILE_START, SIZE_MAX);
        memcpy(&text[length], line->text, line->length);
        crux_log_file_printable(&text[length], line->length);
        length += line->length;
    }
    length = append_text(text, length, " ---", SIZE_MAX);
    hold_line(core, &(crux_log_record_t){.up_ms = core->ports->up_ms()}, length);
}

/* The next line of an earlier start. False when none is left. */
static bool next_kept_line(crux_log_file_core_t *core)
{
    crux_log_file_kept_line_t line;
    while (core->kept_due && crux_log_file_kept_next(core->kept, &line)) {
        core->line_content = (crux_log_file_content_t){.kept = true, .seq = line.record.seq};
        if (line.record.dropped > 0u) {
            hold_drop_line(core, line.record.dropped);
            return true;
        }
        if (!line.reset) {
            const line_time_t time = {.set = line.wall_set, .wall_ms = line.wall_ms};
            core->line_content.dropped = 1u;
            core->kept_lines += 1u;
            memcpy(&core->line[CRUX_LOG_FILE_PREFIX_MAX], line.text, line.length);
            hold_line_of(core, &line.record, &time, line.length);
            crux_log_file_printable(&core->line[core->line_start], core->line_length);
            return true;
        }
        if (core->kept_lines > 0u) {
            hold_reset_line(core, &line);
            core->kept_lines = 0u;
            return true;
        }
    }
    core->kept_due = false;
    return false;
}

static bool kept_line_held(const crux_log_file_core_t *core)
{
    return core->line_held && core->line_content.kept;
}

/* Makes the next line to write, once the one before it is written. False when none is left. */
static bool next_line(crux_log_file_core_t *core)
{
    int64_t wall = 0;
    if (kept_line_held(core) || next_kept_line(core)) {
        return true;
    }
    if (core->start_due || core->line_held) {
        return true;
    }
    core->line_content = (crux_log_file_content_t){0};
    if (core->lost_unreported > 0u) {
        uint32_t count = core->lost_unreported;
        core->lost_unreported = 0u;
        hold_drop_line(core, count);
        return true;
    }
    if (core->clock_due && core->ports->wall_ms(&wall)) {
        core->clock_due = false;
        core->line_content.clock = true;
        hold_clock_line(core);
        return true;
    }
    crux_log_record_t record;
    size_t length = 0;
    if (!core->ports->take(&record, &core->line[CRUX_LOG_FILE_PREFIX_MAX], CRUX_LOG_QUEUE_ENTRY_MAX,
                           &length)) {
        return false;
    }
    if (record.dropped > 0u) {
        hold_drop_line(core, record.dropped);
    } else {
        core->line_content.messages = 1u;
        core->line_content.seq = record.seq;
        hold_line(core, &record, length);
    }
    return true;
}

/* The line files call this: what is in core->unsynced is in a file now. */
static void lines_synced(void *context)
{
    crux_log_file_core_t *core = context;
    if (core->unsynced.seq != 0u && core->ports->saved != NULL) {
        core->ports->saved(core->unsynced.seq);
    }
    core->unsynced.seq = 0u;
}

/* After each call that can give up the file: if its lines are lost, counts the messages and makes
 * the other lines due again. Every line in core->unsynced is in the file that was given up. */
static void settle_losses(crux_log_file_core_t *core)
{
    if (core->files.lost == core->files_lost) {
        return;
    }
    core->files_lost = core->files.lost;
    const crux_log_file_content_t *lost = &core->unsynced;
    core->written -= lost->messages;
    core->lost = add_saturating(core->lost, lost->messages);
    core->lost_unreported =
        add_saturating(core->lost_unreported, add_saturating(lost->messages, lost->dropped));
    core->start_due = core->start_due || lost->start;
    core->clock_due = core->clock_due || lost->clock;
    core->unsynced = (crux_log_file_content_t){0};
}

/* Writes the start line if it is due, else the held line. */
static crux_file_result_t write_line(crux_log_file_core_t *core)
{
    static const crux_log_file_content_t start_content = {.start = true};
    bool start = core->start_due && !kept_line_held(core);
    const crux_log_file_content_t *content = start ? &start_content : &core->line_content;
    const char *line = &core->line[core->line_start];
    size_t length = core->line_length;
    if (start) {
        if (core->start_prefix == 0u) {
            const crux_log_record_t record = own_record(core);
            const line_time_t time = time_by_now(core, record.up_ms);
            core->start_prefix = put_prefix(core, &record, &time, core->start_line);
        }
        line = &core->start_line[CRUX_LOG_FILE_PREFIX_MAX - core->start_prefix];
        length = core->start_prefix + core->start_length;
    }
    crux_file_result_t result = crux_file_lines_write(&core->files, line, length);
    settle_losses(core);
    if (result != CRUX_FILE_OK) {
        return result;
    }
    if (core->files.unsynced == 1u) {
        /* The first line since the file was opened: what came before it is synced. */
        core->unsynced = (crux_log_file_content_t){0};
    }
    core->unsynced.messages += content->messages;
    core->unsynced.dropped = add_saturating(core->unsynced.dropped, content->dropped);
    core->unsynced.seq = content->seq != 0u ? content->seq : core->unsynced.seq;
    core->unsynced.start = core->unsynced.start || content->start;
    core->unsynced.clock = core->unsynced.clock || content->clock;
    core->written += content->messages;
    if (start) {
        core->start_due = false;
        core->start_prefix = 0u;
    } else {
        core->line_held = false;
    }
    return CRUX_FILE_OK;
}

/* The core. */

void crux_log_file_core_start(crux_log_file_core_t *core, const crux_log_file_ports_t *ports,
                              const crux_file_lines_config_t *config, crux_file_root_t root,
                              const char *start_text)
{
    core->ports = ports;
    /* Each pass closes its file, so there should be nothing to lose here. If there is, count it. */
    core->files_lost = 0u;
    (void)crux_file_lines_init(&core->files, config, root);
    core->files.synced = lines_synced;
    core->files.context = core;
    settle_losses(core);
    /* A line of this start that is still held is newer than every kept line, so none is left. */
    core->kept_due = core->kept != NULL && (!core->line_held || core->line_content.kept);
    core->state = CRUX_LOG_FILE_WAITING;
    core->error = CRUX_FILE_OK;
    core->start_ms = ports->up_ms();
    core->wait_ms = 0u;
    core->start_due = true;
    core->start_prefix = 0u;
    char *text = &core->start_line[CRUX_LOG_FILE_PREFIX_MAX];
    size_t before = append_text(text, 0, CRUX_LOG_FILE_START, SIZE_MAX);
    core->start_length = append_text(text, before, start_text, CRUX_LOG_FILE_START_TEXT_MAX);
    crux_log_file_printable(&text[before], core->start_length - before);
}

void crux_log_file_core_stop(crux_log_file_core_t *core)
{
    if (core->state == CRUX_LOG_FILE_OFF) {
        return;
    }
    if (!core->ports->halted()) {
        (void)crux_file_lines_close(&core->files); /* As in the start. */
        settle_losses(core);
    }
    core->state = CRUX_LOG_FILE_OFF;
    core->error = CRUX_FILE_OK;
}

void crux_log_file_core_forget_kept(crux_log_file_core_t *core)
{
    if (kept_line_held(core)) {
        core->line_held = false;
    }
    if (core->kept != NULL) {
        core->kept->at = core->kept->used;
    }
    core->kept_lines = 0u;
}

uint64_t crux_log_file_core_due(const crux_log_file_core_t *core,
                                const crux_log_file_inbox_t *inbox)
{
    bool kept = kept_line_held(core) || (core->kept_due && crux_log_file_kept_waits(core->kept));
    bool own = kept || core->line_held || core->start_due || core->lost_unreported > 0u;
    bool waits = inbox_waits(inbox);
    if (core->state == CRUX_LOG_FILE_OFF || (!own && !waits)) {
        return UINT64_MAX;
    }
    uint64_t earliest = core->wait_ms > 0u ? core->last_ms + core->wait_ms : 0u;
    if (core->error != CRUX_FILE_OK) {
        return earliest; /* It failed, so nothing else can hurry or delay the next attempt. */
    }
    uint64_t due = own ? core->start_ms + CRUX_LOG_FILE_DELAY_MS : UINT64_MAX;
    if (kept) {
        due = core->start_ms;
    }
    if (waits) {
        uint64_t message_due = inbox->urgent ? 0u : inbox->first_ms + CRUX_LOG_FILE_DELAY_MS;
        due = message_due < due ? message_due : due;
    }
    return due > earliest ? due : earliest;
}

/* A full volume shows as an error or, from FatFs, as a short write. */
static bool volume_is_full(crux_file_result_t result)
{
    return result == CRUX_FILE_ERR_NO_SPACE || result == CRUX_FILE_PARTIAL;
}

/* A root that is not bound yet, a full handle pool and a file that a reader holds. */
static bool only_not_now(crux_file_result_t result)
{
    return result == CRUX_FILE_ERR_NOT_READY || result == CRUX_FILE_ERR_NO_RESOURCES ||
           result == CRUX_FILE_ERR_INVALID_STATE;
}

/* Writes the next line. The log gives way when the volume is full, by its oldest file, and the line
 * is tried once more. If that lost the start line, the start line is written instead, and the held
 * line comes after it. */
static crux_file_result_t write_or_make_room(crux_log_file_core_t *core)
{
    crux_file_result_t result = write_line(core);
    if (!volume_is_full(result) || core->ports->halted() ||
        crux_file_lines_remove_oldest(&core->files) != CRUX_FILE_OK || core->ports->halted()) {
        return result;
    }
    return write_line(core);
}

void crux_log_file_core_pass(crux_log_file_core_t *core)
{
    crux_file_result_t result = CRUX_FILE_OK;
    while (result == CRUX_FILE_OK && next_line(core) && !core->ports->halted()) {
        result = write_or_make_room(core);
    }
    if (core->ports->halted()) {
        /* The file stays as it is, and open: closing it can write too. */
        core->state = CRUX_LOG_FILE_OFF;
        core->error = CRUX_FILE_OK;
        return;
    }
    crux_file_result_t closed = crux_file_lines_close(&core->files);
    settle_losses(core);
    if (volume_is_full(closed) && !core->ports->halted()) {
        /* Found out at the sync: the lines are lost, but the next pass has room. */
        (void)crux_file_lines_remove_oldest(&core->files);
    }
    result = result == CRUX_FILE_OK ? closed : result;
    core->error = result;
    core->last_ms = core->ports->up_ms();
    if (result == CRUX_FILE_OK) {
        core->state = CRUX_LOG_FILE_RUNNING;
        core->wait_ms = CRUX_LOG_FILE_GAP_MS;
    } else if (only_not_now(result)) {
        core->state = CRUX_LOG_FILE_WAITING;
        core->wait_ms = CRUX_LOG_FILE_GAP_MS;
    } else {
        core->state = CRUX_LOG_FILE_FAILED;
        core->wait_ms = CRUX_LOG_FILE_RETRY_MS;
    }
}
