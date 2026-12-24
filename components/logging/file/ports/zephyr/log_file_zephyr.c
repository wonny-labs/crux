/* SPDX-License-Identifier: Apache-2.0 */
/* The file log on Zephyr: a log backend, a queue and a thread. log_file_core.c holds the
 * decisions.
 *
 * Contexts. Zephyr's log thread calls process() and dropped() for each message, formats it into the
 * stage and copies it into the inbox. The file log's thread takes messages out and makes every File
 * call. Callers of the public functions use neither the stage nor the inbox's content.
 *
 * Locks, and their order. core_lock, a mutex, guards the core: the thread holds it for a whole
 * pass, so a start or a stop waits for the pass that is running. inbox_lock, a spinlock, is
 * innermost: it guards the inbox and the published status, and it is held only to copy one message
 * of at most CRUX_LOG_QUEUE_ENTRY_MAX bytes or a few numbers. sync_lock, a mutex, guards the result
 * of a pass for crux_log_file_sync(), and nothing is taken under it. The log thread takes
 * inbox_lock only, so it never waits for a File call.
 *
 * Panic. After log_panic() the backend ignores every message and touches no lock, because the panic
 * can have stopped a holder. What was still queued is lost. Nothing writes to a file then: a File
 * call needs threads and interrupts that a fatal error may have taken away, and a half-written file
 * system is worse than missing lines. The console or UART still shows those messages. If the system
 * goes on after the panic, the thread stops at its next message. */
#include "log_file_core.h"

#include <crux/log_file.h>
#if defined(CONFIG_CRUX_TIME)
#include <crux/time.h>
#endif

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/logging/log_output.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(crux_log_file, CONFIG_CRUX_LOG_FILE_LOG_LEVEL);

BUILD_ASSERT(CONFIG_CRUX_LOG_FILE_QUEUE_BYTES >= CRUX_LOG_QUEUE_MIN,
             "CONFIG_CRUX_LOG_FILE_QUEUE_BYTES is below the smallest queue");
BUILD_ASSERT(CONFIG_CRUX_LOG_FILE_FILE_BYTES > CRUX_LOG_FILE_LINE_MAX,
             "a file must hold the longest line");
BUILD_ASSERT(CONFIG_CRUX_LOG_FILE_PRIORITY < CONFIG_NUM_PREEMPT_PRIORITIES,
             "CONFIG_CRUX_LOG_FILE_PRIORITY must be below CONFIG_NUM_PREEMPT_PRIORITIES");

/* An idle thread wakes this often to show that it is alive. */
#define PROGRESS_MS 60000u

static struct k_spinlock inbox_lock;
static crux_log_file_inbox_t inbox;                                    /* inbox_lock */
static uint8_t storage[CONFIG_CRUX_LOG_FILE_QUEUE_BYTES] __aligned(4); /* inbox_lock */
static crux_log_file_status_t published;                               /* inbox_lock */
static int64_t progress_ms;                                            /* inbox_lock */

static K_MUTEX_DEFINE(core_lock);
static crux_log_file_core_t core; /* core_lock */
static char line_text[CRUX_LOG_FILE_LINE_MAX + 1u];
static const crux_file_lines_config_t files_config = {
    .prefix = "log-",
    .file_bytes = CONFIG_CRUX_LOG_FILE_FILE_BYTES,
    .files = CONFIG_CRUX_LOG_FILE_FILES,
    .text = line_text,
    .line_max = CRUX_LOG_FILE_LINE_MAX,
    .sync_each_line = false,
};

static K_MUTEX_DEFINE(sync_lock);
static K_CONDVAR_DEFINE(sync_done);
static uint32_t sync_asked;  /* sync_lock */
static uint32_t sync_served; /* sync_lock */
static bool sync_written;    /* sync_lock */

static K_SEM_DEFINE(wake, 0, 1);
static atomic_t dead; /* Set by the panic, for good. */
static atomic_t maximum_level = ATOMIC_INIT(CRUX_LOG_INFO);

static bool in_thread(void)
{
    return !k_is_in_isr() && !k_is_pre_kernel();
}

/* The backend, on the log thread. */

static crux_log_stage_t stage;

static int write_stage(uint8_t *data, size_t length, void *context)
{
    ARG_UNUSED(context);
    crux_log_stage_append(&stage, data, length);
    return (int)length;
}

static uint8_t output_buffer[64];
LOG_OUTPUT_DEFINE(output, write_stage, output_buffer, sizeof(output_buffer));

/* When the message was logged. Zephyr stamps a message with a clock that depends on the system
 * (log_core_init() in subsys/logging/log_core.c), and this reads the same one. A product that calls
 * log_set_timestamp_func() gives messages a clock that this cannot know. */
static uint64_t message_up_ms(struct log_msg *message)
{
    uint32_t stamped = (uint32_t)log_msg_get_timestamp(message);
    uint32_t rate;
    uint32_t ticks;
    unsigned int key = irq_lock(); /* So that both clocks are read at the same moment. */
    int64_t now_ms = k_uptime_get();
    if (sys_clock_hw_cycles_per_sec() > 1000000) {
        rate = MSEC_PER_SEC;
        ticks = (uint32_t)now_ms;
    } else if (IS_ENABLED(CONFIG_LOG_TIMESTAMP_64BIT)) {
        rate = CONFIG_SYS_CLOCK_TICKS_PER_SEC;
        ticks = (uint32_t)sys_clock_tick_get();
    } else {
        rate = (uint32_t)sys_clock_hw_cycles_per_sec();
        ticks = k_cycle_get_32();
    }
    irq_unlock(key);
    return crux_log_file_up_ms((uint64_t)now_ms, ticks, stamped, rate);
}

static void process(const struct log_backend *const backend, union log_msg_generic *generic)
{
    ARG_UNUSED(backend);
    struct log_msg *message = &generic->log;
    if (atomic_get(&dead) != 0) {
        return;
    }
    /* printk text and LOG_RAW text have no level and no source of their own. */
    bool raw = log_msg_get_level(message) == LOG_LEVEL_INTERNAL_RAW_STRING;
    crux_log_record_t record = {
        .source = "printk",
        .level = raw ? (uint8_t)CRUX_LOG_INFO : log_msg_get_level(message),
    };
    if (record.level > (uint8_t)atomic_get(&maximum_level)) {
        return;
    }
    if (!raw) {
        int16_t source = log_msg_get_source_id(message);
        const char *name =
            source >= 0 ? log_source_name_get(log_msg_get_domain(message), (uint32_t)source) : NULL;
        record.source = name != NULL ? name : "unknown";
    }
    crux_log_stage_begin(&stage);
    log_output_msg_process(&output, message,
                           LOG_OUTPUT_FLAG_SKIP_SOURCE | LOG_OUTPUT_FLAG_CRLF_NONE);
    size_t length = crux_log_stage_finish_line(&stage);
    if (raw && length == 0u) {
        return; /* A line end on its own. */
    }
    record.up_ms = message_up_ms(message);

    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    bool changed = crux_log_file_inbox_put(&inbox, &record, stage.bytes, length);
    k_spin_unlock(&inbox_lock, key);
    if (changed) {
        k_sem_give(&wake);
    }
}

/* Messages that Zephyr dropped before any backend saw them. */
static void dropped(const struct log_backend *const backend, uint32_t count)
{
    ARG_UNUSED(backend);
    if (atomic_get(&dead) != 0) {
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    bool changed = crux_log_file_inbox_add_dropped(&inbox, count, (uint64_t)k_uptime_get());
    k_spin_unlock(&inbox_lock, key);
    if (changed) {
        k_sem_give(&wake);
    }
}

static void panic(const struct log_backend *const backend)
{
    ARG_UNUSED(backend);
    atomic_set(&dead, 1);
}

static void init(const struct log_backend *const backend)
{
    ARG_UNUSED(backend);
    /* Zephyr calls this before the first message, and before any thread but its own runs. */
    (void)crux_log_file_inbox_init(&inbox, storage, sizeof(storage));
}

static const struct log_backend_api api = {
    .process = process,
    .dropped = dropped,
    .panic = panic,
    .init = init,
};

/* Started by Zephyr's logging, so that messages from before the files are ready reach the queue. */
LOG_BACKEND_DEFINE(crux_log_file_backend, api, true);

/* The core's ports, on the file log's thread or under core_lock. */

static uint64_t up_ms(void)
{
    return (uint64_t)k_uptime_get();
}

static bool wall_ms(int64_t *wall)
{
#if defined(CONFIG_CRUX_TIME)
    crux_realtime_snapshot_t now;
    if (crux_realtime_get_snapshot(&now) != CRUX_OK || !now.is_valid) {
        return false;
    }
    *wall =
        now.timestamp.seconds * MSEC_PER_SEC + (int64_t)(now.timestamp.nanoseconds / NSEC_PER_MSEC);
    return true;
#else
    ARG_UNUSED(wall);
    return false;
#endif
}

static bool take(crux_log_record_t *record, char *text, size_t capacity, size_t *length)
{
    if (atomic_get(&dead) != 0) {
        return false;
    }
    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    progress_ms = k_uptime_get();
    bool taken = crux_log_file_inbox_take(&inbox, record, text, capacity, length);
    k_spin_unlock(&inbox_lock, key);
    return taken;
}

static const crux_log_file_ports_t ports = {.up_ms = up_ms, .wall_ms = wall_ms, .take = take};

/* Under core_lock. */
static void publish(void)
{
    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    published.state = core.state;
    published.error = core.error;
    published.messages_written = core.written;
    published.messages_dropped = core.lost;
    progress_ms = k_uptime_get();
    k_spin_unlock(&inbox_lock, key);
}

static uint32_t syncs_asked(bool *waiting)
{
    (void)k_mutex_lock(&sync_lock, K_FOREVER);
    uint32_t asked = sync_asked;
    *waiting = sync_asked != sync_served;
    (void)k_mutex_unlock(&sync_lock);
    return asked;
}

static void answer_syncs(uint32_t asked, bool written)
{
    (void)k_mutex_lock(&sync_lock, K_FOREVER);
    sync_served = asked;
    sync_written = written;
    (void)k_condvar_broadcast(&sync_done);
    (void)k_mutex_unlock(&sync_lock);
}

/* The thread. */

/* Under core_lock. */
static void run_pass(uint32_t asked)
{
    crux_log_file_state_t before = core.state;
    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    crux_log_file_inbox_begin(&inbox, (uint64_t)k_uptime_get());
    k_spin_unlock(&inbox_lock, key);
    crux_log_file_core_pass(&core);
    publish();
    answer_syncs(asked, core.state == CRUX_LOG_FILE_RUNNING);
    /* Only a change of state is logged: this message comes back here, and one for each failed pass
     * would never end. */
    if (core.state == CRUX_LOG_FILE_FAILED && before != CRUX_LOG_FILE_FAILED) {
        LOG_WRN("write failed err=%d, trying again every minute", (int)core.error);
    } else if (core.state == CRUX_LOG_FILE_RUNNING && before == CRUX_LOG_FILE_FAILED) {
        LOG_INF("writing again");
    }
}

/* Runs a pass when one is due. Returns the longest time to wait for the next look. */
static uint32_t step(void)
{
    bool asked_now = false;
    uint32_t wait_ms = PROGRESS_MS;
    uint32_t asked = syncs_asked(&asked_now);
    (void)k_mutex_lock(&core_lock, K_FOREVER);
    if (core.state == CRUX_LOG_FILE_OFF) {
        if (asked_now) {
            answer_syncs(asked, false);
        }
    } else {
        for (bool now_due = asked_now;; now_due = false) {
            k_spinlock_key_t key = k_spin_lock(&inbox_lock);
            uint64_t due = crux_log_file_core_due(&core, &inbox);
            k_spin_unlock(&inbox_lock, key);
            uint64_t now = up_ms();
            if (!now_due && due > now) {
                wait_ms = due - now < PROGRESS_MS ? (uint32_t)(due - now) : PROGRESS_MS;
                break;
            }
            run_pass(asked);
        }
    }
    publish();
    (void)k_mutex_unlock(&core_lock);
    return wait_ms;
}

static void write_files(void *first, void *second, void *third)
{
    ARG_UNUSED(first);
    ARG_UNUSED(second);
    ARG_UNUSED(third);
    while (atomic_get(&dead) == 0) {
        uint32_t wait_ms = step();
        (void)k_sem_take(&wake, K_MSEC(wait_ms));
    }
}

K_THREAD_DEFINE(crux_log_file_thread, CONFIG_CRUX_LOG_FILE_STACK_BYTES, write_files, NULL, NULL,
                NULL, K_PRIO_PREEMPT(CONFIG_CRUX_LOG_FILE_PRIORITY), 0, 0);

/* The public functions. */

crux_status_t crux_log_file_start(crux_file_root_t root, const char *start_text)
{
    if (!in_thread()) {
        return CRUX_ERR_NOT_SUPPORTED;
    }
    if (start_text == NULL || memchr(start_text, '\0', CRUX_LOG_FILE_START_TEXT_MAX + 1u) == NULL) {
        return CRUX_ERR_INVALID_ARGUMENT;
    }
    if (atomic_get(&dead) != 0) {
        return CRUX_ERR_NOT_READY;
    }
    (void)k_mutex_lock(&core_lock, K_FOREVER);
    bool off = core.state == CRUX_LOG_FILE_OFF;
    if (off) {
        crux_log_file_core_start(&core, &ports, &files_config, root, start_text);
        publish();
    }
    (void)k_mutex_unlock(&core_lock);
    if (!off) {
        return CRUX_ERR_INVALID_STATE;
    }
    k_sem_give(&wake);
    return CRUX_OK;
}

crux_status_t crux_log_file_stop(void)
{
    if (!in_thread()) {
        return CRUX_ERR_NOT_SUPPORTED;
    }
    (void)k_mutex_lock(&core_lock, K_FOREVER);
    if (core.state != CRUX_LOG_FILE_OFF) {
        crux_log_file_core_stop(&core);
        publish();
    }
    (void)k_mutex_unlock(&core_lock);
    k_sem_give(&wake); /* For a sync that waits. */
    return CRUX_OK;
}

crux_status_t crux_log_file_sync(uint32_t timeout_ms)
{
    if (!in_thread()) {
        return CRUX_ERR_NOT_SUPPORTED;
    }
    crux_log_file_status_t status;
    (void)crux_log_file_get_status(&status);
    if (atomic_get(&dead) != 0 || status.state == CRUX_LOG_FILE_OFF) {
        return CRUX_ERR_NOT_READY;
    }
    k_timepoint_t end = sys_timepoint_calc(K_MSEC(timeout_ms));
    /* First Zephyr's log thread hands over what it still has. Other threads can log all the time,
     * so half of the time is left for the files. */
    k_timepoint_t handed_over = sys_timepoint_calc(K_MSEC(timeout_ms / 2u));
    log_thread_trigger();
    while (log_buffered_cnt() > 0u && !sys_timepoint_expired(handed_over)) {
        (void)k_msleep(1);
    }

    (void)k_mutex_lock(&sync_lock, K_FOREVER);
    sync_asked += 1u;
    uint32_t mine = sync_asked;
    k_sem_give(&wake);
    int waited = 0;
    /* Served up to a number that is not before mine, modulo 2^32. */
    while ((int32_t)(sync_served - mine) < 0 && waited == 0) {
        waited = k_condvar_wait(&sync_done, &sync_lock, sys_timepoint_timeout(end));
    }
    bool served = (int32_t)(sync_served - mine) >= 0;
    bool written = sync_written;
    (void)k_mutex_unlock(&sync_lock);
    if (!served) {
        return CRUX_ERR_TIMEOUT;
    }
    return written ? CRUX_OK : CRUX_ERR_IO;
}

crux_status_t crux_log_file_set_level(crux_log_level_t level)
{
    if ((uint32_t)level > (uint32_t)CRUX_LOG_DEBUG) {
        return CRUX_ERR_INVALID_ARGUMENT;
    }
    (void)atomic_set(&maximum_level, (atomic_val_t)level);
    return CRUX_OK;
}

crux_status_t crux_log_file_get_status(crux_log_file_status_t *out)
{
    if (out == NULL) {
        return CRUX_ERR_INVALID_ARGUMENT;
    }
    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    crux_log_file_status_t status = published;
    int64_t age_ms = k_uptime_get() - progress_ms;
    status.messages_dropped = inbox.dropped > UINT32_MAX - status.messages_dropped
                                  ? UINT32_MAX
                                  : status.messages_dropped + inbox.dropped;
    status.queued_bytes = (uint32_t)inbox.queue.used;
    k_spin_unlock(&inbox_lock, key);
    status.progress_age_ms = age_ms > (int64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)age_ms;
    *out = status;
    return CRUX_OK;
}
