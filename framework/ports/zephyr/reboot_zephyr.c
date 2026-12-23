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
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
#include "../../src/update_start.h"
#endif

#include <crux/reboot.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/kernel.h>

/* The device management band of the reference configuration (specification section 7.4). */
#define REBOOT_PRIORITY 12
/* A factory reset saves the configuration on this thread, so it has the stack of the Crux threads
 * that save. Not measured on a target. */
#define REBOOT_STACK_BYTES CONFIG_CRUX_THREAD_STACK_BYTES
/* The symbol goes down to 1024. By reading, the buffers and frames of Crux and the framework take
 * about 1.7 KB on this path, before the settings back end, the file system and the disk driver, so
 * the floor is the smallest default of the symbol. */
#define REBOOT_STACK_FLOOR_BYTES 4096
BUILD_ASSERT(REBOOT_STACK_BYTES >= REBOOT_STACK_FLOOR_BYTES,
             "CONFIG_CRUX_THREAD_STACK_BYTES is too small for a factory reset, which saves the "
             "configuration on the reboot thread");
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
#define REBOOT_RELOAD_MS (REBOOT_CALL_MS + REBOOT_PLANNED_STOP_MS + REBOOT_FACTORY_RESET_MS)

static K_THREAD_STACK_DEFINE(reboot_stack, REBOOT_STACK_BYTES);
static struct k_thread reboot_thread;
static bool started;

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

static void reboot_run(void *unused0, void *unused1, void *unused2)
{
    ARG_UNUSED(unused0);
    ARG_UNUSED(unused1);
    ARG_UNUSED(unused2);
    const int channel = crux_framework_supv_port_add_channel("reboot", REBOOT_RELOAD_MS);

    for (;;) {
        crux_framework_supv_port_feed_channel(channel);
        if (crux_framework_inject_thread_stalls("reboot")) {
            crux_framework_supv_port_stall();
        }
        k_msleep(REBOOT_IDLE_MS);
        crux_framework_supv_port_feed_channel(channel);
        crux_framework_reboot_policy_pass(&port);
        /* The pass returned, so no reset happened. */
        crux_framework_control_reset_abandoned();
    }
}

int crux_framework_reboot_port_start(void)
{
    if (started) {
        return -1;
    }
    started = true;
    (void)k_thread_create(&reboot_thread, reboot_stack, K_THREAD_STACK_SIZEOF(reboot_stack),
                          reboot_run, NULL, NULL, NULL, K_PRIO_PREEMPT(REBOOT_PRIORITY), 0,
                          K_NO_WAIT);
    (void)k_thread_name_set(&reboot_thread, "reboot");
    return 0;
}
