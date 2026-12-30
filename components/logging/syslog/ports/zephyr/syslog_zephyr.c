/* SPDX-License-Identifier: Apache-2.0 */
/* The remote syslog output on Zephyr: a log backend, a queue and a thread. syslog_core.c holds the
 * decisions, and syslog_transport.h is the connection.
 *
 * Contexts. Zephyr's log thread calls process() and dropped() for each message, formats it
 * (log_message.h) and copies it into the queue. The output's thread owns the core and makes every
 * network call. A start or a stop only leaves a request for it, so that TLS runs on no other stack.
 *
 * Locks. Neither is held across a network call. control_lock, a mutex, guards the requests.
 * queue_lock, a spinlock, is held for a copy of at most one message, and may be taken under
 * control_lock.
 *
 * After a panic nothing is sent. Zephyr switches the other outputs to direct writes then, but this
 * one needs the network and its thread. No network call begins after the panic; one that was
 * running then can end, if the system goes on. */
#include "log_message.h"
#include "syslog_transport.h"

#include <crux/syslog.h>
#if defined(CONFIG_CRUX_TIME)
#include <crux/time.h>
#endif

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/random/random.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(crux_syslog, CONFIG_CRUX_SYSLOG_LOG_LEVEL);

BUILD_ASSERT(CONFIG_CRUX_SYSLOG_QUEUE_BYTES >= CRUX_LOG_QUEUE_MIN,
             "CONFIG_CRUX_SYSLOG_QUEUE_BYTES is below the smallest queue");
BUILD_ASSERT(CONFIG_CRUX_SYSLOG_PRIORITY < CONFIG_NUM_PREEMPT_PRIORITIES,
             "CONFIG_CRUX_SYSLOG_PRIORITY must be below CONFIG_NUM_PREEMPT_PRIORITIES");

/* An idle thread wakes this often to show that it is alive. */
#define PROGRESS_MS 60000u

static struct k_spinlock queue_lock;
static crux_log_queue_t queue;                                       /* queue_lock */
static uint8_t storage[CONFIG_CRUX_SYSLOG_QUEUE_BYTES] __aligned(4); /* queue_lock */
static crux_syslog_status_t published;                               /* queue_lock */
static int64_t progress_ms;                                          /* queue_lock */

static K_MUTEX_DEFINE(control_lock);
static K_CONDVAR_DEFINE(stopped);
static crux_syslog_target_t target; /* control_lock */
static bool running;                /* control_lock. From a start until the thread has stopped. */
static uint32_t run;                /* control_lock. Another number for each start. */
static bool start_asked;            /* control_lock */
static bool stop_asked;             /* control_lock */

static crux_syslog_core_t core; /* The thread's own. */

static K_SEM_DEFINE(wake, 0, 1);
static atomic_t dead; /* Set by the panic, for good. */
static atomic_t maximum_level = ATOMIC_INIT(CRUX_LOG_INFO);
static atomic_t security_events = ATOMIC_INIT(1);

static bool halted(void)
{
    return atomic_get(&dead) != 0;
}

static bool in_thread(void)
{
    return !k_is_in_isr() && !k_is_pre_kernel();
}

/* The backend, on the log thread. */

/* Under queue_lock. */
static void count_dropped(uint32_t count)
{
    uint32_t before = published.messages_dropped;
    published.messages_dropped = count > UINT32_MAX - before ? UINT32_MAX : before + count;
}

static void process(const struct log_backend *const backend, union log_msg_generic *generic)
{
    ARG_UNUSED(backend);
    crux_log_record_t record;
    const char *text;
    size_t length;
    if (halted() || !crux_log_message_read(&generic->log, (uint8_t)atomic_get(&maximum_level),
                                           &record, &text, &length)) {
        return;
    }
    if (atomic_get(&security_events) == 0 &&
        strcmp(record.source, CRUX_SYSLOG_SECURITY_SOURCE) == 0) {
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&queue_lock);
    if (!crux_log_queue_put_record(&queue, &record, text, length)) {
        count_dropped(1u);
    }
    k_spin_unlock(&queue_lock, key);
    k_sem_give(&wake);
}

/* Messages that Zephyr dropped before any backend saw them. */
static void dropped(const struct log_backend *const backend, uint32_t count)
{
    ARG_UNUSED(backend);
    if (halted()) {
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&queue_lock);
    crux_log_queue_add_dropped(&queue, count);
    count_dropped(count);
    k_spin_unlock(&queue_lock, key);
    k_sem_give(&wake);
}

static void panic(const struct log_backend *const backend)
{
    ARG_UNUSED(backend);
    atomic_set(&dead, 1);
}

static void init(const struct log_backend *const backend)
{
    ARG_UNUSED(backend);
    /* Zephyr calls this on its log thread before the first message. */
    k_spinlock_key_t key = k_spin_lock(&queue_lock);
    (void)crux_log_queue_init(&queue, storage, sizeof(storage));
    k_spin_unlock(&queue_lock, key);
}

static const struct log_backend_api api = {
    .process = process,
    .dropped = dropped,
    .panic = panic,
    .init = init,
};

/* Started by Zephyr's logging, so that messages from before the network is ready reach the queue.
 */
LOG_BACKEND_DEFINE(crux_syslog_backend, api, true);

/* The core's ports. */

static uint64_t up_ms(void)
{
    return (uint64_t)k_uptime_get();
}

static bool wall(crux_syslog_wall_t *now)
{
#if defined(CONFIG_CRUX_TIME)
    crux_realtime_snapshot_t clock;
    if (crux_realtime_get_snapshot(&clock) != CRUX_OK || !clock.is_valid) {
        return false;
    }
    now->wall_ms = clock.timestamp.seconds * MSEC_PER_SEC +
                   (int64_t)(clock.timestamp.nanoseconds / NSEC_PER_MSEC);
    now->synchronized = clock.is_synchronized;
    return true;
#else
    ARG_UNUSED(now);
    return false;
#endif
}

static bool take(crux_log_record_t *record, char *text, size_t capacity, size_t *length)
{
    k_spinlock_key_t key = k_spin_lock(&queue_lock);
    /* Before the backend's init the queue is empty: all zero. */
    bool taken = crux_log_queue_get_record(&queue, record, text, capacity, length);
    k_spin_unlock(&queue_lock, key);
    return taken;
}

static const crux_syslog_ports_t ports = {
    .up_ms = up_ms,
    .wall = wall,
#if defined(CONFIG_CRUX_TIME)
    .to_utc = crux_realtime_to_utc,
#endif
    .random = sys_rand32_get,
    .take = take,
    .halted = halted,
    .open = crux_syslog_transport_open,
    .send = crux_syslog_transport_send,
    .close = crux_syslog_transport_close,
};

/* Under queue_lock. */
static void publish_state(crux_syslog_state_t state)
{
    published.state = state;
    published.error = CRUX_SYSLOG_ERROR_NONE;
}

static void publish(void)
{
    k_spinlock_key_t key = k_spin_lock(&queue_lock);
    if (core.state != CRUX_SYSLOG_OFF) { /* Else a start can have changed it already. */
        published.state = core.state;
        published.error = core.error;
        published.messages_sent = core.sent;
    }
    progress_ms = k_uptime_get();
    k_spin_unlock(&queue_lock, key);
}

/* The thread. */

/* Only a change is logged: this message comes back here, and one for each failed attempt or sent
 * message would never end. */
static void log_change(crux_syslog_state_t state, crux_syslog_error_t error)
{
    if (core.state == state && core.error == error) {
        return;
    }
    if (core.state == CRUX_SYSLOG_CONNECTED) {
        LOG_INF("connected");
    } else if (core.error != CRUX_SYSLOG_ERROR_NONE) {
        LOG_WRN("no connection err=%d, trying again", (int)core.error);
    }
}

static void end_run(void)
{
    (void)k_mutex_lock(&control_lock, K_FOREVER);
    running = false;
    stop_asked = false;
    k_spinlock_key_t key = k_spin_lock(&queue_lock);
    publish_state(CRUX_SYSLOG_OFF);
    k_spin_unlock(&queue_lock, key);
    (void)k_condvar_broadcast(&stopped);
    (void)k_mutex_unlock(&control_lock);
}

static uint32_t step(void)
{
    crux_syslog_state_t state = core.state;
    crux_syslog_error_t error = core.error;
    (void)k_mutex_lock(&control_lock, K_FOREVER);
    bool stop = stop_asked;
    if (start_asked) {
        start_asked = false;
        crux_syslog_core_start(&core, &ports, &target);
    }
    (void)k_mutex_unlock(&control_lock);
    if (stop) {
        crux_syslog_core_stop(&core);
        end_run();
        return 0u;
    }
    uint32_t wait_ms = crux_syslog_core_step(&core);
    publish();
    log_change(state, error);
    return MIN(wait_ms, PROGRESS_MS);
}

static void send_messages(void *first, void *second, void *third)
{
    ARG_UNUSED(first);
    ARG_UNUSED(second);
    ARG_UNUSED(third);
    while (!halted()) {
        uint32_t wait_ms = step();
        (void)k_sem_take(&wake, K_MSEC(wait_ms));
    }
    end_run(); /* Lets who still waits in crux_syslog_stop() go on. */
}

K_THREAD_DEFINE(crux_syslog_thread, CONFIG_CRUX_SYSLOG_STACK_BYTES, send_messages, NULL, NULL, NULL,
                K_PRIO_PREEMPT(CONFIG_CRUX_SYSLOG_PRIORITY), 0, 0);

/* The public functions. */

crux_status_t crux_syslog_start(const crux_syslog_config_t *config)
{
    crux_status_t result = CRUX_OK;
    if (!in_thread()) {
        return CRUX_ERR_NOT_SUPPORTED;
    }
    (void)k_mutex_lock(&control_lock, K_FOREVER);
    if (halted()) {
        result = CRUX_ERR_NOT_READY;
    } else if (running) {
        result = CRUX_ERR_INVALID_STATE;
    } else if (!crux_syslog_target_set(&target, config)) {
        result = CRUX_ERR_INVALID_ARGUMENT;
    } else {
        running = true;
        run += 1u;
        start_asked = true;
        k_spinlock_key_t key = k_spin_lock(&queue_lock);
        publish_state(CRUX_SYSLOG_WAITING);
        k_spin_unlock(&queue_lock, key);
    }
    (void)k_mutex_unlock(&control_lock);
    if (result == CRUX_OK) {
        k_sem_give(&wake);
    }
    return result;
}

crux_status_t crux_syslog_stop(void)
{
    if (!in_thread()) {
        return CRUX_ERR_NOT_SUPPORTED;
    }
    (void)k_mutex_lock(&control_lock, K_FOREVER);
    uint32_t asked = run; /* Not a run that another caller starts after this one. */
    while (running && run == asked && !halted()) {
        stop_asked = true;
        k_sem_give(&wake);
        (void)k_condvar_wait(&stopped, &control_lock, K_FOREVER);
    }
    (void)k_mutex_unlock(&control_lock);
    return CRUX_OK;
}

crux_status_t crux_syslog_set_level(crux_log_level_t level)
{
    if ((uint32_t)level > (uint32_t)CRUX_LOG_DEBUG) {
        return CRUX_ERR_INVALID_ARGUMENT;
    }
    (void)atomic_set(&maximum_level, (atomic_val_t)level);
    return CRUX_OK;
}

void crux_syslog_set_security_events(bool enabled)
{
    (void)atomic_set(&security_events, enabled ? 1 : 0);
}

crux_status_t crux_syslog_get_status(crux_syslog_status_t *out)
{
    if (out == NULL) {
        return CRUX_ERR_INVALID_ARGUMENT;
    }
    k_spinlock_key_t key = k_spin_lock(&queue_lock);
    crux_syslog_status_t status = published;
    int64_t age_ms = k_uptime_get() - progress_ms;
    status.queued_bytes = (uint32_t)queue.used;
    k_spin_unlock(&queue_lock, key);
    status.progress_age_ms = age_ms > (int64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)age_ms;
    if (halted()) {
        status.state = CRUX_SYSLOG_OFF; /* The thread may never run again to say so. */
        status.error = CRUX_SYSLOG_ERROR_NONE;
    }
    *out = status;
    return CRUX_OK;
}
