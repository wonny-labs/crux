/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The start function of the framework: the step table of the services that the build
 * turns on, run by the portable startup sequence (startup.h), of <crux/framework.h>, and the
 * application interface of <crux/app.h>. Each service is reached through its port, whose
 * implementation is in the composition zone (framework/compose) or the adapter zone
 * (framework/ports/zephyr) of the module, so this file includes no Zephyr header.
 *
 * Steps, with the numbers of specification section 4.1 where a step is one of them:
 *   clock (1)       the Crux monotonic clock answers. Required: without it nothing can be timed.
 *                   With health supervision it also reads the reset cause once, keeps the copy and
 *                   clears the flags (gap C2), reads the retained region, updates the boot counter
 *                   and decides normal boot or safe mode (sections 5.1 and 5.2).
 *   supervisor (2)  with health supervision: the supervisor thread, which arms the hardware
 *                   watchdog with the one timeout T (gap C3) and supervises the steps after it.
 *   reset record    with the partition crux_framework_reset_record: the check of the record, before
 *                   anything mounts or formats the volume (reset_report.h).
 *   reset input     with CONFIG_CRUX_FRAMEWORK_RESET_INPUT: whether a person asks for a factory
 *                   reset (reset_input.h). Not skipped in safe mode, because it is the way back
 *                   for a device whose passwords are lost.
 *   storage access (3, 4)  security events, the realtime clock, the storage mount and the two
 *                   roots of the credential store, the application data root when there is an
 *                   application, the credential store, the factory reset that the reset input
 *                   asked for, which ends in a restart, configuration saving and Access, then,
 *                   with web management, the TLS certificate (management_port.h, core part).
 *                   With network settings the framework then applies the saved or the default
 *                   address to the interface (network_settings_start.h).
 *   app init (5)    with an application: its init on the application thread, which
 *                   registers its channel requirements, status items and parameter table; in safe
 *                   mode the application is held instead. Left out with no application.
 *   web management (6, 7, 10)  Crux Reboot with the framework's policy, with network settings
 *                   their service and its worker, with the update commands the update agent and
 *                   the event of the last update's outcome (update_start.h), the configuration
 *                   service with the application's parameter table, the status service with the
 *                   captured reset cause and the framework's and the application's items, then,
 *                   with web management, the TLS material, sessions and web management and the
 *                   HTTPS listener (management_port.h, services part); then the framework's
 *                   reboot thread. Without web management the step is named "device services".
 *   file area       with CONFIG_CRUX_FRAMEWORK_FILE_AREA, in an image whose SSH step does not start
 *                   it for SFTP, and in every image with the update commands, whose serial console
 *                   reads the area: the Crux File service with its area, and that of the log
 *                   files when they are built (file_area_port.h). It needs the services part, and
 *                   comes before the command line because no operation of the File service may
 *                   run before its start returned. So a start that hangs at every boot keeps the
 *                   serial console out of reach, as one of the step storage access does. It also
 *                   runs in safe mode.
 *   command line (9)  the command tables of the image's modules to the Crux registry, with the
 *                   guard of the application commands, then the Crux serial console on the UART of
 *                   the alias crux-serial0, with its first-account setup.
 *                   It needs Access and the configuration and status services, so it runs only when
 *                   the services part started them, with or without web management (cli_port.h).
 *   ssh             with CONFIG_CRUX_FRAMEWORK_SSH: with SFTP the file area (file_area_port.h),
 *                   unless its own step started it, then the Crux SSH server (ssh_port.h). It
 *                   needs the services part and, with the command line over SSH, the registry of
 *                   the command line step. Not skipped in safe mode: it is a management path.
 *   time synchronisation (8)  the SNTP thread that sets the Crux Time realtime clock; left out
 *                   in safe mode.
 *   start prerequisites (11)  with an application: the health of the start prerequisites
 *                   (Kconfig CONFIG_CRUX_FRAMEWORK_PREREQUISITE_*). Left out with no application.
 *   application (12)  with health supervision: unless held, the activation of the application's
 *                   channels and its start, on the application thread; startup supervision ends
 *                   when start returns, or when the step decides not to call it.
 * Each step after the supervisor has a software deadline (Kconfig), which the supervisor
 * enforces. Without an application the two management steps run one after the other. The network
 * interface has its static address before main() (the Zephyr network configuration library, which
 * does not wait for the link); with network settings that is the default address, which the storage
 * step replaces with the saved one. Crux Logging needs no start. A step after the clock that fails
 * is reported and the device runs without that service.
 *
 * The application thread (app_port.h) runs init, start and stop, and the operator stop and start
 * and the stop of a reported fault after startup; the supervisor calls safe_state after it has
 * latched a fault (section 4.3). The application contract (app_contract.h) holds the order of those
 * calls and their clean-up.
 */

#include <crux/app.h>

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/logging.h>
#include <crux/status.h>
#include <crux/time.h>

#include "startup.h"

#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS
#include "framework_events.h"
#include "management_policy.h"
#include "management_port.h"
#ifdef CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES
#include "product_roles.h"
#endif
#include "service_progress.h"

#ifdef CONFIG_CRUX_FRAMEWORK_RESET_RECORD
#include "reset_record.h"
#include "reset_report.h"
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_RESET_INPUT
#include "reset_hold.h"
#include "reset_input.h"
#endif
#include "storage_port.h"
#include <crux/app_management.h>
#include <crux/security_event.h>

/* The versions that the status service reports come from the build (framework/CMakeLists.txt), and
 * a build without them stops here, because the port refuses a start without a valid text. */
#ifndef CRUX_FRAMEWORK_PLATFORM_VERSION
#error "the status service needs CRUX_FRAMEWORK_PLATFORM_VERSION from framework/CMakeLists.txt"
#endif
#ifndef CRUX_FRAMEWORK_PROJECT_VERSION
#error "the status service needs CRUX_FRAMEWORK_PROJECT_VERSION from framework/CMakeLists.txt"
#endif
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_CLI_SERIAL
#include "cli_port.h"
#endif

/* The step "file area" starts the area, except in an image whose SSH step does so for SFTP. With
 * the update commands it always does: the serial console can read the area before SSH starts. */
#ifdef CONFIG_CRUX_FRAMEWORK_FILE_AREA
#include "file_area_port.h"
#ifndef FILE_AREA_PORT_SFTP
#define FILE_AREA_STEP 1
#elif defined(CONFIG_CRUX_FRAMEWORK_UPDATE)
#define FILE_AREA_STEP 1
#define FILE_AREA_BEFORE_SSH 1
#endif
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_SSH
#include "device_state.h"
#include "ssh_port.h"
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
#include "log_file_start.h"
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_TIME_SYNC
#include "time_sync.h"
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
#include <crux/system.h>

#include "app_commands.h"
#include "app_contract.h"
#include "app_port.h"
#include "app_requests.h"
#include "boot_record.h"
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_RECORD
#include "crash_port.h"
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE
#include "crash_store.h"
#define STORES_CRASHES true
#else
#define STORES_CRASHES false
#endif
#include "device_state.h"
#include "fault_injection.h"
#include "framework_control.h"
#include "framework_status.h"
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS
#include "network_second_start.h"
#include "network_settings_start.h"
#endif
#include "recovery.h"
#include "service_alarm.h"
#include "storage_worker_port.h"
#include "supervision.h"
#include "supervision_compose.h"
#include "supervisor_port.h"

#ifdef CONFIG_CRUX_NETIF
#include <crux/netif.h>
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_ALARM_RESET
#include "alarm_reset.h"
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_REBOOT
#include "reboot_port.h"
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
#include "update_start.h"
#endif

/* The identity of the image, from the build (framework/CMakeLists.txt): another image clears the
 * boot counter (section 5.1). */
#ifndef CRUX_FRAMEWORK_IMAGE_ID_TEXT
#error "health supervision needs CRUX_FRAMEWORK_IMAGE_ID_TEXT from framework/CMakeLists.txt"
#endif

_Static_assert(CONFIG_CRUX_FRAMEWORK_WATCHDOG_TIMEOUT_MS >=
                   2 * CONFIG_CRUX_FRAMEWORK_SUPERVISOR_PERIOD_MS,
               "the watchdog timeout T must cover the supervisor's period with a margin");
_Static_assert(CONFIG_CRUX_FRAMEWORK_SAFE_MODE_THRESHOLD >= 1 &&
                   CONFIG_CRUX_FRAMEWORK_SAFE_MODE_THRESHOLD <= BOOT_COUNTER_MAX,
               "the safe-mode threshold must fit the boot counter");
_Static_assert(CONFIG_CRUX_FRAMEWORK_APP_RESTART_LIMIT >= 0 &&
                   CONFIG_CRUX_FRAMEWORK_APP_RESTART_LIMIT <= UINT8_MAX,
               "the restart limit must fit boot_input_t");

/* The public enumerations mirror the portable core's, value for value. */
_Static_assert((int)CRUX_FRAMEWORK_SERVICE_COUNT == (int)SERVICE_COUNT &&
                   (int)CRUX_FRAMEWORK_SERVICE_CLI == (int)SERVICE_COMMAND_LINE &&
                   (int)CRUX_FRAMEWORK_SERVICE_NETWORK == (int)SERVICE_NETWORK,
               "the public services follow service_id_t");
_Static_assert((int)CRUX_FRAMEWORK_HEALTH_FAILED == (int)SERVICE_FAILED &&
                   (int)CRUX_FRAMEWORK_HEALTH_ABSENT == (int)SERVICE_ABSENT,
               "the public health values follow service_health_t");
_Static_assert((int)CRUX_FRAMEWORK_STATE_RECOVERY == (int)CRUX_FRAMEWORK_DEVICE_RECOVERY &&
                   (int)CRUX_FRAMEWORK_STATE_STARTING == (int)CRUX_FRAMEWORK_DEVICE_STARTING,
               "the public framework states follow crux_framework_device_state_t");
_Static_assert((int)CRUX_APP_STOP_FAULT == (int)APP_STOP_FAULT &&
                   (int)CRUX_APP_STOP_OPERATOR == (int)APP_STOP_OPERATOR &&
                   (int)CRUX_APP_STOP_PLANNED_RESET == (int)APP_STOP_PLANNED_RESET,
               "the public stop reasons follow app_stop_reason_t");

#define DEADLINE_MANAGEMENT_MS ((uint32_t)CONFIG_CRUX_FRAMEWORK_DEADLINE_MANAGEMENT_MS)
#define DEADLINE_COMMAND_LINE_MS ((uint32_t)CONFIG_CRUX_FRAMEWORK_DEADLINE_CLI_MS)
#define DEADLINE_TIME_SYNC_MS ((uint32_t)CONFIG_CRUX_FRAMEWORK_DEADLINE_TIME_SYNC_MS)
#ifdef CONFIG_CRUX_FRAMEWORK_SSH
#define DEADLINE_SSH_MS ((uint32_t)CONFIG_CRUX_FRAMEWORK_DEADLINE_SSH_MS)
/* How long SSH may make no progress before the alarm: longer than the longest correct step of a
 * connection, such as a password check, a key exchange or a command that waits for the volume. A
 * starting value, not measured. */
#define ALARM_SSH_MS 60000u
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_RESET_INPUT
/* The longest that the hold rule takes, and 5 s for a slow input and the write of the record. */
#define DEADLINE_RESET_INPUT_MS                                                                    \
    ((uint32_t)CONFIG_CRUX_FRAMEWORK_RESET_INPUT_HOLD_S * 1000u + RESET_HOLD_GRACE_MS +            \
     RESET_HOLD_RELEASE_MS + 5000u)
#endif
#define DEADLINE_INIT_MS ((uint32_t)CONFIG_CRUX_FRAMEWORK_DEADLINE_INIT_MS)
#define DEADLINE_APPLICATION_MS ((uint32_t)CONFIG_CRUX_FRAMEWORK_DEADLINE_APP_MS)
#define DEADLINE_STOP_MS ((uint32_t)CONFIG_CRUX_FRAMEWORK_DEADLINE_STOP_MS)
#define STABLE_PERIOD_MS ((uint64_t)CONFIG_CRUX_FRAMEWORK_STABLE_PERIOD_S * 1000u)

/* The framework's own task watchdog channels, seven at most: the reboot thread, the storage worker
 * and one per Crux service thread that the framework starts (gap C8: the security event drain with
 * Access, the two web workers with web management, the network settings worker with network
 * settings, the console with the command line). Time synchronisation and SSH have none, because
 * their hang raises an alarm only (service_alarm.h). The application's requirements share the rest
 * of the table (section 4.4, "Capacity"). The Crux service channels are reserved whether or not
 * their thread starts, so the application's capacity does not depend on the boot. */
#ifdef CONFIG_CRUX_FRAMEWORK_REBOOT
#define CHANNELS_REBOOT 1u
#else
#define CHANNELS_REBOOT 0u
#endif
#if defined(CONFIG_CRUX_FRAMEWORK_ACCESS) && defined(CONFIG_CRUX_THREAD)
#define SERVICE_PROGRESS_ON 1
#ifdef CONFIG_CRUX_FRAMEWORK_MANAGEMENT
#define CHANNELS_CRUX_MANAGEMENT 3u
#else
#define CHANNELS_CRUX_MANAGEMENT 1u
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_CLI_SERIAL
#define CHANNELS_CRUX_CONSOLE 1u
#else
#define CHANNELS_CRUX_CONSOLE 0u
#endif
#else
#define CHANNELS_CRUX_MANAGEMENT 0u
#define CHANNELS_CRUX_CONSOLE 0u
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS
#define CHANNELS_CRUX_NETWORK 1u
#else
#define CHANNELS_CRUX_NETWORK 0u
#endif
/* The storage worker, with Access (gap C15). */
#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS
#define CHANNELS_STORAGE 1u
#else
#define CHANNELS_STORAGE 0u
#endif
#define CHANNELS_FRAMEWORK                                                                         \
    (CHANNELS_REBOOT + CHANNELS_CRUX_MANAGEMENT + CHANNELS_CRUX_CONSOLE + CHANNELS_CRUX_NETWORK +  \
     CHANNELS_STORAGE)
#define CHANNELS_LIMIT                                                                             \
    ((size_t)CONFIG_TASK_WDT_CHANNELS < (size_t)SUPERVISION_CHANNELS_MAX                           \
         ? (size_t)CONFIG_TASK_WDT_CHANNELS                                                        \
         : (size_t)SUPERVISION_CHANNELS_MAX)
#define CHANNELS_APPLICATION                                                                       \
    (CHANNELS_LIMIT > CHANNELS_FRAMEWORK ? CHANNELS_LIMIT - CHANNELS_FRAMEWORK : 0u)
_Static_assert(CHANNELS_LIMIT >= CHANNELS_FRAMEWORK,
               "CONFIG_TASK_WDT_CHANNELS is below the framework's own channels (section 4.4)");

/* The start prerequisites and runtime dependencies of the build (section 7.1), one bit per
 * service_id_t. framework/CMakeLists.txt refuses a build that selects a service it leaves out. */
static const uint32_t prerequisites = 0u
#ifdef CONFIG_CRUX_FRAMEWORK_PREREQUISITE_NETWORK
                                      | (1u << SERVICE_NETWORK)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_PREREQUISITE_STORAGE
                                      | (1u << SERVICE_STORAGE)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_PREREQUISITE_ACCESS
                                      | (1u << SERVICE_ACCESS)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_PREREQUISITE_CONFIGURATION
                                      | (1u << SERVICE_CONFIGURATION)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_PREREQUISITE_TIME
                                      | (1u << SERVICE_TIME)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_PREREQUISITE_WEB
                                      | (1u << SERVICE_WEB)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_PREREQUISITE_CLI
                                      | (1u << SERVICE_COMMAND_LINE)
#endif
    ;

static const uint32_t dependencies = 0u
#ifdef CONFIG_CRUX_FRAMEWORK_DEPENDENCY_NETWORK
                                     | (1u << SERVICE_NETWORK)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_DEPENDENCY_STORAGE
                                     | (1u << SERVICE_STORAGE)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_DEPENDENCY_ACCESS
                                     | (1u << SERVICE_ACCESS)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_DEPENDENCY_CONFIGURATION
                                     | (1u << SERVICE_CONFIGURATION)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_DEPENDENCY_TIME
                                     | (1u << SERVICE_TIME)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_DEPENDENCY_WEB
                                     | (1u << SERVICE_WEB)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_DEPENDENCY_CLI
                                     | (1u << SERVICE_COMMAND_LINE)
#endif
    ;

/* The requests of the application thread (app_port.h). */
#define REQUEST_INIT 0x01u
#define REQUEST_START 0x02u
#define REQUEST_OPERATOR 0x04u /* the request itself is in fw.requests (app_requests.h) */
#define REQUEST_FAULT 0x10u
#define REQUEST_PLANNED_STOP 0x20u
#else
#define DEADLINE_MANAGEMENT_MS 0u
#define DEADLINE_COMMAND_LINE_MS 0u
#define DEADLINE_TIME_SYNC_MS 0u
#define DEADLINE_SSH_MS 0u
#endif

#define LOG_TAG "framework"

/* Step names, as the log and the last-fault record name them. The record keeps the first 15 bytes
 * (BOOT_NAME_SIZE), so the names of the application's steps and calls fit in 15. */
/* The table below spells its names out; these are the same texts, for hook_skipped() and report().
 */
#define STEP_APPLICATION_INIT "app init"
#define STEP_PREREQUISITES "start prerequisites"
#define STEP_FILE_AREA "file area"
#define STEP_SSH "ssh"
#define CALL_OPERATOR_START "app start"

static void say(crux_log_level_t level, const char *text)
{
    (void)crux_log_write(level, LOG_TAG, text);
}

#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
/* The handle that the application's entries receive. */
struct crux_app_context {
    const crux_app_t *app;
};

/* What the steps learn and the status service shows. The fields without atomics are written by the
 * start function in step 1, before the threads and the status service that read them start, or by
 * the application thread only; the others are read by the supervisor thread, the status service and
 * the application's threads while the steps run. */
static struct {
    crux_status_t cause_status;
    crux_reset_cause_t cause;
    recovery_boot_t boot;
    atomic_bool safe_mode;
    atomic_bool armed;
    atomic_bool startup_done;
    atomic_int state;
    atomic_int health[SERVICE_COUNT];
    /* The file area or SSH, which are no service_id_t, or the roles of the product. */
    atomic_bool management_step_failed;
#ifdef CONFIG_CRUX_FRAMEWORK_SSH
    atomic_int ssh_health;
#endif
#ifdef SERVICE_PROGRESS_ON
    bool progress_registered; /* the start function's thread only */
#endif
    boot_stability_t stability;
    crux_framework_device_state_t logged;
    /* The application. */
    struct crux_app_context context;
    app_contract_t app;
    app_requests_t requests; /* operator requests and the gate of a planned reset */
    app_run_t start_result;  /* written by the application thread before it completes a call */
    atomic_int data_root;
    service_health_t reported[SERVICE_COUNT]; /* the supervisor's last report of a dependency */
} fw;

static void capture_reset_cause(void)
{
    char text[CRUX_LOG_TEXT_MAX];
    crux_reset_cause_t cause = {0u, 0u};

    fw.cause_status = crux_system_reset_cause_get(&cause);
    fw.cause = cause;
    if (fw.cause_status != CRUX_OK) {
        (void)snprintf(text, sizeof text, "reset cause unavailable status=%d",
                       (int)fw.cause_status);
        say(CRUX_LOG_WARN, text);
        return;
    }
    /* The copy is kept, also for the fatal error handler, so the flags can go: one read and one
     * clear per boot (gap C2). */
    crux_framework_recovery_cause(cause.causes);
    const crux_status_t cleared = crux_system_reset_cause_clear();

    (void)snprintf(text, sizeof text, "reset cause=0x%03lx supported=0x%03lx captured, flags %s",
                   (unsigned long)cause.causes, (unsigned long)cause.supported,
                   cleared == CRUX_OK ? "cleared" : "not cleared");
    say(cleared == CRUX_OK ? CRUX_LOG_INFO : CRUX_LOG_WARN, text);
}

/* The crash record of the fault that this start reports: which code failed. text is the
 * caller's, to save stack. The dump stays in RAM for a debug probe. */
static void say_crash_record(const boot_fault_t *fault, char text[CRUX_LOG_TEXT_MAX])
{
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_RECORD
    static crash_report_t report; /* large for the stack of the start thread */

    crux_framework_crash_port_read(&report);
    if (!crux_framework_crash_matches(&report, fault)) {
        return;
    }
    for (unsigned line = 0; line < CRASH_LINES; line++) {
        if (crux_framework_crash_line(&report, line, text, CRUX_LOG_TEXT_MAX)) {
            say(CRUX_LOG_WARN, text);
        }
    }
#else
    (void)fault;
    (void)text;
#endif
}

static void decide_boot(void)
{
    char text[CRUX_LOG_TEXT_MAX];
    char fault[64];
    const boot_decision_t *decision = &fw.boot.decision;

    crux_framework_recovery_boot(fw.cause_status == CRUX_OK, fw.cause.causes,
                                 crux_framework_boot_image_id(CRUX_FRAMEWORK_IMAGE_ID_TEXT),
                                 (uint8_t)CONFIG_CRUX_FRAMEWORK_SAFE_MODE_THRESHOLD,
                                 (uint8_t)CONFIG_CRUX_FRAMEWORK_APP_RESTART_LIMIT, &fw.boot);
    atomic_store(&fw.safe_mode, decision->safe_mode);
    (void)snprintf(text, sizeof text, "boot class=%s counter=%u threshold=%u safe mode=%s %s",
                   crux_framework_boot_class_name(decision->boot_class),
                   (unsigned)decision->region.counter,
                   (unsigned)CONFIG_CRUX_FRAMEWORK_SAFE_MODE_THRESHOLD,
                   atomic_load(&fw.safe_mode) ? "yes" : "no",
                   fw.boot.retained ? "retained region" : "no retained region");
    say(atomic_load(&fw.safe_mode) || decision->boot_class == BOOT_CLASS_FAULT ? CRUX_LOG_WARN
                                                                               : CRUX_LOG_INFO,
        text);
    if (decision->fault_reported) {
        crux_framework_recovery_last_fault_text(fault, sizeof fault);
    }
    if (decision->fault_reported && decision->fault.reason == BOOT_FAULT_RESTART) {
        /* In a row: with no successful boot, no fault and nothing else that clears the counter. */
        (void)snprintf(text, sizeof text, "last %s in a row=%lu limit=%u", fault,
                       (unsigned long)decision->fault.detail,
                       (unsigned)CONFIG_CRUX_FRAMEWORK_APP_RESTART_LIMIT);
        say(decision->boot_class == BOOT_CLASS_FAULT ? CRUX_LOG_WARN : CRUX_LOG_INFO, text);
    } else if (decision->fault_reported) {
        (void)snprintf(text, sizeof text, "last fault %s sequence=%lu", fault,
                       (unsigned long)decision->fault.sequence);
        say(CRUX_LOG_WARN, text);
        say_crash_record(&decision->fault, text);
    }
#ifdef CONFIG_CRUX_FRAMEWORK_ALARM_RESET
    const alarm_reset_boot_t before = {
        .boot_class = decision->boot_class,
        .region_valid = fw.boot.region_valid,
        .cause_captured = fw.cause_status == CRUX_OK,
        .causes = fw.cause.causes,
        .supported = fw.cause.supported,
    };

    crux_framework_alarm_reset_init((uint32_t)CONFIG_CRUX_FRAMEWORK_ALARM_RESET_DELAY_S * 1000u,
                                    crux_framework_alarm_reset_after_own(&before));
#endif
}
#endif

static int phase_clock(void)
{
    crux_monotonic_time_t now;

    if (crux_monotonic_now(&now) != CRUX_OK) {
        return -1;
    }
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    capture_reset_cause();
    decide_boot();
#endif
    return 0;
}

#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
static void set_health(service_id_t service, service_health_t health)
{
    atomic_store(&fw.health[service], (int)health);
}

/* The health that the device state, the start decision, the status service and the
 * application see: the service's own, unless a scenario injected it down. Time synchronisation that
 * started is healthy while its last round left the clock synchronised and its thread makes
 * progress: a thread that hangs cannot say that its clock went stale. */
static service_health_t health_of(int service)
{
    if (crux_framework_inject_service_down(service)) {
        return SERVICE_FAILED;
    }
    const service_health_t health = (service_health_t)atomic_load(&fw.health[service]);

#ifdef CONFIG_CRUX_FRAMEWORK_TIME_SYNC
    if (service == SERVICE_TIME && health == SERVICE_DEGRADED &&
        crux_framework_time_sync_healthy() && !crux_framework_alarm_late(SERVICE_ALARM_TIME)) {
        return SERVICE_HEALTHY;
    }
#endif
    return health;
}

static bool application_present(void)
{
    return crux_framework_contract_state(&fw.app) != APP_ABSENT;
}

#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS
/* The parameter table that the configuration service started with (gap C20). The start thread
 * writes the table and its count once, before it sets parameters_given; the application and
 * supervisor threads read them only after they saw parameters_given. The table stays borrowed for
 * the program's life, because the service keeps pointing at it after a withdrawal. */
static const void *given_parameters;
static size_t given_parameter_count;
static atomic_bool parameters_given;
static atomic_bool parameters_withdrawn;
/* One withdrawal at a time, whichever thread runs it. */
static atomic_flag withdrawing = ATOMIC_FLAG_INIT;

/* After the framework released the application's registrations (a fault, a failed start or a
 * failed init, app_contract.h), withdraw its parameters from the configuration service, so that a
 * read answers them as missing. Called on the application thread after each batch and on the
 * supervisor thread once per period, which retries a withdrawal that waited for the service's lock.
 */
static void withdraw_released_parameters(void)
{
    if (!atomic_load(&parameters_given) || atomic_load(&parameters_withdrawn) ||
        crux_framework_contract_items_available(&fw.app) ||
        atomic_flag_test_and_set(&withdrawing)) {
        return;
    }
    const management_port_status_t status =
        crux_framework_mgmt_port_withdraw(given_parameters, given_parameter_count);

    if (status == MANAGEMENT_PORT_OK) {
        atomic_store(&parameters_withdrawn, true);
        say(CRUX_LOG_INFO, "application parameters withdrawn");
    } else if (status != MANAGEMENT_PORT_ERR_NOT_READY) {
        char text[CRUX_LOG_TEXT_MAX];

        /* Not retried: the service refused for a reason that another call would not change. */
        atomic_store(&parameters_withdrawn, true);
        (void)snprintf(text, sizeof text, "application parameters not withdrawn result=%d",
                       (int)status);
        say(CRUX_LOG_ERROR, text);
    }
    atomic_flag_clear(&withdrawing);
}
#else
static void withdraw_released_parameters(void)
{
}
#endif

/* The network's health from Crux NetIf (section 4.7): healthy with the link up and an address,
 * failed when the interface is not up or cannot be read, degraded otherwise. With network settings
 * it is the worse of that, of what the boot made of the settings and, with DHCP, of the lease
 * (network_settings_start.h). */
static void update_network_health(void)
{
#if defined(CONFIG_CRUX_NETIF) || defined(CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS)
    service_health_t health = SERVICE_ABSENT;
#ifdef CONFIG_CRUX_NETIF
    crux_netif_status_t status;

    health = SERVICE_FAILED;
    if (crux_netif_get_status(&status) == CRUX_OK && status.administrative_up) {
        health = status.link == CRUX_NETIF_LINK_UP && status.ipv4_available ? SERVICE_HEALTHY
                                                                            : SERVICE_DEGRADED;
    }
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS
    crux_framework_network_follow_lease();
    health = crux_framework_network_health(health);
#endif
    set_health(SERVICE_NETWORK, health);
#endif
}

static bool prerequisites_healthy(void)
{
    for (int service = 0; service < SERVICE_COUNT; service++) {
        if ((prerequisites & (1u << (unsigned)service)) != 0u &&
            health_of(service) != SERVICE_HEALTHY) {
            return false;
        }
    }
    return true;
}

/* The runtime dependencies whose health changed since the last report: one log line each, which the
 * status service's health items and crux_app_service_health() show as well (section 4.7). */
static void report_dependencies(void)
{
    for (int service = 0; service < SERVICE_COUNT; service++) {
        const service_health_t health = health_of(service);

        if ((dependencies & (1u << (unsigned)service)) == 0u || health == fw.reported[service]) {
            continue;
        }
        char text[CRUX_LOG_TEXT_MAX];

        fw.reported[service] = health;
        (void)snprintf(text, sizeof text, "runtime dependency %s health=%s",
                       crux_framework_service_id_name((service_id_t)service),
                       crux_framework_service_health_name(health));
        say(health == SERVICE_HEALTHY ? CRUX_LOG_INFO : CRUX_LOG_WARN, text);
    }
}

#ifdef CONFIG_CRUX_FRAMEWORK_ALARM_RESET
#define ALARM_FOLLOWS "reset if it lasts"
#else
#define ALARM_FOLLOWS "alarm only, no reset"
#endif

/* The services whose hang does not reset the device at once (section 4.3): one warning when one
 * makes no progress for its limit, and one line when the progress returns. */
static void report_alarms(uint64_t now_ms)
{
    for (int alarm = 0; alarm < SERVICE_ALARM_COUNT; alarm++) {
        service_alarm_report_t report;
        char text[CRUX_LOG_TEXT_MAX];

        if (!crux_framework_alarm_check((service_alarm_t)alarm, now_ms, &report)) {
            continue;
        }
        (void)snprintf(text, sizeof text,
                       report.late ? "no progress service=%s age=%lu ms: " ALARM_FOLLOWS
                                   : "progress again service=%s after=%lu ms",
                       report.name, (unsigned long)report.age_ms);
        say(report.late ? CRUX_LOG_WARN : CRUX_LOG_INFO, text);
    }
#ifdef CONFIG_CRUX_FRAMEWORK_ALARM_RESET
    crux_framework_alarm_reset_watch(now_ms);
#endif
}

/* Once per supervisor period, on the supervisor thread: the alarms, the network's health, the
 * device state, the runtime dependencies and the successful boot (section 5.2). */
static void supervisor_tick(uint64_t now_ms)
{
    crux_framework_device_inputs_t inputs = {
        .startup_done = atomic_load(&fw.startup_done),
        .safe_mode = atomic_load(&fw.safe_mode),
        .watchdog_armed = atomic_load(&fw.armed),
#ifdef CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG
        .watchdog_optional = true,
#else
        .watchdog_optional = false,
#endif
        .required = prerequisites | dependencies,
    };

    report_alarms(now_ms);
#if defined(CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS) && defined(CONFIG_CRUX_NETWORK_SETTINGS_SECOND)
    crux_framework_port2_follow(now_ms);
#endif
    update_network_health();
    for (int service = 0; service < SERVICE_COUNT; service++) {
        inputs.health[service] = health_of(service);
    }
    const crux_framework_device_state_t state = crux_framework_device_decide_state(&inputs);

    atomic_store(&fw.state, (int)state);
    if (state != fw.logged) {
        char text[CRUX_LOG_TEXT_MAX];

        fw.logged = state;
        (void)snprintf(text, sizeof text, "device state=%s",
                       crux_framework_device_state_name(state));
        say(state == CRUX_FRAMEWORK_DEVICE_OPERATIONAL ? CRUX_LOG_INFO : CRUX_LOG_WARN, text);
    }
    if (inputs.startup_done && application_present()) {
        report_dependencies();
    }
    withdraw_released_parameters();
    if (crux_framework_boot_stability_update(
            &fw.stability,
            crux_framework_boot_success_conditions(state, crux_framework_contract_state(&fw.app)),
            now_ms, STABLE_PERIOD_MS)) {
        crux_framework_recovery_clear_counter();
        say(CRUX_LOG_INFO, "successful boot: boot counter cleared");
    }
    if (inputs.startup_done && crux_framework_inject_fatal_due()) {
        say(CRUX_LOG_WARN, "fault injection: fatal error in the supervisor thread");
        crux_framework_supv_port_fatal();
    }
}

/* On the supervisor thread, once a fault is latched and its record written: the application's
 * safe_state when init has succeeded (sections 4.3 and 4.4), best effort. The application's threads
 * may still run and overwrite outputs until the reset (section 3.3). */
static void supervisor_latched(void)
{
    /* First, so that the guard refuses every command of the application from here on. */
    crux_framework_contract_latch_fault(&fw.app);
    if (crux_framework_contract_safe_state(&fw.app)) {
        say(CRUX_LOG_WARN, "application safe state requested by the supervisor");
    }
}

static int phase_supervisor(void)
{
    char text[CRUX_LOG_TEXT_MAX];
    const supervisor_port_config_t config = {
        .timeout_ms = (uint32_t)CONFIG_CRUX_FRAMEWORK_WATCHDOG_TIMEOUT_MS,
        .period_ms = (uint32_t)CONFIG_CRUX_FRAMEWORK_SUPERVISOR_PERIOD_MS,
        .tick = supervisor_tick,
        .latched = supervisor_latched,
    };
    int watchdog_status = 0;
    const supervisor_port_status_t status =
        crux_framework_supv_port_start(&config, &watchdog_status);

    if (status == SUPERVISOR_PORT_ERR) {
        return (int)status;
    }
    atomic_store(&fw.armed, status == SUPERVISOR_PORT_ARMED);
    if (status == SUPERVISOR_PORT_ARMED) {
        (void)snprintf(text, sizeof text, "watchdog armed timeout=%u ms",
                       (unsigned)CONFIG_CRUX_FRAMEWORK_WATCHDOG_TIMEOUT_MS);
        say(CRUX_LOG_INFO, text);
    } else {
        (void)snprintf(text, sizeof text, "watchdog not armed status=%d", watchdog_status);
        say(CRUX_LOG_WARN, text);
    }
#ifdef SERVICE_PROGRESS_ON
    /* The progress function goes to Crux before any Crux service thread starts (gap C8); each
     * thread gets its channel when the composition zone has started it. */
    static const service_progress_port_t progress_port = {
        crux_framework_supv_port_add_channel,
        crux_framework_supv_port_feed_channel,
        crux_framework_inject_thread_stalls,
    };

    crux_framework_progress_init(&progress_port, (uint32_t)CONFIG_CRUX_FRAMEWORK_SERVICE_RELOAD_MS);
    fw.progress_registered = crux_framework_compose_progress_start() == 0;
    if (!fw.progress_registered) {
        /* Nothing would feed their channels, which would expire and reset the device. */
        crux_framework_progress_withdraw();
        say(CRUX_LOG_ERROR, "crux service progress not registered: those threads are supervised "
                            "indirectly only");
    }
#endif
    return 0;
}

#ifdef CONFIG_CRUX_FRAMEWORK_TIME_SYNC
static bool skip_in_safe_mode(void)
{
    return atomic_load(&fw.safe_mode);
}
#endif

static bool skip_without_application(void)
{
    return !application_present();
}

/* The application's entries, called by the application contract with the context. */
static int entry_init(void *argument)
{
    struct crux_app_context *context = argument;

    return context->app->init(context);
}

static int entry_start(void *argument)
{
    struct crux_app_context *context = argument;

    return context->app->start(context);
}

static int entry_stop(void *argument, app_stop_reason_t reason)
{
    struct crux_app_context *context = argument;

    return context->app->stop(context, (crux_app_stop_reason_t)reason);
}

static void entry_safe_state(void *argument)
{
    struct crux_app_context *context = argument;

    context->app->safe_state(context);
}

/* The application's channels through the supervisor's table, each activation in the log. A scenario
 * can refuse one. */
static int channel_add(void *port, const char *name, uint32_t reload_ms)
{
    (void)port;
    if (crux_framework_inject_channel_refused(name)) {
        char text[CRUX_LOG_TEXT_MAX];

        (void)snprintf(text, sizeof text, "fault injection: channel %s refused", name);
        say(CRUX_LOG_WARN, text);
        return -1;
    }
    const int handle = crux_framework_supv_port_add_channel(name, reload_ms);

    if (handle >= 0) {
        char text[CRUX_LOG_TEXT_MAX];

        (void)snprintf(text, sizeof text, "application channel %s activated reload=%lu", name,
                       (unsigned long)reload_ms);
        say(CRUX_LOG_INFO, text);
    }
    return handle;
}

static void channel_remove(void *port, int handle)
{
    (void)port;
    crux_framework_supv_port_delete_channel(handle);
}

static void channel_feed(void *port, int handle)
{
    (void)port;
    crux_framework_supv_port_feed_channel(handle);
}

static const app_channel_port_t channel_port = {channel_add, channel_remove, channel_feed, NULL};

static const char *hold_name(app_hold_t hold)
{
    switch (hold) {
    case APP_HOLD_SAFE_MODE:
        return "safe mode";
    case APP_HOLD_PREREQUISITE:
        return "start prerequisite";
    case APP_HOLD_WATCHDOG:
        return "watchdog not armed";
    case APP_HOLD_NONE:
    default:
        return "none";
    }
}

static void say_application(crux_log_level_t level, const char *what)
{
    char text[CRUX_LOG_TEXT_MAX];

    (void)snprintf(text, sizeof text, "application %s state=%s", what,
                   crux_framework_app_state_name(crux_framework_contract_state(&fw.app)));
    say(level, text);
}

static app_start_conditions_t start_conditions(void)
{
    return (app_start_conditions_t){
        .safe_mode = atomic_load(&fw.safe_mode),
        .prerequisites_healthy = prerequisites_healthy(),
        .watchdog_armed = atomic_load(&fw.armed),
#ifdef CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG
        .start_without_watchdog = true,
#else
        .start_without_watchdog = false,
#endif
    };
}

/* Run a start on the application thread and say what came of it. */
static app_run_t run_start(bool operator)
{
    const app_start_conditions_t conditions = start_conditions();
    const app_run_t result = crux_framework_contract_start(&fw.app, &conditions, operator);

    switch (result) {
    case APP_RUN_STARTED:
        say_application(CRUX_LOG_INFO, operator? "started by an operator" : "started");
        break;
    case APP_RUN_HELD: {
        char text[CRUX_LOG_TEXT_MAX];

        (void)snprintf(text, sizeof text,
                       "application held reason=%s",
                       operator? "start prerequisite"
                               : hold_name(crux_framework_contract_hold(&fw.app)));
        say(CRUX_LOG_WARN, text);
        break;
    }
    case APP_RUN_FAILED:
        say_application(CRUX_LOG_ERROR, "fault: activation or start failed");
        break;
    case APP_RUN_NOT_NOW:
    default:
        say_application(CRUX_LOG_WARN, "not started");
        break;
    }
    return result;
}

/* A stop after startup, with its deadline (section 4.8): an error is a hang, which the supervisor
 * carries out as for a deadline. */
static void run_stop(app_stop_reason_t reason)
{
    crux_framework_supv_port_step_begin(CALL_STOP, DEADLINE_STOP_MS);
    const app_stop_t result = crux_framework_contract_stop(&fw.app, reason);

    crux_framework_supv_port_step_end();
    if (result == APP_STOP_HANG) {
        say(CRUX_LOG_ERROR, "application stop returned an error: a hang, feeding stops");
        crux_framework_supv_port_latch(BOOT_FAULT_STOP, CALL_STOP);
    } else if (result == APP_STOPPED_OK) {
        say_application(reason == APP_STOP_FAULT ? CRUX_LOG_ERROR : CRUX_LOG_INFO,
                        reason == APP_STOP_FAULT ? "fault: stopped and released" : "stopped");
    } else {
        say_application(CRUX_LOG_WARN, "not stopped");
    }
}

/* The work of the application thread, one batch of requests at a time (app_port.h). */
static void application_work(uint32_t requests)
{
    if ((requests & REQUEST_INIT) != 0u) {
        const int result = crux_framework_contract_run_init(&fw.app);
        char text[CRUX_LOG_TEXT_MAX];

        (void)snprintf(text, sizeof text, "application init result=%d channels=%u state=%s", result,
                       (unsigned)crux_framework_contract_requirements(&fw.app),
                       crux_framework_app_state_name(crux_framework_contract_state(&fw.app)));
        say(result == 0 ? CRUX_LOG_INFO : CRUX_LOG_ERROR, text);
    }
    if ((requests & REQUEST_START) != 0u) {
        fw.start_result = run_start(false);
    }
    /* A planned reset first. Its gate closed before it was posted, so no operator request is taken
     * after it and no start runs between this stop and the reset (app_requests.h). */
    if ((requests & REQUEST_PLANNED_STOP) != 0u &&
        crux_framework_contract_state(&fw.app) == APP_RUNNING) {
        say(CRUX_LOG_INFO, "planned reset: stopping the application");
        run_stop(APP_STOP_PLANNED_RESET);
    }
    /* Only the newest operator request: a newer stop or start replaced an older one. */
    const app_request_t operator_request = crux_framework_requests_take(&fw.requests);

    if (operator_request == APP_REQUEST_STOP) {
        run_stop(APP_STOP_OPERATOR);
    } else if (operator_request == APP_REQUEST_START) {
        crux_framework_supv_port_step_begin(CALL_OPERATOR_START, DEADLINE_APPLICATION_MS);
        (void)run_start(true);
        crux_framework_supv_port_step_end();
    }
    /* A fault reported by a running application, whatever woke the thread. */
    if (crux_framework_contract_take_fault(&fw.app)) {
        if (crux_framework_contract_state(&fw.app) == APP_RUNNING) {
            say(CRUX_LOG_ERROR, "application reported a fault: stopping it");
            run_stop(APP_STOP_FAULT);
        } else {
            say_application(CRUX_LOG_WARN, "fault report dropped: not running");
        }
    }
    /* A fault or a failed start of this batch released the registrations (gap C20). */
    withdraw_released_parameters();
}

static int phase_application_init(void)
{
    if (atomic_load(&fw.safe_mode)) {
        crux_framework_contract_hold_safe_mode(&fw.app);
        say(CRUX_LOG_WARN, "application held: safe mode");
        return 0;
    }
    crux_framework_app_port_call(REQUEST_INIT);
    return crux_framework_contract_state(&fw.app) == APP_INITIALISED ? 0 : -1;
}

/* Step 11: the health of each start prerequisite, in one log line. A prerequisite that is not
 * healthy fails the step; step 12 then holds the application (section 4.7). */
static int phase_prerequisites(void)
{
    char text[CRUX_LOG_TEXT_MAX];
    size_t length = 0u;

    if (prerequisites == 0u) {
        say(CRUX_LOG_INFO, "start prerequisites: none selected");
        return 0;
    }
    const bool healthy = prerequisites_healthy();

    (void)snprintf(text, sizeof text,
                   "start prerequisites %s:", healthy ? "healthy" : "not healthy");
    for (int service = 0; service < SERVICE_COUNT; service++) {
        length = strlen(text);
        if ((prerequisites & (1u << (unsigned)service)) != 0u && length < sizeof text) {
            (void)snprintf(&text[length], sizeof text - length, " %s=%s",
                           crux_framework_service_id_name((service_id_t)service),
                           crux_framework_service_health_name(health_of(service)));
        }
    }
    say(healthy ? CRUX_LOG_INFO : CRUX_LOG_WARN, text);
    return healthy ? 0 : -1;
}

static int phase_application(void)
{
    if (!application_present()) {
        say(CRUX_LOG_INFO,
            atomic_load(&fw.safe_mode) ? "no application: safe mode" : "no application");
        return 0;
    }
    if (crux_framework_contract_state(&fw.app) != APP_INITIALISED) {
        say_application(CRUX_LOG_WARN, "not started:");
        return 0;
    }
    crux_framework_app_port_call(REQUEST_START);
    return fw.start_result == APP_RUN_FAILED ? -1 : 0;
}

static void hook_begin(const char *name, uint32_t deadline_ms)
{
    crux_framework_supv_port_step_begin(name, deadline_ms);
    if (crux_framework_inject_step_stalls(name)) {
        char text[CRUX_LOG_TEXT_MAX];

        (void)snprintf(text, sizeof text, "fault injection: step %s stalls", name);
        say(CRUX_LOG_WARN, text);
        crux_framework_supv_port_stall();
    }
}

static void hook_end(const char *name)
{
    (void)name;
    crux_framework_supv_port_step_end();
}

/* A step is left out for safe mode (time synchronisation) or because there is no application (the
 * application's own steps). */
static void hook_skipped(const char *name)
{
    char text[CRUX_LOG_TEXT_MAX];
    const bool application_step =
        strcmp(name, STEP_APPLICATION_INIT) == 0 || strcmp(name, STEP_PREREQUISITES) == 0;

    (void)snprintf(text, sizeof text, "phase %s left out: %s", name,
                   application_step && !application_present() ? "no application" : "safe mode");
    say(application_step ? CRUX_LOG_INFO : CRUX_LOG_WARN, text);
}

static const startup_hooks_t hooks = {hook_begin, hook_end, hook_skipped};
#define HOOKS (&hooks)
#define SKIP_IN_SAFE_MODE skip_in_safe_mode
#define SKIP_WITHOUT_APPLICATION skip_without_application
#else
#define HOOKS NULL
#define SKIP_IN_SAFE_MODE NULL
#define SKIP_WITHOUT_APPLICATION NULL
#endif

#ifdef SERVICE_PROGRESS_ON
/* Give a Crux service thread that has just started its task watchdog channel (gap C8). A full
 * channel table leaves the thread supervised indirectly only, which the log says. */
static void supervise_crux_thread(service_thread_t thread)
{
    char text[CRUX_LOG_TEXT_MAX];
    const int result = crux_framework_progress_activate(thread);

    if (result >= 0) {
        (void)snprintf(text, sizeof text, "crux thread %s supervised",
                       crux_framework_progress_name(thread));
        say(CRUX_LOG_INFO, text);
    } else if (result == SERVICE_PROGRESS_ERR_NOT_REGISTERED) {
        (void)snprintf(text, sizeof text, "crux thread %s supervised indirectly only",
                       crux_framework_progress_name(thread));
        say(CRUX_LOG_WARN, text);
    } else {
        (void)snprintf(text, sizeof text, "no channel for the crux thread %s result=%d",
                       crux_framework_progress_name(thread), result);
        say(CRUX_LOG_ERROR, text);
    }
}

static void management_thread_started(management_port_thread_t thread)
{
    switch (thread) {
    case MANAGEMENT_PORT_THREAD_EVENT_DRAIN:
        supervise_crux_thread(SERVICE_THREAD_EVENT_DRAIN);
        break;
    case MANAGEMENT_PORT_THREAD_WEB_SESSION:
        supervise_crux_thread(SERVICE_THREAD_WEB_SESSION);
        break;
    case MANAGEMENT_PORT_THREAD_WEB_MANAGEMENT:
        supervise_crux_thread(SERVICE_THREAD_WEB_MANAGEMENT);
        break;
    default:
        break;
    }
}

#ifdef CONFIG_CRUX_FRAMEWORK_CLI_SERIAL
static void console_started(void)
{
    supervise_crux_thread(SERVICE_THREAD_CONSOLE);
}
#endif
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS
/* True once the services part started the configuration and status services, with or without web
 * management: the command line needs them and Access, and it is the operator's path to recover a
 * refused TLS certificate (section 4.1). */
static bool management_services_started;
/* True once the core part started storage and Access. */
static bool core_started;

/* The roles that Access starts with, chosen once before it does. */
static const management_policy_t *role_policy;
#ifdef CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES
/* True when the framework refused the table of the product. */
static bool table_refused;
_Static_assert(MANAGEMENT_PORT_ROLES_MAX == 1u + CRUX_APP_ROLES_MAX,
               "Access must have room for the largest table of a product");
#endif

/* The administrator, with the roles of the product in an image that has them. A refused table never
 * stops the start: the administrator must be able to log in and install a corrected image. */
static void choose_roles(void)
{
    role_policy = crux_framework_mgmt_policy_get();
#ifdef CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES
    product_roles_refusal_t refusal;
    char text[CRUX_LOG_TEXT_MAX];

    role_policy = crux_framework_product_roles_policy(&crux_app_access, &refusal);
    table_refused = refusal.reason != NULL;
    if (table_refused) {
        (void)snprintf(text, sizeof text, "product roles refused: %s (role %u, permission %u)",
                       refusal.reason, (unsigned)refusal.role, (unsigned)refusal.permission);
        say(CRUX_LOG_ERROR, text);
    }
    if (role_policy->role_count > 1u) {
        (void)snprintf(text, sizeof text, "roles: administrator and %u of the product",
                       (unsigned)(role_policy->role_count - 1u));
        say(CRUX_LOG_INFO, text);
        return;
    }
#endif
    say(CRUX_LOG_INFO, "roles: administrator only");
}

#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
/* True when the framework or Access refused the roles of the product. */
static bool roles_refused(void)
{
#ifdef CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES
    return table_refused || crux_framework_mgmt_port_roles_dropped();
#else
    return false;
#endif
}
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS
/* The default address of the device, the one that Zephyr's network configuration sets before
 * main().
 */
static const network_defaults_t network_defaults = {
    CONFIG_NET_CONFIG_MY_IPV4_ADDR,
    CONFIG_NET_CONFIG_MY_IPV4_NETMASK,
    CONFIG_NET_CONFIG_MY_IPV4_GW,
};
#ifdef CONFIG_CRUX_NETWORK_SETTINGS_SECOND
static const network_defaults_t network_second_defaults = {
    CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_ADDRESS, CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_NETMASK, ""};
#endif
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
/* Start the update agent, once in a boot. */
static void start_update_agent(void)
{
    static bool tried;
    static const crux_update_config_t update = {
        .header_size = CONFIG_CRUX_FRAMEWORK_UPDATE_HEADER_SIZE,
        .load_address = CONFIG_CRUX_FRAMEWORK_UPDATE_LOAD_ADDRESS,
    };

    if (tried) {
        return;
    }
    tried = true;
    crux_framework_update_start(&update, (uint32_t)CONFIG_CRUX_FRAMEWORK_UPDATE_STALL_S * 1000u);
}
#endif

/* True when a new image has the health check (update_trial.h). */
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM
#define HEALTH_CONFIRM true
#else
#define HEALTH_CONFIRM false
#endif

#if defined(CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS) || defined(CONFIG_CRUX_FRAMEWORK_UPDATE)
/* The hook of the services part once the security events run: Crux Reboot, then the network
 * settings service with its worker, then the update agent. A network settings service that does not
 * start degrades the network's health, and an update agent that does not start leaves the update
 * commands answering that it is not ready; neither refuses anything. */
static int start_after_events(void)
{
    const int result = crux_framework_compose_reboot_start();

    if (result != 0) {
        return result;
    }
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS
    if (crux_framework_network_start()) {
        supervise_crux_thread(SERVICE_THREAD_NETWORK_SETTINGS);
    }
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
    start_update_agent();
#endif
    return result;
}
#elif defined(CONFIG_CRUX_FRAMEWORK_SUPERVISION)
#define start_after_events crux_framework_compose_reboot_start
#endif

#if defined(CONFIG_CRUX_FRAMEWORK_REBOOT) || defined(CONFIG_CRUX_FRAMEWORK_RESET_INPUT)
/* What a password or a key can still be in: the RAM that a reset keeps. False when a part of it was
 * not erased. The factory reset then goes on, because a memory that fails for good must not block
 * it, and ends as failed. */
static bool erase_kept_ram(void)
{
    bool erased = true;

#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
    if (crux_log_file_erase_kept() != CRUX_OK) {
        say(CRUX_LOG_ERROR, "factory reset: log lines in RAM not erased, cut the power");
        erased = false;
    }
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_RECORD
    if (!crux_framework_crash_port_erase()) {
        say(CRUX_LOG_ERROR, "factory reset: crash record in RAM not erased, cut the power");
        erased = false;
    }
#endif
    return erased;
}
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_RESET_INPUT
static bool reset_input_erase(bool whole_store)
{
    return crux_framework_mgmt_port_reset_erase(whole_store) == MANAGEMENT_PORT_OK;
}

/* The marker makes it an operator's restart, which does not count as a fault reset. */
static void reset_input_restart(void)
{
    crux_framework_recovery_marker(true);
    (void)crux_system_reset();
    crux_framework_recovery_marker(false);
}

static bool reset_input_store_started(bool usable)
{
    static const reset_input_port_t port = {
#ifdef CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY
        .prepared_identity = true,
#endif
        .erase_ram = erase_kept_ram,
        .erase_volume = reset_input_erase,
        .restart = reset_input_restart,
    };

    return crux_framework_reset_input_store(&port, usable);
}
#endif

static management_port_config_t management_config(void)
{
    management_port_config_t config = {
        .policy = role_policy,
        .platform_version = CRUX_FRAMEWORK_PLATFORM_VERSION,
        .project_version = CRUX_FRAMEWORK_PROJECT_VERSION,
    };
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    size_t app_items = 0u;
    const void *items = crux_framework_contract_status_items(&fw.app, &app_items);

    config.reset_cause_given = true;
    config.reset_cause_status = (int)fw.cause_status;
    config.reset_cause_supported = fw.cause.supported;
    config.reset_cause_causes = fw.cause.causes;
    config.status_items =
        crux_framework_compose_status_items(items, app_items, &config.status_item_count);
    config.after_events = start_after_events;
    config.bind_app_root = application_present();
    config.app_root_max_bytes = (uint64_t)CONFIG_CRUX_FRAMEWORK_APP_ROOT_MAX_BYTES;
    config.parameters = crux_framework_contract_parameters(&fw.app, &config.parameter_count);
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY
    config.require_existing_identity = true;
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_FILE_AREA
    config.file_area = true;
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
    config.log_files = CONFIG_CRUX_LOG_FILE_FILES;
    config.log_file_bytes = CONFIG_CRUX_LOG_FILE_FILE_BYTES;
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE
    config.crash_files = CRASH_STORE_RECORDS_MAX;
    config.crash_file_bytes = crux_framework_crash_port_memory()->size;
    config.crash_text_bytes = CRASH_TEXT_SIZE;
#endif
#ifdef SERVICE_PROGRESS_ON
    config.thread_started = management_thread_started;
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_RESET_INPUT
    config.store_started = reset_input_store_started;
#endif
    return config;
}

#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
/* The storage worker's period and the reload of its channel; a listing of the data root takes far
 * less than the reload on a healthy medium. Starting values, not measured. */
#define STORAGE_WORKER_PERIOD_MS 2000u
#define STORAGE_WORKER_RELOAD_MS 30000u

/* Storage reads degraded while the application data root has reached its limit, and healthy again
 * when files are removed (section 4.7). A storage that failed at the mount stays failed. */
static void check_data_root(void)
{
    bool full = false;

    if (crux_framework_storage_port_root_full(&full) != STORAGE_PORT_OK) {
        return;
    }
    const int own = atomic_load(&fw.health[SERVICE_STORAGE]);

    if (own == (int)SERVICE_FAILED) {
        return;
    }
    const service_health_t next = full ? SERVICE_DEGRADED : SERVICE_HEALTHY;

    if (own != (int)next) {
        set_health(SERVICE_STORAGE, next);
        say(full ? CRUX_LOG_WARN : CRUX_LOG_INFO,
            full ? "storage degraded: the application data root reached its size limit"
                 : "storage healthy: the application data root is below its size limit");
    }
}

/* The ticks from the end of the startup to the store of a crash record. A fault that comes right
 * after each start then does not use up the attempts of the store before the device is in safe
 * mode, where the record can be stored. */
#define CRASH_STORE_DELAY_TICKS 5u

/* One pass of the storage worker. True when more is to do. */
static bool storage_tick(void)
{
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE
    static unsigned ticks;

    if (ticks < CRASH_STORE_DELAY_TICKS) {
        ticks += atomic_load(&fw.startup_done) ? 1u : 0u;
    } else if (crux_framework_crash_store_work()) {
        return true;
    }
#endif
    if (application_present()) {
        check_data_root();
    }
    return false;
}
#endif

#if defined(CONFIG_CRUX_FRAMEWORK_SSH) && defined(CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY)
/* True when this boot found the required device identity missing or not established: the SSH step
 * then starts nothing, because its first start would save a host key in the credential store. */
static bool identity_refused;
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
/* Start the file log, in safe mode too: the log of a failing device is the one that is needed.
 * After a failed core part it stays off and says so, and its lines stay on the console. */
static void start_log_file(void)
{
    log_file_boot_t boot = {
        .boot_counter = fw.boot.decision.region.counter,
        .image = CRUX_FRAMEWORK_IMAGE_ID_TEXT,
        .reset_causes = fw.cause_status == CRUX_OK ? fw.cause.causes : 0u,
        .other_max_bytes = CONFIG_CRUX_FRAMEWORK_STORAGE_RESERVE_BYTES,
    };

#ifdef CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION
    boot.version = CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION;
#endif
    if (application_present()) {
        boot.other_max_bytes += CONFIG_CRUX_FRAMEWORK_APP_ROOT_MAX_BYTES;
    }
#ifdef CONFIG_CRUX_FRAMEWORK_FILE_AREA
    boot.other_max_bytes += CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES;
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE
    boot.other_max_bytes += crux_framework_crashes_limit();
#endif
    crux_framework_log_file_start(&boot, core_started);
}
#endif

static int phase_storage_and_access(void)
{
    choose_roles();

    const management_port_config_t config = management_config();
    const management_port_status_t status = crux_framework_mgmt_port_core_start(&config);

    core_started = status == MANAGEMENT_PORT_OK;
#ifdef CONFIG_CRUX_FRAMEWORK_RESET_INPUT
    crux_framework_reset_input_close();
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS
    /* The volume and configuration saving are ready, and nothing listens or connects yet. In safe
     * mode too: the operator reaches the device at the address that it had. After a failed core
     * part nothing can be read, and the default address stays. */
    if (core_started) {
        crux_framework_network_boot(&network_defaults);
    } else {
        crux_framework_network_boot_default(&network_defaults);
    }
#ifdef CONFIG_CRUX_NETWORK_SETTINGS_SECOND
    if (core_started) {
        crux_framework_port2_boot(&network_second_defaults);
    } else {
        crux_framework_port2_boot_default(&network_second_defaults);
    }
#endif
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
    start_log_file();
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    const service_health_t health = core_started ? SERVICE_HEALTHY : SERVICE_FAILED;

    set_health(SERVICE_STORAGE, health);
    set_health(SERVICE_ACCESS, health);
    if (core_started && roles_refused()) {
        /* Nobody but the administrator can log in: a start that needs Access waits, and the health
         * check does not confirm an update that brought this table. */
        set_health(SERVICE_ACCESS, SERVICE_DEGRADED);
        atomic_store(&fw.management_step_failed, true);
    }
#ifdef CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY
    /* A prepared volume without the device identity: safe mode for this boot, before the
     * application's init (specification section 5.5). A core part that did not finish, such as an
     * unusable credential store, never checked the identity, and a TLS certificate start that ended
     * before it found both records, such as on a store read error, did not finish the check; the
     * identity's presence is then not established and the boot fails closed the same way. The
     * retained region is not written here. */
    const char *identity = NULL;

    if (core_started && crux_framework_mgmt_port_identity_absent()) {
        identity = "device identity missing: safe mode for this boot";
    } else if (!core_started || !crux_framework_mgmt_port_presence_known()) {
        identity = "device identity not established: safe mode for this boot";
    }
    if (identity != NULL) {
        atomic_store(&fw.safe_mode, true);
#ifdef CONFIG_CRUX_FRAMEWORK_SSH
        identity_refused = true;
#endif
        say(CRUX_LOG_ERROR, identity);
    }
#endif
    if (core_started && atomic_load(&fw.safe_mode)) {
        /* The events run from the core part on, so the boot's safe-mode entry is recorded here. */
        const crux_security_event_t event = {
            .id = (crux_security_event_id_t)FRAMEWORK_EVENT_SAFE_MODE,
            .result = CRUX_SECURITY_EVENT_OK,
        };
        crux_security_event_emit(&event);
    }
    if (core_started && application_present()) {
        atomic_store(&fw.data_root, STORAGE_PORT_APP_ROOT);
    }
    if (core_started && (application_present() || STORES_CRASHES)) {
        if (crux_framework_storage_worker_port_start(storage_tick, STORAGE_WORKER_PERIOD_MS,
                                                     STORAGE_WORKER_RELOAD_MS) != 0) {
            say(CRUX_LOG_ERROR, "storage worker not started");
        }
    }
#endif
    return (int)status;
}

static int phase_management(void)
{
    /* The application's items and parameters are known now: init has run. */
    management_port_config_t config = management_config();
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    const void *const application_parameters = config.parameters;
    const size_t application_parameter_count = config.parameter_count;
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS
    const crux_config_service_entry_t *table = NULL;
    size_t table_count = 0u;

    if (crux_framework_network_table(application_parameters, application_parameter_count, &table,
                                     &table_count)) {
        config.parameters = table;
        config.parameter_count = table_count;
    }
    config.listen_address = crux_framework_network_listen_address();
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
    const crux_config_service_entry_t *whole = NULL;
    size_t whole_count = 0u;

    if (crux_framework_log_file_table(config.parameters, config.parameter_count, &whole,
                                      &whole_count)) {
        config.parameters = whole;
        config.parameter_count = whole_count;
    }
#endif
    const management_port_status_t status = core_started
                                                ? crux_framework_mgmt_port_services_start(&config)
                                                : MANAGEMENT_PORT_ERR_NOT_READY;

    /* A refused TLS certificate turns only web management off (section 4.1). */
    management_services_started =
        status == MANAGEMENT_PORT_OK || status == MANAGEMENT_PORT_ERR_TLS_CERTIFICATE;
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    /* The application's part of the table that the configuration service now holds, for a
     * withdrawal after a release (gap C20). The service holds it once it started, also when a later
     * step of the services part refused, so the port says so apart from the part's result. A
     * release before the table is given waits until it is; the supervisor then retries the
     * withdrawal once per period, also while the configuration service is busy, until it succeeds.
     */
    if (crux_framework_mgmt_port_config_started() && application_parameters != NULL &&
        application_parameter_count > 0u) {
        given_parameters = application_parameters;
        given_parameter_count = application_parameter_count;
        atomic_store(&parameters_given, true);
    }
    const service_health_t health = management_services_started ? SERVICE_HEALTHY : SERVICE_FAILED;

    set_health(SERVICE_CONFIGURATION, health);
    set_health(SERVICE_STATUS, health);
#ifdef CONFIG_CRUX_FRAMEWORK_MANAGEMENT
    set_health(SERVICE_WEB, status == MANAGEMENT_PORT_OK ? SERVICE_HEALTHY : SERVICE_FAILED);
#endif
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_RESET_RECORD
    /* The events run, and the reboot thread, which also writes the record, does not yet. */
    if (management_services_started) {
        crux_framework_reset_report();
    }
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM
    /* When the services did not start, neither did the agent. It tells whether the image is on
     * trial, and an image that breaks the services is one that must go back. */
    start_update_agent();
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_REBOOT
    if (management_services_started || HEALTH_CONFIRM) {
        (void)crux_framework_reboot_port_start();
    }
#endif
    return (int)status;
}
#endif

#ifdef FILE_AREA_STEP
/* The phase result when the management services, or Access before them, did not start. */
#define PHASE_FILE_AREA_NO_ACCESS (-100)

#ifdef FILE_AREA_BEFORE_SSH
/* True once the area runs: the SSH step serves it over SFTP. */
static bool file_area_started;
#endif

/* A refusal leaves the device without the area, and so without SSH in an image with SFTP, and
 * changes nothing else; the area has no health entry of its own. */
static int phase_file_area(void)
{
    if (!management_services_started) {
        return PHASE_FILE_AREA_NO_ACCESS;
    }
    const int result = crux_framework_file_area_port_start();

#ifdef FILE_AREA_BEFORE_SSH
    file_area_started = result == 0;
#endif
    return result;
}
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_CLI_SERIAL
/* The phase result when the management services, or Access before them, did not start. */
#define PHASE_COMMAND_LINE_NO_ACCESS (-100)

static int phase_command_line(void)
{
    /* The first account gets the role of the management policy that manages accounts. */
    cli_port_config_t config = {.setup_role = MANAGEMENT_ROLE_ADMINISTRATOR};

#ifdef SERVICE_PROGRESS_ON
    config.console_started = console_started;
#endif
    if (!management_services_started) {
        return PHASE_COMMAND_LINE_NO_ACCESS;
    }
    const int result = (int)crux_framework_cli_port_start(&config);

#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    /* A module that was left out degrades the command line, which runs with the others. */
    const service_health_t started =
        crux_framework_cli_port_modules_refused() ? SERVICE_DEGRADED : SERVICE_HEALTHY;

    set_health(SERVICE_COMMAND_LINE, result == 0 ? started : SERVICE_FAILED);
#endif
    return result;
}
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_SSH
/* The phase results when what SSH needs did not start. */
#define PHASE_SSH_NO_ACCESS (-100)
#define PHASE_SSH_NO_REGISTRY (-101)
#define PHASE_SSH_NO_IDENTITY (-102)

/* The health of SSH for the status, and its alarm, which watches the server while it runs. An image
 * whose progress reports did not register has no alarm, because it would always be raised. */
static void set_ssh_health(service_health_t health)
{
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    atomic_store(&fw.ssh_health, (int)health);
#ifdef SERVICE_PROGRESS_ON
    if (health == SERVICE_HEALTHY && fw.progress_registered) {
        crux_framework_alarm_start(SERVICE_ALARM_SSH, ALARM_SSH_MS);
        return;
    }
#endif
    crux_framework_alarm_stop(SERVICE_ALARM_SSH);
#else
    (void)health;
#endif
}

/* The SSH server, after the serial command line: the command line over SSH needs the registry that
 * the command line step fills, and the server needs Access and the configuration and status
 * services. It is a management path, so it also starts in safe mode, except when a required device
 * identity is missing: that boot writes nothing to the credential store
 * (CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY). A refusal leaves the device without SSH and
 * changes nothing else. */
static int phase_ssh(void)
{
    set_ssh_health(SERVICE_FAILED);
    if (!management_services_started) {
        return PHASE_SSH_NO_ACCESS;
    }
#ifdef CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY
    if (identity_refused) {
        return PHASE_SSH_NO_IDENTITY;
    }
#endif
#ifdef CONFIG_CRUX_SSH_CLI
    if (!crux_framework_cli_port_registry_ready()) {
        return PHASE_SSH_NO_REGISTRY;
    }
#endif
#ifdef FILE_AREA_BEFORE_SSH
    if (!file_area_started) {
        return (int)SSH_PORT_ERR_FILE_SERVICE;
    }
#endif
    const int result = (int)crux_framework_ssh_port_start();

    if (result == 0) {
        set_ssh_health(SERVICE_HEALTHY);
    }
    return result;
}
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_TIME_SYNC
static int phase_time_sync(void)
{
    const int result = crux_framework_time_sync_start();

#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    /* Started; health_of() makes it healthy once the clock is synchronised (section 4.7). */
    set_health(SERVICE_TIME, result == 0 ? SERVICE_DEGRADED : SERVICE_FAILED);
#endif
    return result;
}
#endif

static const startup_step_t steps[] = {
    {{"clock", phase_clock, true}, 0u, NULL},
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    {{"supervisor", phase_supervisor, false}, 0u, NULL},
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_RESET_RECORD
    {{"reset record", crux_framework_reset_record_step, false}, DEADLINE_MANAGEMENT_MS, NULL},
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_RESET_INPUT
    {{"reset input", crux_framework_reset_input_step, false}, DEADLINE_RESET_INPUT_MS, NULL},
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS
    {{"storage access", phase_storage_and_access, false}, DEADLINE_MANAGEMENT_MS, NULL},
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    {{"app init", phase_application_init, false}, DEADLINE_INIT_MS, SKIP_WITHOUT_APPLICATION},
#endif
/* The services part: configuration and status, then with web management the listener. Without
 * it the step has the name of what it starts. */
#ifdef CONFIG_CRUX_FRAMEWORK_MANAGEMENT
    {{"web management", phase_management, false}, DEADLINE_MANAGEMENT_MS, NULL},
#elif defined(CONFIG_CRUX_FRAMEWORK_ACCESS)
    {{"device services", phase_management, false}, DEADLINE_MANAGEMENT_MS, NULL},
#endif
#ifdef FILE_AREA_STEP
    {{"file area", phase_file_area, false}, DEADLINE_MANAGEMENT_MS, NULL},
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_CLI_SERIAL
    {{"command line", phase_command_line, false}, DEADLINE_COMMAND_LINE_MS, NULL},
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_SSH
    {{"ssh", phase_ssh, false}, DEADLINE_SSH_MS, NULL},
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_TIME_SYNC
    {{"time synchronisation", phase_time_sync, false}, DEADLINE_TIME_SYNC_MS, SKIP_IN_SAFE_MODE},
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    {{"start prerequisites", phase_prerequisites, false},
     DEADLINE_APPLICATION_MS,
     SKIP_WITHOUT_APPLICATION},
    {{"application", phase_application, false}, DEADLINE_APPLICATION_MS, NULL},
#endif
};

static void report(const char *name, int result)
{
    char text[CRUX_LOG_TEXT_MAX];

    if (result == 0) {
        (void)snprintf(text, sizeof text, "phase %s ok", name);
        say(CRUX_LOG_INFO, text);
    } else {
        (void)snprintf(text, sizeof text, "phase %s failed result=%d", name, result);
        say(CRUX_LOG_ERROR, text);
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
        if (strcmp(name, STEP_FILE_AREA) == 0 || strcmp(name, STEP_SSH) == 0) {
            atomic_store(&fw.management_step_failed, true);
        }
#endif
    }
}

#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
/* Prepare the application before the steps: the contract, the context and the thread. */
static crux_framework_status_t prepare_application(const crux_app_t *app)
{
    const app_entries_t entries = {entry_init, entry_start, entry_stop, entry_safe_state,
                                   &fw.context};

    atomic_store(&fw.data_root, -1);
    crux_framework_requests_init(&fw.requests);
    for (int service = 0; service < SERVICE_COUNT; service++) {
        set_health((service_id_t)service, SERVICE_ABSENT);
    }
    fw.context.app = app;
    if (app == NULL) {
        crux_framework_contract_init(&fw.app, NULL, &channel_port, 0u);
        return CRUX_FRAMEWORK_OK;
    }
    if (app->init == NULL || app->start == NULL || app->stop == NULL || app->safe_state == NULL) {
        return CRUX_FRAMEWORK_ERR_INVALID_DESCRIPTOR;
    }
    crux_framework_contract_init(&fw.app, &entries, &channel_port, CHANNELS_APPLICATION);
    if (crux_framework_app_port_start(application_work) != 0) {
        return CRUX_FRAMEWORK_ERR_INVALID_DESCRIPTOR;
    }
    return CRUX_FRAMEWORK_OK;
}
#endif

crux_framework_status_t crux_framework_start(const crux_app_t *app)
{
    static bool started;
    startup_summary_t summary = {0u, 0u};
    char text[CRUX_LOG_TEXT_MAX];

    if (started) {
        return CRUX_FRAMEWORK_ERR_ALREADY_STARTED;
    }
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    /* A descriptor without a mandatory entry is refused, and nothing runs (section 3.3). */
    const crux_framework_status_t prepared = prepare_application(app);

    if (prepared != CRUX_FRAMEWORK_OK) {
        say(CRUX_LOG_ERROR, "descriptor refused: an entry is missing");
        return prepared;
    }
#else
    if (app != NULL) {
        say(CRUX_LOG_ERROR, "descriptor refused: an application needs health supervision");
        return CRUX_FRAMEWORK_ERR_INVALID_DESCRIPTOR;
    }
#endif
    started = true;

    const startup_status_t status = crux_framework_startup_run_steps(
        steps, sizeof steps / sizeof steps[0], report, HOOKS, &summary);

#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    /* No step calls start from here on, so a planned reset may go ahead; operator requests open
     * only when startup supervision ended in step 12. */
    crux_framework_requests_startup_returned(&fw.requests, status == STARTUP_OK);
#endif
    if (status != STARTUP_OK) {
        say(CRUX_LOG_ERROR, "startup stopped");
        return CRUX_FRAMEWORK_ERR_STARTUP;
    }
#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
    /* Step 12 has returned: start returned, or the step decided not to call it, so startup
     * supervision ends here (section 4.2). */
    atomic_store(&fw.startup_done, true);
    if (application_present()) {
        (void)snprintf(text, sizeof text,
                       "startup supervision ended in step 12 application state=%s",
                       crux_framework_app_state_name(crux_framework_contract_state(&fw.app)));
        say(CRUX_LOG_INFO, text);
    } else {
        say(CRUX_LOG_INFO, "startup supervision ended in step 12 with no application");
    }
#endif
    (void)snprintf(text, sizeof text, "startup done phases=%u failed=%u",
                   (unsigned)summary.completed, (unsigned)summary.failed);
    say(summary.failed == 0u ? CRUX_LOG_INFO : CRUX_LOG_WARN, text);
    return CRUX_FRAMEWORK_OK;
}

#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION
void crux_framework_status_device(char *text, size_t size)
{
    (void)snprintf(
        text, size, "%s",
        crux_framework_device_state_name((crux_framework_device_state_t)atomic_load(&fw.state)));
}

void crux_framework_status_app(char *text, size_t size)
{
    (void)snprintf(text, size, "%s",
                   crux_framework_app_state_name(crux_framework_contract_state(&fw.app)));
}

bool crux_framework_status_safe_mode(void)
{
    return atomic_load(&fw.safe_mode);
}

uint32_t crux_framework_status_boot_counter(void)
{
    return crux_framework_recovery_counter();
}

void crux_framework_status_boot(char *text, size_t size)
{
    (void)snprintf(text, size, "%s", crux_framework_boot_class_name(fw.boot.decision.boot_class));
}

void crux_framework_status_watchdog(char *text, size_t size)
{
    (void)snprintf(text, size, "%s", atomic_load(&fw.armed) ? "armed" : "not-armed");
}

void crux_framework_status_last_fault(char *text, size_t size)
{
    crux_framework_recovery_last_fault_text(text, size);
}

void crux_framework_status_stack(char *text, size_t size)
{
    char name[BOOT_NAME_SIZE];
    uint32_t unused = 0u;

    if (crux_framework_supv_port_stack_min(name, sizeof name, &unused)) {
        (void)snprintf(text, size, "%s %lu", name, (unsigned long)unused);
    } else {
        (void)snprintf(text, size, "not measured");
    }
}

void crux_framework_status_health(int service, char *text, size_t size)
{
    const service_health_t health =
        service >= 0 && service < SERVICE_COUNT ? health_of(service) : SERVICE_ABSENT;

    (void)snprintf(text, size, "%s", crux_framework_service_health_name(health));
}

#ifdef CONFIG_CRUX_FRAMEWORK_SSH
void crux_framework_status_ssh(char *text, size_t size)
{
    service_health_t health = (service_health_t)atomic_load(&fw.ssh_health);

    if (health == SERVICE_HEALTHY && crux_framework_alarm_late(SERVICE_ALARM_SSH)) {
        health = SERVICE_DEGRADED;
    }
    (void)snprintf(text, size, "%s", crux_framework_service_health_name(health));
}
#endif

bool crux_framework_status_app_items(void)
{
    return crux_framework_contract_items_available(&fw.app);
}

/* An operator request from device management, carried out on the application thread. Before the
 * end of startup supervision the step table owns the supervisor's step deadline, so a request is
 * refused then; during a planned reset it is refused too (app_requests.h). */
static framework_control_t control(app_request_t request)
{
    if (!application_present()) {
        return FRAMEWORK_CONTROL_NO_APPLICATION;
    }
    switch (crux_framework_requests_post(&fw.requests, request)) {
    case APP_REQUEST_ACCEPTED:
        crux_framework_app_port_post(REQUEST_OPERATOR);
        return FRAMEWORK_CONTROL_REQUESTED;
    case APP_REQUEST_REFUSED_RESET:
        return FRAMEWORK_CONTROL_RESETTING;
    case APP_REQUEST_REFUSED_STARTING:
    case APP_REQUEST_INVALID:
    default:
        return FRAMEWORK_CONTROL_STARTING;
    }
}

framework_control_t crux_framework_control_app_stop(void)
{
    return control(APP_REQUEST_STOP);
}

framework_control_t crux_framework_control_app_start(void)
{
    return control(APP_REQUEST_START);
}

bool crux_framework_control_app_command(app_command_access_t access)
{
    const app_command_conditions_t now =
        crux_framework_contract_conditions(&fw.app, atomic_load(&fw.safe_mode));

    return crux_framework_app_command_allowed(access, &now);
}

bool crux_framework_control_stopped_app(void)
{
    /* In this order: the application thread takes a request before its stop begins. */
    return crux_framework_requests_stop_waits(&fw.requests) ||
           crux_framework_contract_stopped(&fw.app);
}

bool crux_framework_control_may_restart(void)
{
    return !application_present() || crux_framework_requests_reset_allowed(&fw.requests);
}

#ifdef CONFIG_CRUX_FRAMEWORK_REBOOT
void crux_framework_control_restart_ended(void)
{
    if (crux_framework_factory_reset_take()) {
        say(CRUX_LOG_WARN, "factory reset withdrawn: the restart did not happen, repeat it");
    }
}

#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
void crux_framework_control_refused_late(const char *reason)
{
    char text[CRUX_LOG_TEXT_MAX];

    (void)snprintf(text, sizeof text, "restart refused before the reset: %s", reason);
    say(CRUX_LOG_WARN, text);
}

void crux_framework_control_image_health(image_health_inputs_t *inputs)
{
    *inputs = (image_health_inputs_t){
        .device = (crux_framework_device_state_t)atomic_load(&fw.state),
        .prerequisites = prerequisites,
        .configuration_compatible = health_of(SERVICE_CONFIGURATION) == SERVICE_HEALTHY,
        .management_step_failed = atomic_load(&fw.management_step_failed),
    };
    /* In this order, so that a run that began in between has its own number. */
    inputs->application = crux_framework_contract_state(&fw.app);
    inputs->application_starts = crux_framework_contract_starts(&fw.app);
    for (int service = 0; service < SERVICE_COUNT; service++) {
        inputs->health[service] = health_of(service);
    }
    /* Last, so that a fault or a stop that begins while the rest is read still counts. */
    const app_command_conditions_t now = crux_framework_contract_conditions(&fw.app, false);

    inputs->fault_latched = now.fault_latched;
    inputs->application_stopping = now.stopping;
}
#endif

/* The factory reset on the reboot thread. An application that is still running fails it before
 * anything is removed: its stop returned an error, which the supervisor handles as a hang
 * (run_stop()), or the reset could not be planned, so nothing stopped it, and one of its threads
 * could write a file back after its root was emptied. An application whose stop always fails never
 * gets past this in normal operation; in safe mode it does not run, so the reset passes there
 * (specification section 5.3). With SSH the server stops next, which ends
 * every SSH and SFTP session, so that no session writes a file or a setting while the reset removes
 * it; a server that does not stop fails the reset before anything is removed. So does a file log
 * whose write does not end in time (LOG_FILE_CLOSE_MS), and a crash record store
 * (CRASH_STORE_CLOSE_MS). With the update commands a restart that
 * goes on over an update that hangs also fails it first, because the stop of SSH would wait for
 * that update's session. The kept RAM goes before the accounts, whose erase ends the factory
 * reset, so a reset in between leaves a device that still needs a login. */
static management_port_status_t factory_reset(void)
{
#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE
    if (crux_framework_update_refuses_erase()) {
        return MANAGEMENT_PORT_ERR_STEP_FAILED;
    }
#endif
    if (application_present() &&
        !crux_framework_requests_quiet_for_reset(
            &fw.requests, crux_framework_contract_state(&fw.app) == APP_RUNNING)) {
        say(CRUX_LOG_ERROR,
            "factory reset: application not stopped, nothing removed; see safe mode");
        return MANAGEMENT_PORT_ERR_STEP_FAILED;
    }
#ifdef CONFIG_CRUX_FRAMEWORK_SSH
    if (crux_framework_ssh_port_stop() != SSH_PORT_OK) {
        say(CRUX_LOG_ERROR, "factory reset: ssh did not stop, nothing was removed");
        return MANAGEMENT_PORT_ERR_STEP_FAILED;
    }
    set_ssh_health(SERVICE_ABSENT);
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
    if (!crux_framework_log_file_close()) {
        say(CRUX_LOG_ERROR, "factory reset: the file log did not stop, nothing was removed");
        return MANAGEMENT_PORT_ERR_STEP_FAILED;
    }
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE
    /* Before the RAM is erased, which the store could still write to the volume. */
    if (!crux_framework_crash_store_close()) {
        say(CRUX_LOG_ERROR, "factory reset: crash record store not stopped, nothing was removed");
        return MANAGEMENT_PORT_ERR_STEP_FAILED;
    }
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_RESET_RECORD
    if (!crux_framework_reset_begin(RESET_SOURCE_COMMAND)) {
        say(CRUX_LOG_ERROR, "factory reset: its start is not recorded, it goes on");
    }
#endif
    const bool erased = erase_kept_ram();
    const management_port_status_t result = crux_framework_mgmt_port_factory_reset();

#ifdef CONFIG_CRUX_FRAMEWORK_RESET_RECORD
    if (!crux_framework_reset_end(result == MANAGEMENT_PORT_OK && erased ? RESET_RESULT_DONE
                                                                         : RESET_RESULT_FAILED,
                                  RESET_METHOD_ACCOUNTS)) {
        say(CRUX_LOG_ERROR, "factory reset: its result is not recorded");
    }
#endif
    return result == MANAGEMENT_PORT_OK && !erased ? MANAGEMENT_PORT_ERR_STEP_FAILED : result;
}

/* Apart and not inlined, so that its text is not on the stack during the factory reset. */
__attribute__((noinline)) static void say_factory_reset(management_port_status_t result)
{
    char text[CRUX_LOG_TEXT_MAX];

    (void)snprintf(text, sizeof text, "factory reset %s result=%d",
                   result == MANAGEMENT_PORT_OK ? "done" : "failed, repeat it", (int)result);
    say(result == MANAGEMENT_PORT_OK ? CRUX_LOG_WARN : CRUX_LOG_ERROR, text);
}
#endif

void crux_framework_control_planned_reset(void)
{
    /* The gate closes before the request is posted. The application thread then decides whether
     * the application runs, after any batch that was running, so a start that it carried out
     * before is stopped and a start that waits is dropped. */
    if (application_present() && crux_framework_requests_plan_reset(&fw.requests)) {
        crux_framework_app_port_call(REQUEST_PLANNED_STOP);
    }
#ifdef CONFIG_CRUX_FRAMEWORK_REBOOT
    /* A factory reset runs here, once no application thread is left to write its data root
     * (factory_reset() refuses it otherwise), and before the marker: a power cut during it leaves
     * no marker, and the operator repeats it. Its time counts against the reboot thread's channel,
     * whose reload has a part for the stops of SSH, the file log and the crash record store and for
     * the end of saving
     * (REBOOT_RELOAD_MS in reboot_zephyr.c); up to ROOT_CLEAR_ENTRIES_MAX removals from each
     * of the eight directories (reset_erase.c) and the writes have the 13 s that a Crux Reboot call
     * leaves of REBOOT_CALL_MS. Not measured; on FatFs each removal lists the directory again from
     * its start, so about a thousand files, or fewer in each of several directories, can take
     * longer. A reset that runs longer expires the channel: the watchdog resets the device, the
     * operator can repeat the factory reset, and that fault reset counts towards safe mode. The
     * reset follows whatever the result, as Crux's guide asks: the erase leaves the store unusable
     * until a reset. */
    if (crux_framework_factory_reset_take()) {
        say_factory_reset(factory_reset());
    }
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE
    /* This reset is no fault of the record that is being stored, so it must not count as one. */
    if (!crux_framework_crash_store_close()) {
        say(CRUX_LOG_WARN, "crash record store not stopped");
    }
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
    /* Last, so that the files hold the reason of the reset. */
    crux_framework_log_file_sync();
#endif
}

void crux_framework_control_safe_state(void)
{
    (void)crux_framework_contract_safe_state(&fw.app);
}

bool crux_framework_control_stop_failed(void)
{
    /* Set when stop returns its error, on the application thread, and by the supervisor for a fault
     * that it has recorded already. */
    return crux_framework_contract_conditions(&fw.app, false).fault_latched;
}

void crux_framework_control_reset_abandoned(void)
{
    crux_framework_requests_plan_abandoned(&fw.requests);
}

/* The application interface (<crux/app.h>). Each call checks that its context is the
 * framework's; any other pointer is refused or ignored. */
static bool context_valid(const crux_app_context_t *context)
{
    return context != NULL && context == &fw.context && fw.context.app != NULL;
}

static crux_app_result_t result_of(app_contract_status_t status)
{
    switch (status) {
    case APP_CONTRACT_OK:
        return CRUX_APP_OK;
    case APP_CONTRACT_ERR_CLOSED:
        return CRUX_APP_ERR_CLOSED;
    case APP_CONTRACT_ERR_DUPLICATE:
        return CRUX_APP_ERR_DUPLICATE;
    case APP_CONTRACT_ERR_FULL:
        return CRUX_APP_ERR_FULL;
    case APP_CONTRACT_ERR_INVALID:
    default:
        return CRUX_APP_ERR_INVALID;
    }
}

void *crux_app_user_data(const crux_app_context_t *context)
{
    return context_valid(context) ? context->app->user_data : NULL;
}

crux_app_result_t crux_app_channel_register(crux_app_context_t *context, const char *name,
                                            uint32_t reload_ms, crux_app_channel_t *channel)
{
    size_t index = 0u;

    if (!context_valid(context) || channel == NULL) {
        return CRUX_APP_ERR_INVALID;
    }
    const app_contract_status_t status =
        crux_framework_contract_add_channel(&fw.app, name, reload_ms, &index);

    if (status == APP_CONTRACT_OK) {
        channel->index = index;
    }
    return result_of(status);
}

void crux_app_channel_feed(crux_app_context_t *context, crux_app_channel_t channel)
{
    if (context_valid(context)) {
        crux_framework_contract_feed(&fw.app, channel.index);
    }
}

int crux_app_data_root(const crux_app_context_t *context)
{
    return context_valid(context) ? atomic_load(&fw.data_root) : -1;
}

crux_framework_state_t crux_app_framework_state(const crux_app_context_t *context)
{
    (void)context;
    return (crux_framework_state_t)atomic_load(&fw.state);
}

crux_framework_health_t crux_app_service_health(const crux_app_context_t *context,
                                                crux_framework_service_t service)
{
    (void)context;
    /* The enumeration may be unsigned (short enums on a board), so one comparison covers both ends.
     */
    if ((unsigned)service >= (unsigned)SERVICE_COUNT) {
        return CRUX_FRAMEWORK_HEALTH_ABSENT;
    }
    return (crux_framework_health_t)health_of((int)service);
}

void crux_app_report_fault(crux_app_context_t *context)
{
    if (context_valid(context)) {
        crux_framework_contract_report_fault(&fw.app);
        crux_framework_app_port_post(REQUEST_FAULT);
    }
}

#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS
crux_app_result_t crux_app_status_register(crux_app_context_t *context,
                                           const crux_mgmt_status_item_t *items, size_t count)
{
    if (!context_valid(context)) {
        return CRUX_APP_ERR_INVALID;
    }
    if (count > (size_t)CONFIG_CRUX_FRAMEWORK_APP_STATUS_ITEMS) {
        return CRUX_APP_ERR_FULL;
    }
    return result_of(crux_framework_contract_add_status(&fw.app, items, count));
}

/* The most parameters of an application: the service's table less the framework's own entries. */
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS
#define PARAMETERS_APPLICATION_MAX NETWORK_SETTINGS_TABLE_ROOM
#else
#define PARAMETERS_APPLICATION_MAX ((size_t)CRUX_CONFIG_SERVICE_MAX)
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
#define PARAMETERS_LOG_FILE LOG_FILE_SETTINGS
#else
#define PARAMETERS_LOG_FILE 0u
#endif

crux_app_result_t crux_app_parameters_register(crux_app_context_t *context,
                                               const crux_config_service_entry_t *entries,
                                               size_t count)
{
    if (!context_valid(context)) {
        return CRUX_APP_ERR_INVALID;
    }
    if (count > PARAMETERS_APPLICATION_MAX - PARAMETERS_LOG_FILE) {
        return CRUX_APP_ERR_FULL;
    }
    return result_of(crux_framework_contract_add_parameters(&fw.app, entries, count));
}
#endif
#endif
