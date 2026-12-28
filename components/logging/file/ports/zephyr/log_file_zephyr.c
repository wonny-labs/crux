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
 * of at most CRUX_LOG_QUEUE_ENTRY_MAX bytes or a few numbers. sync_lock, a mutex, guards the
 * callers that wait in crux_log_file_sync(), and nothing is taken under it. ring_lock, a mutex,
 * guards the lines that a reset keeps; it is held only to copy a line or to erase them, and nothing
 * is taken under it. The log thread takes ring_lock and then inbox_lock, one after the other, so it
 * never waits for a File call.
 *
 * Panic. After log_panic() the backend ignores every message and touches no lock, because the panic
 * can have stopped a holder. What was still queued is lost. The console or UART still shows those
 * messages, except security events on a UART that the console and Logging share. No other line is
 * written then: a File call needs threads and interrupts that a fatal error may have taken away,
 * and a half-written file system is worse than missing lines. A File operation that is running,
 * such as the write of a line with the change to a new file that it needs, is not interrupted: if
 * the system goes on after the panic, it is finished and the thread ends. The file stays open,
 * because closing it can write too.
 *
 * Kept lines (CONFIG_CRUX_LOG_FILE_KEEP). The log thread puts each line into the ring of
 * log_file_ring.h as well, in the retained RAM that the devicetree node label crux_log_file_kept
 * names. A line gets there when the log thread takes it over, not when it is logged. After a panic
 * nothing is put there either: the ring reads correctly wherever it was stopped. */
#include "log_file_core.h"

#include <crux/log_file.h>
#if defined(CONFIG_CRUX_TIME)
#include <crux/time.h>
#endif

#include <string.h>

#if defined(CONFIG_CRUX_LOG_FILE_KEEP)
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/retained_mem.h>
#include <zephyr/init.h>
#endif
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/logging/log_output.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/slist.h>
#include <zephyr/sys/util.h>

#if CONFIG_CRUX_LOG_FILE_LOG_LEVEL >= LOG_LEVEL_ERR
LOG_MODULE_REGISTER(crux_log_file, CONFIG_CRUX_LOG_FILE_LOG_LEVEL);
#else
/* Products turn off the logs of Zephyr's modules with CONFIG_LOG_DEFAULT_LEVEL=0, which this level
 * follows. An error is logged all the same. */
LOG_MODULE_REGISTER(crux_log_file, LOG_LEVEL_ERR);
#endif

BUILD_ASSERT(CONFIG_CRUX_LOG_FILE_QUEUE_BYTES >= CRUX_LOG_QUEUE_MIN,
             "CONFIG_CRUX_LOG_FILE_QUEUE_BYTES is below the smallest queue");
BUILD_ASSERT(CONFIG_CRUX_LOG_FILE_FILE_BYTES > CRUX_LOG_FILE_LINE_MAX,
             "a file must hold the longest line");
BUILD_ASSERT(CONFIG_CRUX_LOG_FILE_PRIORITY < CONFIG_NUM_PREEMPT_PRIORITIES,
             "CONFIG_CRUX_LOG_FILE_PRIORITY must be below CONFIG_NUM_PREEMPT_PRIORITIES");

/* More messages than this do not fit Zephyr's log buffer. */
#define BUFFERED_MAX ((uint32_t)(CONFIG_LOG_BUFFER_SIZE / sizeof(struct log_msg_hdr)))

/* An idle thread wakes this often to show that it is alive. */
#define PROGRESS_MS 60000u

static struct k_spinlock inbox_lock;
static crux_log_file_inbox_t inbox;                                    /* inbox_lock */
static uint8_t storage[CONFIG_CRUX_LOG_FILE_QUEUE_BYTES] __aligned(4); /* inbox_lock */
static crux_log_file_status_t published;                               /* inbox_lock */
static int64_t progress_ms;                                            /* inbox_lock */
static uint32_t published_session;                                     /* inbox_lock */

static K_MUTEX_DEFINE(core_lock);
static crux_log_file_core_t core; /* core_lock */
static uint32_t session;          /* core_lock. Another number for each start. */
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
/* A caller of crux_log_file_sync(), on its stack. It is in the list until it has its result or
 * gives up. */
typedef struct {
    sys_snode_t node;
    uint32_t session; /* The start that it saw. */
    uint32_t lost;    /* The messages that were lost before it. */
    bool taken;       /* By the pass that runs. */
    bool done;
    crux_status_t result;
} sync_caller_t;
static sys_slist_t sync_callers = SYS_SLIST_STATIC_INIT(&sync_callers); /* sync_lock */
static bool pass_asked; /* sync_lock. It outlives a caller that gave up. */

static K_SEM_DEFINE(wake, 0, 1);
static atomic_t dead;    /* Set by the panic, for good. */
static atomic_t handled; /* Messages of this image that process() has seen, modulo 2^32. */
static atomic_t maximum_level = ATOMIC_INIT(CRUX_LOG_INFO);

static bool halted(void)
{
    return atomic_get(&dead) != 0;
}

static bool in_thread(void)
{
    return !k_is_in_isr() && !k_is_pre_kernel();
}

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

/* The lines that a reset keeps. */

#if defined(CONFIG_CRUX_LOG_FILE_KEEP)
#define KEPT_NODE DT_NODELABEL(crux_log_file_kept)
/* A zephyr,retained-ram node has the size of its parent. A node of another driver has a size. */
#define KEPT_BYTES DT_PROP_OR(KEPT_NODE, size, DT_REG_SIZE(DT_PARENT(KEPT_NODE)))
BUILD_ASSERT(KEPT_BYTES >= CRUX_LOG_FILE_RING_MIN,
             "the memory of crux_log_file_kept is below the smallest ring, 2048 bytes");
/* Zephyr's driver writes a dirty cache line back only with cache management. */
BUILD_ASSERT(!DT_NODE_HAS_COMPAT(KEPT_NODE, zephyr_retained_ram) || !IS_ENABLED(CONFIG_DCACHE) ||
                 IS_ENABLED(CONFIG_CACHE_MANAGEMENT),
             "a reset could lose lines in the cache: set CONFIG_CACHE_MANAGEMENT=y");

static const struct device *const kept_device = DEVICE_DT_GET(KEPT_NODE);

/* Asked at each call: a driver that starts late can still erase what an earlier start left. */
static bool kept_ready(void)
{
    return device_is_ready(kept_device) && retained_mem_size(kept_device) >= (ssize_t)KEPT_BYTES;
}

static bool kept_read(size_t offset, void *data, size_t length)
{
    return kept_ready() && retained_mem_read(kept_device, (off_t)offset, data, length) == 0;
}

static bool kept_write(size_t offset, const void *data, size_t length)
{
    return kept_ready() && retained_mem_write(kept_device, (off_t)offset, data, length) == 0;
}

static const crux_log_file_memory_t kept_memory = {KEPT_BYTES, kept_read, kept_write};
static K_MUTEX_DEFINE(ring_lock);
static crux_log_file_ring_t ring; /* ring_lock */
static bool ring_erased;          /* ring_lock. Until the next start of the file log. */
static crux_log_file_kept_t kept; /* core_lock */
static uint8_t kept_copy[KEPT_BYTES] __aligned(4);

/* Before the first thread and after the driver, which must start in PRE_KERNEL_1, as that of
 * zephyr,retained-ram does. */
static int open_ring(void)
{
    if (!crux_log_file_ring_open(&ring, &kept_memory, kept_copy, &kept)) {
        LOG_ERR("no line is kept over a reset: the memory crux_log_file_kept %s",
                kept_ready() ? "failed" : "was not ready in time");
    }
    core.kept = &kept;
    return 0;
}
SYS_INIT(open_ring, PRE_KERNEL_2, 0);

/* On the log thread. */
static void keep_line(crux_log_record_t *record, const char *text, size_t length)
{
    int64_t wall = 0;
    const bool set = wall_ms(&wall);
    wall -= (int64_t)(up_ms() - record->up_ms); /* When it was logged. */
    (void)k_mutex_lock(&ring_lock, K_FOREVER);
    if (!ring_erased) {
        record->seq = crux_log_file_ring_put(&ring, record, set ? &wall : NULL, text, length);
    }
    (void)k_mutex_unlock(&ring_lock);
}

static void lines_saved(uint32_t seq)
{
    (void)k_mutex_lock(&ring_lock, K_FOREVER);
    crux_log_file_ring_saved(&ring, seq);
    (void)k_mutex_unlock(&ring_lock);
}

static void describe_start(const char *start_text)
{
    (void)k_mutex_lock(&ring_lock, K_FOREVER);
    ring_erased = false;
    crux_log_file_ring_describe(&ring, start_text);
    (void)k_mutex_unlock(&ring_lock);
}

/* Under core_lock. */
static bool erase_kept(void)
{
    crux_log_file_core_forget_kept(&core);
    (void)k_mutex_lock(&ring_lock, K_FOREVER);
    ring_erased = true;
    bool erased = crux_log_file_ring_erase(&ring);
    (void)k_mutex_unlock(&ring_lock);
    return erased;
}
#else
static void keep_line(crux_log_record_t *record, const char *text, size_t length)
{
    ARG_UNUSED(record);
    ARG_UNUSED(text);
    ARG_UNUSED(length);
}

static void describe_start(const char *start_text)
{
    ARG_UNUSED(start_text);
}

static bool erase_kept(void)
{
    return true;
}
#endif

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

static void queue_message(struct log_msg *message)
{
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
    keep_line(&record, stage.bytes, length);

    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    bool changed = crux_log_file_inbox_put(&inbox, &record, stage.bytes, length);
    k_spin_unlock(&inbox_lock, key);
    if (changed) {
        k_sem_give(&wake);
    }
}

static void process(const struct log_backend *const backend, union log_msg_generic *generic)
{
    ARG_UNUSED(backend);
    if (!halted()) {
        queue_message(&generic->log);
        /* Once it is in the inbox: wait_for_log_thread() needs that. It counts what leaves this
         * image's log buffer, so not the messages of another domain. */
        if (log_msg_get_domain(&generic->log) == Z_LOG_LOCAL_DOMAIN_ID) {
            (void)atomic_inc(&handled);
        }
    }
}

/* Messages that Zephyr dropped before any backend saw them. */
static void dropped(const struct log_backend *const backend, uint32_t count)
{
    ARG_UNUSED(backend);
    if (halted()) {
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
    /* Zephyr calls this on its log thread before the first message. Other threads, such as the file
     * log's, can have run before. */
    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    (void)crux_log_file_inbox_init(&inbox, storage, sizeof(storage));
    k_spin_unlock(&inbox_lock, key);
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

static bool take(crux_log_record_t *record, char *text, size_t capacity, size_t *length)
{
    if (halted()) {
        return false;
    }
    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    progress_ms = k_uptime_get();
    bool taken = crux_log_file_inbox_take(&inbox, record, text, capacity, length);
    k_spin_unlock(&inbox_lock, key);
    return taken;
}

static const crux_log_file_ports_t ports = {
    .up_ms = up_ms,
    .wall_ms = wall_ms,
#if defined(CONFIG_CRUX_TIME)
    .to_utc = crux_realtime_to_utc,
#endif
    .take = take,
    .halted = halted,
#if defined(CONFIG_CRUX_LOG_FILE_KEEP)
    .saved = lines_saved,
#endif
};

/* Under core_lock. */
static void publish(void)
{
    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    published.state = core.state;
    published.error = core.error;
    published.messages_written = core.written;
    published.messages_dropped = core.lost;
    published_session = session;
    progress_ms = k_uptime_get();
    k_spin_unlock(&inbox_lock, key);
}

/* The messages lost in the files and those dropped before them. Under inbox_lock. */
static uint32_t lost_in_all(uint32_t lost_in_files)
{
    return inbox.dropped > UINT32_MAX - lost_in_files ? UINT32_MAX : lost_in_files + inbox.dropped;
}

static bool is_pass_asked(void)
{
    (void)k_mutex_lock(&sync_lock, K_FOREVER);
    bool asked = pass_asked;
    (void)k_mutex_unlock(&sync_lock);
    return asked;
}

/* The pass that begins now writes what these callers wait for. Under core_lock. */
static void take_syncs(void)
{
    sync_caller_t *caller;
    (void)k_mutex_lock(&sync_lock, K_FOREVER);
    pass_asked = false;
    SYS_SLIST_FOR_EACH_CONTAINER(&sync_callers, caller, node)
    {
        caller->taken = true;
    }
    (void)k_mutex_unlock(&sync_lock);
}

/* Gives the callers that the pass took its result, and those of an earlier start NOT_READY. A
 * caller that came during the pass waits for the next one. A pass can succeed after messages were
 * lost, in it or in the one before: then the callers from before the loss get IO. Under
 * core_lock. */
static void answer_syncs(crux_status_t result)
{
    sync_caller_t *caller;
    sync_caller_t *next;
    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    uint32_t lost = lost_in_all(core.lost);
    k_spin_unlock(&inbox_lock, key);
    (void)k_mutex_lock(&sync_lock, K_FOREVER);
    SYS_SLIST_FOR_EACH_CONTAINER_SAFE(&sync_callers, caller, next, node)
    {
        bool stopped = core.state == CRUX_LOG_FILE_OFF || caller->session != session;
        if (stopped || caller->taken) {
            caller->result = caller->lost == lost ? result : CRUX_ERR_IO;
            if (stopped) {
                caller->result = CRUX_ERR_NOT_READY;
            }
            caller->done = true;
            (void)sys_slist_find_and_remove(&sync_callers, &caller->node);
        }
    }
    (void)k_condvar_broadcast(&sync_done);
    (void)k_mutex_unlock(&sync_lock);
}

/* The thread. */

/* Under core_lock. */
static void run_pass(void)
{
    crux_log_file_state_t before = core.state;
    take_syncs(); /* First: what they wait for is in the inbox. */
    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    crux_log_file_inbox_begin(&inbox, (uint64_t)k_uptime_get());
    k_spin_unlock(&inbox_lock, key);
    crux_log_file_core_pass(&core);
    publish();
    answer_syncs(core.state == CRUX_LOG_FILE_RUNNING ? CRUX_OK : CRUX_ERR_IO);
    /* Only a change of state is logged: this message comes back here, and one for each failed pass
     * would never end. */
    if (core.state == CRUX_LOG_FILE_FAILED && before != CRUX_LOG_FILE_FAILED) {
        LOG_WRN("write failed err=%d, trying again every minute", (int)core.error);
    } else if (core.state == CRUX_LOG_FILE_RUNNING && before == CRUX_LOG_FILE_FAILED) {
        LOG_INF("writing again");
    }
}

/* Runs one pass if one is due. Returns the longest time to wait for the next look. */
static uint32_t step(void)
{
    uint32_t wait_ms = PROGRESS_MS;
    (void)k_mutex_lock(&core_lock, K_FOREVER);
    if (core.state == CRUX_LOG_FILE_OFF) {
        answer_syncs(CRUX_ERR_NOT_READY);
    } else {
        k_spinlock_key_t key = k_spin_lock(&inbox_lock);
        uint64_t due = crux_log_file_core_due(&core, &inbox);
        k_spin_unlock(&inbox_lock, key);
        uint64_t now = up_ms();
        if (due <= now || is_pass_asked()) {
            run_pass();
            wait_ms = 0u; /* Look again: a pass changes when the next one is due. */
        } else if (due - now < PROGRESS_MS) {
            wait_ms = (uint32_t)(due - now);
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
    while (!halted()) {
        uint32_t wait_ms = step();
        (void)k_sem_take(&wake, K_MSEC(wait_ms));
    }
    (void)crux_log_file_stop(); /* Answers who still waits in crux_log_file_sync(). */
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
    (void)k_mutex_lock(&core_lock, K_FOREVER);
    /* Under the lock: the thread takes it once more after a panic, to stop what was started. */
    bool stopped = halted();
    bool off = core.state == CRUX_LOG_FILE_OFF;
    if (off && !stopped) {
        session += 1u;
        describe_start(start_text);
        crux_log_file_core_start(&core, &ports, &files_config, root, start_text);
        publish();
    }
    (void)k_mutex_unlock(&core_lock);
    if (stopped) {
        return CRUX_ERR_NOT_READY;
    }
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
    answer_syncs(CRUX_ERR_NOT_READY);
    (void)k_mutex_unlock(&core_lock);
    return CRUX_OK;
}

crux_status_t crux_log_file_erase_kept(void)
{
    if (!in_thread()) {
        return CRUX_ERR_NOT_SUPPORTED;
    }
    crux_status_t result = CRUX_ERR_NOT_READY;
    (void)k_mutex_lock(&core_lock, K_FOREVER);
    if (core.state != CRUX_LOG_FILE_OFF) {
        result = CRUX_ERR_INVALID_STATE;
    } else if (!halted()) {
        result = erase_kept() ? CRUX_OK : CRUX_ERR_IO;
    }
    (void)k_mutex_unlock(&core_lock);
    return result;
}

/* Waits until process() has seen every message that was logged before this call. False when the
 * time is over first, or after a panic. */
static bool wait_for_log_thread(k_timepoint_t end)
{
    /* The messages leave the buffer in their order, so after a full buffer of them the earlier ones
     * have all left it. log_buffered_cnt() would be less, but it counts a message only after it is
     * stored, and any number of threads can be interrupted in between. */
    uint32_t last = (uint32_t)atomic_get(&handled) + BUFFERED_MAX;
    log_thread_trigger();
    for (;;) {
        uint32_t size = 0;
        uint32_t used = 0;
        /* An empty buffer is the usual end. While others keep logging it may never come, and then
         * the count ends the wait. */
        if ((log_mem_get_usage(&size, &used) == 0 && used == 0u) ||
            (int32_t)((uint32_t)atomic_get(&handled) - last) >= 0) {
            return true;
        }
        if (halted() || sys_timepoint_expired(end)) {
            return false;
        }
        (void)k_msleep(1);
    }
}

crux_status_t crux_log_file_sync(uint32_t timeout_ms)
{
    if (!in_thread()) {
        return CRUX_ERR_NOT_SUPPORTED;
    }
    k_timepoint_t end = sys_timepoint_calc(K_MSEC(timeout_ms));
    sync_caller_t caller = {.result = CRUX_ERR_TIMEOUT};
    k_spinlock_key_t key = k_spin_lock(&inbox_lock);
    bool started = published.state != CRUX_LOG_FILE_OFF;
    caller.session = published_session;
    caller.lost = lost_in_all(published.messages_dropped);
    k_spin_unlock(&inbox_lock, key);
    if (halted() || !started) {
        return CRUX_ERR_NOT_READY;
    }
    bool all_seen = wait_for_log_thread(end);

    (void)k_mutex_lock(&sync_lock, K_FOREVER);
    pass_asked = true; /* Also when the time is over: what has come is written then. */
    k_sem_give(&wake);
    if (halted()) {
        /* The thread may have given its last answers. If the panic comes later, so do they. */
        caller.result = CRUX_ERR_NOT_READY;
    } else if (all_seen) {
        sys_slist_append(&sync_callers, &caller.node);
        int waited = 0;
        while (!caller.done && waited == 0) {
            waited = k_condvar_wait(&sync_done, &sync_lock, sys_timepoint_timeout(end));
        }
        if (!caller.done) {
            (void)sys_slist_find_and_remove(&sync_callers, &caller.node);
        }
    }
    (void)k_mutex_unlock(&sync_lock);
    return caller.result;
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
    status.messages_dropped = lost_in_all(status.messages_dropped);
    status.queued_bytes = (uint32_t)inbox.queue.used;
    k_spin_unlock(&inbox_lock, key);
    status.progress_age_ms = age_ms > (int64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)age_ms;
    if (halted()) {
        status.state = CRUX_LOG_FILE_OFF; /* The thread may never run again to say so. */
        status.error = CRUX_FILE_OK;
    }
    *out = status;
    return CRUX_OK;
}
