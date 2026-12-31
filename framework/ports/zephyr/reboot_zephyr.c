/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The framework's reboot thread (specification section 5.1, gap C14): it carries out a restart that
 * an operator requested through Crux Reboot, in place of a Crux reboot worker, which the framework
 * does not start. A composition with no worker calls crux_reboot_work_once() itself, as
 * <crux/reboot.h> documents, so the second policy check of a request runs on this thread just
 * before the reset, and only that check writes the operator reset marker (reboot_policy.h).
 *
 * The thread has a task watchdog channel and feeds it before and after each call. One call can wait
 * for Crux Reboot's lock, its delay and its settle wait (1 s, 1 s and 15 s at their defaults), plus
 * its polls, the policy call and its event, so the reload period is longer than that bound
 * (specification section 5.1). The policy call on this thread includes the planned stop of the
 * application and a factory reset, so the reload period adds the longest wait for each.
 *
 * With CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM the thread also runs the health check of a new
 * image after each pass (update_trial.h), on a feed of its own: the confirmation writes flash, and
 * the reset at the trial deadline waits, stops the application and resets the device. Before that
 * reset it reads a whole image, for which the progress reports of the update agent feed the
 * channel.
 *
 * With CONFIG_CRUX_FRAMEWORK_ALARM_RESET it also carries out the reset after an alarm that lasts
 * (alarm_reset.h), after each pass and on a feed of its own. That reset takes the steps of a
 * restart, so the reload period covers it. It does not stop SSH, whose stop waits without a bound
 * for a thread that may hang.
 *
 * Status: built in CI for the board and run on native_sim; never run on a board.
 */

#include "../../src/configuration_close.h"
#include "../../src/factory_reset.h"
#include "../../src/fault_injection.h"
#include "../../src/framework_control.h"
#include "../../src/reboot_policy.h"
#include "../../src/reboot_port.h"
#include "../../src/recovery.h"
#include "../../src/supervisor_port.h"
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE
#include "../../src/crash_store.h"
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
#include "../../src/log_file_start.h"
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
#include "../../src/update_start.h"
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_ALARM_RESET
#include "../../src/alarm_reset.h"
#include "../../src/app_restart.h"
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM
#include "../../src/update_trial.h"

#include <crux/system.h>
#endif
/* The two resets that no operator asked for wait for the records and the saves under way. */
#if defined(CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM) ||                                        \
    defined(CONFIG_CRUX_FRAMEWORK_ALARM_RESET)
#define UNASKED_RESET
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS
#include "../../src/network_settings_start.h"
#endif

#include <crux/security_event.h>
#endif

#include <crux/reboot.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/kernel.h>

/* The device management band of the reference configuration (specification section 7.4). */
#define REBOOT_PRIORITY 12
#ifdef CONFIG_CRUX_NETIF_RECEIVE_LIMIT
/* The lowest thread of the framework that a flood of received frames must not stop. The others of
 * the framework are above it. It still waits while it waits for a thread below the receive thread,
 * as for the SSH threads in a factory reset (docs/networking-contract.md, "Receive limit"). */
BUILD_ASSERT(CONFIG_NET_TC_RX_THREAD_BASE_PRIO > REBOOT_PRIORITY,
             "CONFIG_CRUX_NETIF_RECEIVE_LIMIT: a flood would stop the reboot thread. Set "
             "CONFIG_NET_TC_RX_THREAD_BASE_PRIO to 13 or more");
#endif
/* A factory reset saves the configuration on this thread, so it has the stack of the Crux threads
 * that save. Not measured on a target. */
#define REBOOT_STACK_BYTES CONFIG_CRUX_THREAD_STACK_BYTES
/* The symbol goes down to 1024. By reading, the buffers and frames of Crux and the framework take
 * about 1.7 KB on this path, before the settings back end, the file system and the disk driver, so
 * the floor is the smallest default of the symbol. The health check of a new image also verifies an
 * ECDSA signature here, as "update apply" does on the console thread, so its floor is the default
 * of an image with that console. */
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM
#define REBOOT_STACK_FLOOR_BYTES 8192
#else
#define REBOOT_STACK_FLOOR_BYTES 4096
#endif
BUILD_ASSERT(REBOOT_STACK_BYTES >= REBOOT_STACK_FLOOR_BYTES,
             "CONFIG_CRUX_THREAD_STACK_BYTES is too small for the reboot thread, which saves the "
             "configuration in a factory reset and verifies an image in the health check");
/* The pause between two calls when no request waits. */
#define REBOOT_IDLE_MS 500
/* Longer than one call of crux_reboot_work_once() at Crux's defaults (17 s) plus its polls. The
 * 13 s above that are for the removals and writes of a factory reset. */
#define REBOOT_CALL_MS 30000u
/*
 * The planned stop waits for the batch that the application thread is running, at most an operator
 * start and a stop after a reported fault, and then runs one stop. Each has its deadline, which the
 * supervisor enforces, so a valid slow stop ends before the channel expires, and a stop that
 * passes its deadline is recorded as that deadline, not as an expiry of this channel.
 */
#define REBOOT_PLANNED_STOP_MS                                                                     \
    ((uint32_t)CONFIG_CRUX_FRAMEWORK_DEADLINE_APP_MS +                                             \
     2u * (uint32_t)CONFIG_CRUX_FRAMEWORK_DEADLINE_STOP_MS)
/*
 * The waits of a factory reset. The SSH stop has no bound of its own: a session first leaves the
 * command or File service call that it is in, for which 5 s are allowed: the wait of a product
 * command for a running save, the longest known one, not measured. It then has the longer of 2 s
 * and the time limit of its reads and writes to send what is left. The end of saving has its total
 * (configuration_close.h).
 */
#ifdef CONFIG_CRUX_FRAMEWORK_SSH
#define REBOOT_SSH_STOP_MS (7000u + (uint32_t)CONFIG_CRUX_SSH_IO_TIMEOUT_MS)
#else
#define REBOOT_SSH_STOP_MS 0u
#endif
#define REBOOT_FACTORY_RESET_MS (REBOOT_SSH_STOP_MS + CONFIGURATION_CLOSE_WAIT_MS)
/* The waits for the log files: before every planned reset, and in a factory reset for the end of a
 * write. */
#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
#define REBOOT_LOG_SYNC_MS LOG_FILE_SYNC_MS
#define REBOOT_LOG_CLOSE_MS LOG_FILE_CLOSE_MS
#else
#define REBOOT_LOG_SYNC_MS 0u
#define REBOOT_LOG_CLOSE_MS 0u
#endif
/* The wait for the end of the crash record store, once in a planned reset. */
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE
#define REBOOT_CRASH_CLOSE_MS CRASH_STORE_CLOSE_MS
#else
#define REBOOT_CRASH_CLOSE_MS 0u
#endif
#define REBOOT_RELOAD_MS                                                                           \
    (REBOOT_CALL_MS + REBOOT_PLANNED_STOP_MS + REBOOT_FACTORY_RESET_MS + REBOOT_LOG_SYNC_MS +      \
     REBOOT_LOG_CLOSE_MS + REBOOT_CRASH_CLOSE_MS)

static K_THREAD_STACK_DEFINE(reboot_stack, REBOOT_STACK_BYTES);
static struct k_thread reboot_thread;
static bool started;
/* The watchdog channel of the thread, which alone writes it and feeds it. */
static int channel = -1;

static bool on_reboot_thread(void)
{
    return k_current_get() == &reboot_thread;
}

/* A thread of device management waits for the reboot thread's answer to a factory reset. */
static K_SEM_DEFINE(factory_reset_answer, 0, 1);

static bool wait_for_answer(uint32_t timeout_ms)
{
    return k_sem_take(&factory_reset_answer, K_MSEC(timeout_ms)) == 0;
}

static void give_answer(void)
{
    k_sem_give(&factory_reset_answer);
}

static const factory_reset_port_t factory_reset_port = {crux_reboot_request, wait_for_answer,
                                                        give_answer};

const factory_reset_port_t *crux_framework_reboot_port_factory_reset(void)
{
    return &factory_reset_port;
}

static void serve_requests(void)
{
    crux_framework_factory_reset_serve(&factory_reset_port);
}

static void marker_write(bool set)
{
    crux_framework_recovery_marker(set);
}

static bool work_once(void)
{
    return crux_reboot_work_once();
}

/* The framework allows a restart once no startup step can call the application's start
 * (framework_control.h). The planned reset first stops a running application with the reason
 * planned reset, which runs stop and then safe_state (specification sections 3.1 and 3.3); a stop
 * that fails or hangs is a hang, which the supervisor ends with the same reset. In an image with
 * the update commands an update that runs refuses the restart, and none begins between the last
 * check and the reset (update_start.h). */
static const reboot_policy_port_t port = {
    .on_reboot_thread = on_reboot_thread,
    .restart_allowed = crux_framework_control_may_restart,
    .planned_reset = crux_framework_control_planned_reset,
    .marker_write = marker_write,
    .serve_requests = serve_requests,
    .work_once = work_once,
    .request_ended = crux_framework_control_restart_ended,
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
    .reset_reserve = crux_framework_update_reset_reserve,
    .reset_release = crux_framework_update_reset_release,
    .refused_late = crux_framework_control_refused_late,
#endif
};

const reboot_policy_port_t *crux_framework_reboot_policy_port(void)
{
    return &port;
}

#ifdef UNASKED_RESET
/* The wait before a reset that no operator asked for, as long as Crux Reboot's own settle wait. */
#define SETTLE_MS 15000u
#define SETTLE_STEP_MS 100u

static bool save_pending(void)
{
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS
    return crux_framework_network_save_pending(NULL);
#else
    return false;
#endif
}

static bool unsettled(void)
{
    crux_security_event_stats_t events;

    if (save_pending()) {
        return true;
    }
    /* The records without a result yet, as Crux Reboot counts them. The counts wrap. */
    return crux_security_event_get_stats(&events) == CRUX_OK &&
           (int32_t)(events.emitted - events.delivered - events.log_errors) > 0;
}

/* Best effort. What still waits at the end of a trial is cut by the reset, as by a power loss: a
 * save that can never finish must not keep an image that is not healthy. The reset after an alarm
 * then waits longer for the save (alarm_hold()). */
static void settle(void)
{
    for (uint32_t waited = 0u; waited < SETTLE_MS && unsettled(); waited += SETTLE_STEP_MS) {
        k_msleep(SETTLE_STEP_MS);
    }
}
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_ALARM_RESET
static bool faulted(void)
{
    boot_fault_reason_t reason;
    char name[BOOT_NAME_SIZE];

    return crux_framework_supv_port_fault(&reason, name);
}

/* What holds this reset back besides the rules of alarm_reset.c: a stopped application, a fault, a
 * save of the network settings and the state of an update. A save of the web configuration, a file
 * transfer and a change of an account do not: this reset cuts what is left of them. */
static const char *alarm_hold(void)
{
    static const alarm_reset_checks_t alarm_checks = {
        .app_stopped = crux_framework_control_stopped_app,
        .faulted = faulted,
        .saving = save_pending,
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
        .update = crux_framework_update_holds_reset,
#endif
    };

    return crux_framework_alarm_reset_hold(crux_framework_supv_port_uptime_ms(), &alarm_checks);
}

static void alarm_device_reset(void)
{
    crux_framework_restart_after_alarm(crux_framework_alarm_reset_name());
}

static const char *alarm_reset(void)
{
    static const reboot_alarm_reset_t alarm = {
        .hold = alarm_hold,
        .settle = settle,
        .begin = crux_framework_alarm_reset_begin,
        .reset = alarm_device_reset,
    };

    return crux_framework_reboot_alarm_reset(&port, &alarm);
}

static const alarm_reset_port_t alarm_reset_port = {crux_framework_supv_port_uptime_ms,
                                                    alarm_reset};
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM
static void trial_device_reset(void)
{
    (void)crux_system_reset();
}

static const char *trial_reset(void)
{
    static const reboot_trial_reset_t trial = {
        .settle = settle,
        .wanted = crux_framework_update_trial_wanted,
        .kept = crux_framework_update_trial_kept,
        .reset = trial_device_reset,
    };

    return crux_framework_reboot_policy_trial_reset(&port, &trial);
}

static void trial_start(void)
{
    static const image_trial_config_t config = {
        .deadline_ms = (uint64_t)CONFIG_CRUX_FRAMEWORK_UPDATE_TRIAL_DEADLINE_S * 1000u,
        .stable_period_ms = (uint64_t)CONFIG_CRUX_FRAMEWORK_STABLE_PERIOD_S * 1000u,
    };
    static const update_trial_port_t trial = {crux_framework_control_image_health,
                                              crux_framework_supv_port_uptime_ms, trial_reset};

    crux_framework_update_trial_start(&config, &trial);
}
#endif

static void reboot_run(void *unused0, void *unused1, void *unused2)
{
    ARG_UNUSED(unused0);
    ARG_UNUSED(unused1);
    ARG_UNUSED(unused2);
    channel = crux_framework_supv_port_add_channel("reboot", REBOOT_RELOAD_MS);

    for (;;) {
        crux_framework_supv_port_feed_channel(channel);
        if (crux_framework_inject_thread_stalls("reboot")) {
            crux_framework_supv_port_stall();
        }
        k_msleep(REBOOT_IDLE_MS);
        crux_framework_supv_port_feed_channel(channel);
        crux_framework_reboot_policy_pass(&port);
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM
        crux_framework_supv_port_feed_channel(channel);
        crux_framework_update_trial_pass();
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_ALARM_RESET
        crux_framework_supv_port_feed_channel(channel);
        crux_framework_alarm_reset_pass(&alarm_reset_port);
#endif
        /* The pass returned, so no reset happened. */
        crux_framework_control_reset_abandoned();
    }
}

void crux_framework_reboot_port_progress(void)
{
    if (k_current_get() == &reboot_thread) {
        crux_framework_supv_port_feed_channel(channel);
    }
}

int crux_framework_reboot_port_start(void)
{
    if (started) {
        return -1;
    }
    started = true;
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM
    trial_start();
#endif
    (void)k_thread_create(&reboot_thread, reboot_stack, K_THREAD_STACK_SIZEOF(reboot_stack),
                          reboot_run, NULL, NULL, NULL, K_PRIO_PREEMPT(REBOOT_PRIORITY), 0,
                          K_NO_WAIT);
    (void)k_thread_name_set(&reboot_thread, "reboot");
    return 0;
}
