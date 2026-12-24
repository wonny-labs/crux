/* SPDX-License-Identifier: Apache-2.0 */
/* The decisions of log_file_core.h. */
#include "log_file_core.h"

#include <string.h>

#define OWN_SOURCE "crux_log_file"
#define DIGITS_MAX 20u

_Static_assert(CRUX_LOG_FILE_PREFIX_MAX >=
                   sizeof("up= wall= inf : ") + (size_t)2 * DIGITS_MAX + CRUX_LOG_FILE_SOURCE_MAX,
               "the longest start of a line must fit");
_Static_assert(CRUX_LOG_QUEUE_ENTRY_MAX >= sizeof("start: ") + (size_t)CRUX_LOG_FILE_START_TEXT_MAX,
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

/* Puts the start of the line in front of the text, which is at CRUX_LOG_FILE_PREFIX_MAX in the
 * line's buffer. A line without a source is a count of dropped messages. */
static void hold_line(crux_log_file_core_t *core, const crux_log_record_t *record, size_t length)
{
    char prefix[CRUX_LOG_FILE_PREFIX_MAX];
    uint64_t now = core->ports->up_ms();
    int64_t wall = 0;
    size_t used = append_text(prefix, 0, "up=", SIZE_MAX);
    used = append_number(prefix, used, record->up_ms);
    if (core->ports->wall_ms(&wall)) {
        /* The wall time of the message, not of the write. */
        int64_t then = wall - (int64_t)(now - record->up_ms);
        used = append_text(prefix, used, " wall=", SIZE_MAX);
        used = append_number(prefix, used, then > 0 ? (uint64_t)then / 1000u : 0u);
    } else {
        core->clock_due = true;
    }
    if (record->source == NULL) {
        used = append_text(prefix, used, " ", SIZE_MAX);
    } else {
        used = append_text(prefix, used, level_name(record->level), SIZE_MAX);
        used = append_text(prefix, used, record->source, CRUX_LOG_FILE_SOURCE_MAX);
        used = append_text(prefix, used, ": ", SIZE_MAX);
    }
    core->line_start = CRUX_LOG_FILE_PREFIX_MAX - used;
    core->line_length = used + length;
    memcpy(&core->line[core->line_start], prefix, used);
    core->line_held = true;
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

static void hold_own_line(crux_log_file_core_t *core, const char *first, const char *second)
{
    char *text = &core->line[CRUX_LOG_FILE_PREFIX_MAX];
    size_t length = append_text(text, 0, first, SIZE_MAX);
    length = append_text(text, length, second, SIZE_MAX);
    const crux_log_record_t record = {
        .up_ms = core->ports->up_ms(), .source = OWN_SOURCE, .level = (uint8_t)CRUX_LOG_INFO};
    hold_line(core, &record, length);
}

/* The next line to write, made only when the one before it is written. False when none is left. */
static bool next_line(crux_log_file_core_t *core)
{
    int64_t wall = 0;
    if (core->line_held) {
        return true;
    }
    core->line_content = (crux_log_file_content_t){0};
    if (core->start_due) {
        core->start_due = false;
        core->line_content.start = true;
        hold_own_line(core, "start: ", core->start_text);
        return true;
    }
    if (core->lost_unreported > 0u) {
        uint32_t count = core->lost_unreported;
        core->lost_unreported = 0u;
        hold_drop_line(core, count);
        return true;
    }
    if (core->clock_due && core->ports->wall_ms(&wall)) {
        core->clock_due = false;
        core->line_content.clock = true;
        hold_own_line(core, "clock set", "");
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
        hold_line(core, &record, length);
    }
    return true;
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

static crux_file_result_t write_line(crux_log_file_core_t *core)
{
    crux_file_result_t result =
        crux_file_lines_write(&core->files, &core->line[core->line_start], core->line_length);
    settle_losses(core);
    if (result != CRUX_FILE_OK) {
        return result;
    }
    if (core->files.unsynced == 1u) {
        /* The first line since the file was opened: what came before it is synced. */
        core->unsynced = (crux_log_file_content_t){0};
    }
    const crux_log_file_content_t *line = &core->line_content;
    core->unsynced.messages += line->messages;
    core->unsynced.dropped = add_saturating(core->unsynced.dropped, line->dropped);
    core->unsynced.start = core->unsynced.start || line->start;
    core->unsynced.clock = core->unsynced.clock || line->clock;
    core->written += line->messages;
    core->line_held = false;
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
    settle_losses(core);
    core->state = CRUX_LOG_FILE_WAITING;
    core->error = CRUX_FILE_OK;
    core->start_ms = ports->up_ms();
    core->wait_ms = 0u;
    if (core->line_held && core->line_content.start) {
        core->line_held = false; /* The start line of an earlier start, which no file has. */
    }
    core->start_due = true;
    size_t length = append_text(core->start_text, 0, start_text, CRUX_LOG_FILE_START_TEXT_MAX);
    core->start_text[length] = '\0';
    for (size_t index = 0; index < length; ++index) {
        unsigned char byte = (unsigned char)core->start_text[index];
        if (byte < 0x20u || byte == 0x7Fu) {
            core->start_text[index] = '?';
        }
    }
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

uint64_t crux_log_file_core_due(const crux_log_file_core_t *core,
                                const crux_log_file_inbox_t *inbox)
{
    bool own = core->line_held || core->start_due || core->lost_unreported > 0u;
    bool waits = inbox_waits(inbox);
    if (core->state == CRUX_LOG_FILE_OFF || (!own && !waits)) {
        return UINT64_MAX;
    }
    uint64_t earliest = core->wait_ms > 0u ? core->last_ms + core->wait_ms : 0u;
    if (core->error != CRUX_FILE_OK) {
        return earliest; /* It failed, so nothing else can hurry or delay the next attempt. */
    }
    uint64_t due = own ? core->start_ms + CRUX_LOG_FILE_DELAY_MS : UINT64_MAX;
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

/* Writes the held line. The log gives way when the volume is full, by its oldest file, and the line
 * is tried once more. */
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
