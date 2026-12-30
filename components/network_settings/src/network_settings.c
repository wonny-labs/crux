/* SPDX-License-Identifier: Apache-2.0 */
/* The network settings service: the boot's decision and apply, the state, and the save with its
 * order. See docs/network-settings-service.md.
 *
 * The five parameters belong to the Configuration service once it has started, so this service
 * reads, updates and saves them through its application calls and never through the mechanism. A
 * save has four phases, each a save of its own, and so each a point where the power can fail:
 *
 *   1. a check key of zero, which no set has,
 *   2. the address, prefix length and gateway,
 *   3. the check key over those three,
 *   4. the `use_saved` flag, set to true.
 *
 * The parameters of a phase are updated in memory and written only after the phase before has been
 * acknowledged, whatever the order of the table. While the store holds parts of two sets its check
 * key is therefore zero, whether the cause is a power loss, a failed write, or another session's
 * save of the configuration landing between two steps. The first phase is needed because a set of
 * mixed parts can have the same 32-bit key as the old set.
 *
 * The choice of DHCP is saved in the same phases, as three values of zero, which no static set
 * has, and a check key of its own (network_dhcp_check_key()). */
#include "network_settings_internal.h"
#include "network_settings_port.h"

#ifdef CRUX_NETWORK_SETTINGS_DHCP
#include <crux/network_settings_dhcp_port.h>
#endif
#include <crux/sync.h>
#include <crux/thread.h>
#ifdef CRUX_SERVICE_PRIORITY_PLACEMENT
#include "service_priority.h"
#endif

#include <string.h>

#ifndef CRUX_NETWORK_SETTINGS_BUSY_WAIT_MS
/* How long a save waits for the Configuration service while another session's save holds it. A
 * save waits up to CRUX_CONFIG_SERVICE_SAVE_WAIT_MS, 5 s, so this is longer than one save. */
#define CRUX_NETWORK_SETTINGS_BUSY_WAIT_MS 7000u
#endif
#ifndef CRUX_NETWORK_SETTINGS_BUSY_STEP_MS
#define CRUX_NETWORK_SETTINGS_BUSY_STEP_MS 25u
#endif

#define SCHEMA_VERSION 1u

enum { P_ADDRESS, P_PREFIX, P_GATEWAY, P_CHECK, P_FLAG, P_COUNT };
_Static_assert(P_COUNT == CRUX_NETWORK_SETTINGS_ENTRY_COUNT, "the entry count names the five");

#define U32_ZERO {.type = CRUX_CONFIG_U32, .data.u32 = 0u}
/* Every parameter's default is "nothing saved": zero, and false. */
static const crux_config_spec_t specs[P_COUNT] = {
    {CRUX_NETWORK_SETTINGS_KEY_ADDRESS, SCHEMA_VERSION, U32_ZERO, NULL, NULL},
    {CRUX_NETWORK_SETTINGS_KEY_PREFIX, SCHEMA_VERSION, U32_ZERO, NULL, NULL},
    {CRUX_NETWORK_SETTINGS_KEY_GATEWAY, SCHEMA_VERSION, U32_ZERO, NULL, NULL},
    {CRUX_NETWORK_SETTINGS_KEY_CHECK, SCHEMA_VERSION, U32_ZERO, NULL, NULL},
    {CRUX_NETWORK_SETTINGS_KEY_USE_SAVED,
     SCHEMA_VERSION,
     {.type = CRUX_CONFIG_BOOL, .data.boolean = false},
     NULL,
     NULL},
};

static crux_config_param_t params[P_COUNT];

/* The order is part of the contract, and the saves do not depend on it. The permission is one that
 * no role holds, so that no session lists or changes a parameter alone. */
static const crux_config_service_entry_t entries[P_COUNT] = {
#define ENTRY(index)                                                                               \
    {&params[index], CRUX_NETWORK_SETTINGS_PERMISSION_PRIVATE,                                     \
     CRUX_NETWORK_SETTINGS_PERMISSION_PRIVATE, false, CRUX_CONFIG_ACTIVATION_RESTART}
    ENTRY(P_ADDRESS), ENTRY(P_PREFIX), ENTRY(P_GATEWAY), ENTRY(P_CHECK), ENTRY(P_FLAG),
#undef ENTRY
};

typedef enum { JOB_NONE, JOB_QUEUED, JOB_RUNNING, JOB_FAILED } job_t;

static struct {
    bool booted;
    bool started;
    bool persistence;
    crux_network_settings_config_t config;
    crux_network_boot_report_t boot;
    bool dhcp;         /* This boot started DHCP. Set at boot only. */
    bool stored_valid; /* The next boot would apply `stored`, or DHCP. */
    bool stored_dhcp;  /* With stored_valid: DHCP, and `stored` is zero. */
    crux_network_settings_t stored;
    job_t job;
    bool recovering;
    crux_network_failure_t failure;
    bool pending_dhcp; /* DHCP, and `pending` is zero. */
    crux_network_settings_t pending;
    crux_access_session_t session;
} svc;

/* The lock of `svc`, held only to copy. The operation lock serialises what writes: a save and a
 * recovery. Neither is held across a call that waits, except the operation lock across storage. */
static crux_mutex_t state_lock;
static crux_mutex_t op_lock;
static crux_semaphore_t work_signal;
static crux_semaphore_t sleeper; /* Never given, so that taking it with a timeout is a sleep. */
static bool sync_created;
static bool worker_started;
static crux_thread_t worker_thread;

const crux_config_service_entry_t *crux_network_settings_entries(size_t *count)
{
    if (count != NULL) {
        *count = P_COUNT;
    }
    return entries;
}

/* The set as it is stored, with zero for no gateway, and as a client sees it. */
static crux_network_settings_t normalised(const crux_network_settings_t *settings)
{
    crux_network_settings_t result = *settings;

    if (!result.has_gateway) {
        result.gateway = 0u;
    }
    return result;
}

static bool same(const crux_network_settings_t *a, const crux_network_settings_t *b)
{
    crux_network_settings_t x = normalised(a);
    crux_network_settings_t y = normalised(b);

    return x.address == y.address && x.prefix_length == y.prefix_length &&
           x.has_gateway == y.has_gateway && x.gateway == y.gateway;
}

/* DHCP. Without it in the image nothing here refers to its port. */

bool crux_network_settings_dhcp_supported(void)
{
#ifdef CRUX_NETWORK_SETTINGS_DHCP
    return true;
#else
    return false;
#endif
}

static bool start_dhcp(void)
{
#ifdef CRUX_NETWORK_SETTINGS_DHCP
    return crux_network_settings_port_dhcp_start();
#else
    return false;
#endif
}

void crux_network_settings_lease(crux_network_lease_t *lease)
{
    if (lease == NULL) {
        return;
    }
    memset(lease, 0, sizeof(*lease));
#ifdef CRUX_NETWORK_SETTINGS_DHCP
#ifdef CRUX_NETWORK_SETTINGS_SECOND
    if (network_first_refused()) {
        lease->state = CRUX_NETWORK_LEASE_REFUSED;
        return;
    }
#endif
    if (svc.dhcp) {
        crux_network_settings_port_dhcp_lease(lease);
#ifdef CRUX_NETWORK_SETTINGS_SECOND
        network_hide_no_network(lease);
#endif
    }
#endif
}

/* The stored form of the choice of DHCP. An image without it finds values that it cannot use. */
static bool is_dhcp(const network_stored_t *stored)
{
    return crux_network_settings_dhcp_supported() && stored->address == 0u &&
           stored->prefix_length == 0u && stored->gateway == 0u &&
           stored->check == network_dhcp_check_key();
}

/* The decision. */

static bool missing(crux_config_result_t load)
{
    return load == CRUX_CONFIG_DEFAULT_MISSING;
}

crux_network_boot_reason_t network_decide(const network_stored_t *stored,
                                          crux_network_settings_t *values)
{
    const crux_config_result_t loads[P_COUNT] = {stored->address_load, stored->prefix_load,
                                                 stored->gateway_load, stored->check_load,
                                                 stored->flag_load};
    size_t missing_count = 0u;
    bool rejected = false;
    bool error = false;
    crux_network_settings_t candidate;

    for (size_t index = 0; index < P_COUNT; ++index) {
        if (loads[index] == CRUX_CONFIG_ERR_NOT_SUPPORTED) {
            return CRUX_NETWORK_BOOT_NOT_SUPPORTED;
        }
        error = error || loads[index] < 0;
        rejected = rejected || loads[index] == CRUX_CONFIG_DEFAULT_REJECTED;
        missing_count += missing(loads[index]) ? 1u : 0u;
    }
    if (error) {
        return CRUX_NETWORK_BOOT_STORE_ERROR;
    }
    if (missing_count == P_COUNT) {
        return CRUX_NETWORK_BOOT_NOT_STORED;
    }
    if (rejected) {
        return CRUX_NETWORK_BOOT_RECORD_INVALID;
    }
    /* The recovery command's flag, which is a record like the others. */
    if (stored->flag_load == CRUX_CONFIG_OK && !stored->use_saved) {
        return CRUX_NETWORK_BOOT_DISABLED;
    }
    if (missing_count != 0u) {
        return CRUX_NETWORK_BOOT_INCOMPLETE;
    }
    if (is_dhcp(stored)) {
        return CRUX_NETWORK_BOOT_SAVED_DHCP;
    }
    candidate.address = stored->address;
    candidate.prefix_length = stored->prefix_length;
    candidate.has_gateway = stored->gateway != 0u;
    candidate.gateway = stored->gateway;
    if (!crux_network_settings_validate(&candidate, NULL)) {
        return CRUX_NETWORK_BOOT_VALUES_INVALID;
    }
    if (crux_network_settings_check_key(&candidate) != stored->check) {
        return CRUX_NETWORK_BOOT_CHECK_MISMATCH;
    }
    *values = candidate;
    return CRUX_NETWORK_BOOT_SAVED;
}

/* Loads the five parameters and reads what they then hold. A load that falls back leaves the
 * default, and one that fails leaves what the parameter held, which is the default too. */
static void load_stored(crux_config_param_t *set, network_stored_t *stored)
{
    crux_config_value_t value;
    uint32_t numbers[P_COUNT] = {0};
    bool flag = false;

    memset(stored, 0, sizeof(*stored));
    stored->address_load = crux_config_load(&set[P_ADDRESS]);
    stored->prefix_load = crux_config_load(&set[P_PREFIX]);
    stored->gateway_load = crux_config_load(&set[P_GATEWAY]);
    stored->check_load = crux_config_load(&set[P_CHECK]);
    stored->flag_load = crux_config_load(&set[P_FLAG]);
    for (size_t index = 0; index < P_COUNT; ++index) {
        if (crux_config_read(&set[index], &value) == CRUX_CONFIG_OK) {
            if (value.type == CRUX_CONFIG_U32) {
                numbers[index] = value.data.u32;
            } else if (value.type == CRUX_CONFIG_BOOL) {
                flag = value.data.boolean;
            }
        }
    }
    stored->address = numbers[P_ADDRESS];
    stored->prefix_length = numbers[P_PREFIX];
    stored->gateway = numbers[P_GATEWAY];
    stored->check = numbers[P_CHECK];
    stored->use_saved = flag;
}

static bool init_params(crux_config_param_t *set)
{
    memset(set, 0, sizeof(set[0]) * P_COUNT);
    for (size_t index = 0; index < P_COUNT; ++index) {
        if (crux_config_init(&set[index], &specs[index]) != CRUX_CONFIG_OK) {
            return false;
        }
    }
    return true;
}

#ifdef CRUX_NETWORK_SETTINGS_TESTING
crux_network_boot_reason_t network_test_reboot(crux_network_settings_t *values)
{
    static crux_config_param_t scratch[P_COUNT];
    network_stored_t stored;
    crux_network_settings_t decided = {0};
    crux_network_boot_reason_t reason;

    if (!init_params(scratch)) {
        return CRUX_NETWORK_BOOT_STORE_ERROR;
    }
    load_stored(scratch, &stored);
    reason = network_decide(&stored, &decided);
    if (values != NULL) {
        *values = decided;
    }
    return reason;
}
#endif

crux_network_result_t crux_network_settings_boot(const crux_network_settings_config_t *config,
                                                 crux_network_boot_report_t *report)
{
    network_stored_t stored;
    crux_network_settings_t decided = {0};
    crux_network_settings_t defaults;
    crux_network_boot_reason_t reason;

    if (config == NULL || !crux_network_settings_validate(&config->defaults, NULL)) {
        return CRUX_NETWORK_ERR_INVALID_ARGUMENT;
    }
    defaults = normalised(&config->defaults);
    /* Only a Host test boots twice, and before the Configuration service starts. */
    memset(&svc, 0, sizeof(svc));
    svc.config.defaults = defaults;
    if (!init_params(params)) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    load_stored(params, &stored);
    reason = network_decide(&stored, &decided);
    svc.persistence = reason != CRUX_NETWORK_BOOT_NOT_SUPPORTED;
    svc.stored_dhcp = reason == CRUX_NETWORK_BOOT_SAVED_DHCP;
    svc.stored_valid = reason == CRUX_NETWORK_BOOT_SAVED || svc.stored_dhcp;
    svc.stored = decided;

    svc.boot.source = CRUX_NETWORK_SOURCE_DEFAULT;
    svc.boot.persistence = svc.persistence;
    svc.boot.reason = reason;
    svc.boot.values = defaults;
    if (svc.stored_valid) {
        svc.boot.values = decided;
        if (svc.stored_dhcp ? start_dhcp() : crux_network_settings_port_apply(&decided)) {
            svc.boot.source = CRUX_NETWORK_SOURCE_SAVED;
            svc.boot.applied = true;
            svc.dhcp = svc.stored_dhcp;
        } else {
            /* The interface refused the choice, so the defaults run. The choice stays saved. */
            svc.boot.reason = CRUX_NETWORK_BOOT_APPLY_FAILED;
            svc.boot.values = defaults;
            svc.boot.applied = crux_network_settings_port_apply(&defaults);
        }
    } else {
        svc.boot.applied = crux_network_settings_port_apply(&defaults);
    }
    svc.booted = true;
    if (report != NULL) {
        *report = svc.boot;
    }
    return CRUX_NETWORK_OK;
}

void crux_network_settings_boot_report(crux_network_boot_report_t *report)
{
    if (report != NULL) {
        *report = svc.boot;
    }
}

/* Start. */

static bool expect_parameter(const char *key, crux_config_type_t type)
{
    crux_config_value_t value;

    return crux_config_service_try_read(key, &value, NULL, 0u) == CRUX_CONFIG_SERVICE_OK &&
           value.type == type;
}

crux_network_result_t crux_network_settings_start(void)
{
    if (!svc.booted) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    if (svc.started) {
        return CRUX_NETWORK_OK;
    }
    for (size_t index = 0; index < P_COUNT; ++index) {
        if (!expect_parameter(specs[index].key, specs[index].default_value.type)) {
            return CRUX_NETWORK_ERR_NOT_READY;
        }
    }
#ifdef CRUX_NETWORK_SETTINGS_SECOND
    if (!network_second_ready()) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
#endif
    if (!sync_created) {
        if (crux_mutex_create(&state_lock) != CRUX_OK) {
            return CRUX_NETWORK_ERR_NOT_READY;
        }
        if (crux_mutex_create(&op_lock) != CRUX_OK ||
            crux_semaphore_create(0u, 1u, &work_signal) != CRUX_OK ||
            crux_semaphore_create(0u, 1u, &sleeper) != CRUX_OK) {
            return CRUX_NETWORK_ERR_NOT_READY;
        }
        sync_created = true;
    }
    svc.started = true;
    return CRUX_NETWORK_OK;
}

/* Permission. A session that lacks it is denied by Access, which records the denial. */

static crux_network_result_t check_permission(crux_access_session_t session, const char *permission)
{
    switch (crux_access_check(session, permission)) {
    case CRUX_ACCESS_OK:
        return CRUX_NETWORK_OK;
    case CRUX_ACCESS_ERR_SESSION_INVALID:
        return CRUX_NETWORK_ERR_SESSION_INVALID;
    case CRUX_ACCESS_ERR_NOT_READY:
        return CRUX_NETWORK_ERR_NOT_READY;
    default:
        return CRUX_NETWORK_ERR_DENIED;
    }
}

static bool lock_state(uint32_t wait_ms)
{
    return crux_mutex_lock(state_lock, wait_ms) == CRUX_OK;
}

static void unlock_state(void)
{
    (void)crux_mutex_unlock(state_lock);
}

/* GET. */

crux_network_result_t crux_network_settings_get(crux_access_session_t session,
                                                crux_network_state_t *state)
{
    crux_network_state_t result;
    crux_network_settings_t next;
    crux_network_result_t allowed;

    if (!svc.started) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    allowed = check_permission(session, CRUX_NETWORK_SETTINGS_PERMISSION_READ);
    if (allowed != CRUX_NETWORK_OK) {
        return allowed;
    }
    if (state == NULL) {
        return CRUX_NETWORK_ERR_INVALID_ARGUMENT;
    }
    memset(&result, 0, sizeof(result));
    if (!lock_state(CRUX_NETWORK_SETTINGS_LOCK_WAIT_MS)) {
        return CRUX_NETWORK_ERR_BUSY;
    }
    result.source = svc.boot.source;
    result.dhcp = svc.dhcp;
    result.saved_dhcp = svc.stored_valid && svc.stored_dhcp;
    result.has_saved = svc.stored_valid && !svc.stored_dhcp;
    result.saved = svc.stored;
    result.save = svc.job == JOB_FAILED ? CRUX_NETWORK_SAVE_FAILED
                  : (svc.job == JOB_QUEUED || svc.job == JOB_RUNNING || svc.recovering)
                      ? CRUX_NETWORK_SAVE_PENDING
                      : CRUX_NETWORK_SAVE_NONE;
    result.failure = svc.job == JOB_FAILED ? svc.failure : CRUX_NETWORK_FAILURE_NONE;
    next = svc.stored_valid ? svc.stored : svc.config.defaults;
    unlock_state();

    /* The interface answers outside the lock: the port is native code of the composition. */
    result.has_running = crux_network_settings_port_running(&result.running);
    if (result.has_running) {
        result.running = normalised(&result.running);
    } else {
        memset(&result.running, 0, sizeof(result.running));
    }
    crux_network_settings_lease(&result.lease);
    if (result.dhcp || result.saved_dhcp) {
        /* Whatever the interface holds now, a change between static and DHCP needs a boot, and
         * DHCP that stays needs none. */
        result.reboot_required = result.dhcp != result.saved_dhcp;
    } else {
        result.reboot_required = result.has_running && !same(&next, &result.running);
    }
    *state = result;
    return CRUX_NETWORK_OK;
}

bool crux_network_settings_save_pending(void)
{
    bool pending;

    if (!svc.started) {
        return false;
    }
    if (!lock_state(CRUX_NETWORK_SETTINGS_LOCK_WAIT_MS)) {
        return true;
    }
    pending = svc.job == JOB_QUEUED || svc.job == JOB_RUNNING || svc.recovering;
#ifdef CRUX_NETWORK_SETTINGS_SECOND
    pending = pending || network_second_pending();
#endif
    unlock_state();
    return pending;
}

/* PUT. */

/* Queues a choice that has passed its checks: the values, or DHCP with values of zero. The one
 * check left is the network of the second interface, which needs the lock. */
static crux_network_result_t queue_save(crux_access_session_t session,
                                        const crux_network_settings_t *settings, bool dhcp)
{
    if (!svc.persistence) {
        return CRUX_NETWORK_ERR_NOT_SUPPORTED;
    }
    if (!lock_state(CRUX_NETWORK_SETTINGS_LOCK_WAIT_MS)) {
        return CRUX_NETWORK_ERR_BUSY;
    }
    if (svc.job == JOB_QUEUED || svc.job == JOB_RUNNING || svc.recovering) {
        unlock_state();
        return CRUX_NETWORK_ERR_BUSY;
    }
#ifdef CRUX_NETWORK_SETTINGS_SECOND
    if (!dhcp && network_second_overlaps(settings)) {
        unlock_state();
        return CRUX_NETWORK_ERR_REJECTED;
    }
#endif
    svc.job = JOB_QUEUED;
    svc.failure = CRUX_NETWORK_FAILURE_NONE;
    svc.pending_dhcp = dhcp;
    svc.pending = normalised(settings);
    svc.session = session;
    unlock_state();
    (void)crux_semaphore_give(work_signal);
    return CRUX_NETWORK_OK;
}

crux_network_result_t crux_network_settings_request(crux_access_session_t session,
                                                    const crux_network_settings_t *settings,
                                                    crux_network_findings_t *findings)
{
    crux_network_result_t allowed;

    if (findings != NULL) {
        findings->count = 0u;
    }
    if (!svc.started) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    allowed = check_permission(session, CRUX_NETWORK_SETTINGS_PERMISSION_WRITE);
    if (allowed != CRUX_NETWORK_OK) {
        return allowed;
    }
    if (settings == NULL) {
        return CRUX_NETWORK_ERR_INVALID_ARGUMENT;
    }
    if (!crux_network_settings_validate(settings, findings)) {
        return CRUX_NETWORK_ERR_REJECTED;
    }
    allowed = queue_save(session, settings, false);
#ifdef CRUX_NETWORK_SETTINGS_SECOND
    if (allowed == CRUX_NETWORK_ERR_REJECTED) {
        network_report_in_use(findings);
    }
#endif
    return allowed;
}

crux_network_result_t crux_network_settings_request_dhcp(crux_access_session_t session)
{
    static const crux_network_settings_t no_values = {0u, 0u, false, 0u};
    crux_network_result_t allowed;

    if (!svc.started) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    allowed = check_permission(session, CRUX_NETWORK_SETTINGS_PERMISSION_WRITE);
    if (allowed != CRUX_NETWORK_OK) {
        return allowed;
    }
    if (!crux_network_settings_dhcp_supported()) {
        return CRUX_NETWORK_ERR_NOT_SUPPORTED;
    }
    return queue_save(session, &no_values, true);
}

/* The save. */

/* True while the worker, and no other caller of crux_network_settings_work_once(), saves. Under
 * op_lock. */
static bool worker_saves;

/* One save can wait for the Configuration service several times, so each step of a wait and each of
 * its four saves counts as a pass of the worker: between two reports is at most one save of the
 * Configuration service. */
static void report_progress(void)
{
#ifdef CRUX_SERVICE_PRIORITY_PLACEMENT
    if (worker_saves) {
        crux_service_progress_report(CRUX_SERVICE_THREAD_NETWORK_SETTINGS_WORKER);
    }
#else
    (void)worker_saves;
#endif
}

static crux_network_failure_t failure_of_update(crux_config_service_result_t result)
{
    return result == CRUX_CONFIG_SERVICE_ERR_BUSY ? CRUX_NETWORK_FAILURE_BUSY
                                                  : CRUX_NETWORK_FAILURE_NOT_READY;
}

/* Updates one parameter in memory, waiting out another session's save for a bounded time. Nothing
 * is lost by waiting: no earlier step of this save is unsaved when a phase begins. */
static crux_config_service_result_t update_value(const char *key,
                                                 const crux_config_value_t *candidate)
{
    uint32_t waited = 0u;
    crux_config_service_result_t result;

    for (;;) {
        result = crux_config_service_try_update(key, candidate);
        if (result != CRUX_CONFIG_SERVICE_ERR_BUSY ||
            waited >= CRUX_NETWORK_SETTINGS_BUSY_WAIT_MS) {
            return result;
        }
        (void)crux_semaphore_take(sleeper, CRUX_NETWORK_SETTINGS_BUSY_STEP_MS);
        waited += CRUX_NETWORK_SETTINGS_BUSY_STEP_MS;
        report_progress();
    }
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the index, number and flag differ */
static crux_config_service_result_t update_parameter(size_t index, uint32_t number, bool flag)
{
    crux_config_value_t candidate = {.type = specs[index].default_value.type};

    if (candidate.type == CRUX_CONFIG_BOOL) {
        candidate.data.boolean = flag;
    } else {
        candidate.data.u32 = number;
    }
    return update_value(specs[index].key, &candidate);
}

/* Saves every mark, which is what the Configuration service offers: the marks of this phase, and
 * any that another part of the image made. */
static crux_network_failure_t save_marks(void)
{
    crux_config_service_save_report_t report;
    crux_config_service_result_t result;

    report_progress();
    result = crux_config_service_save_local(&report);
    switch (result) {
    case CRUX_CONFIG_SERVICE_OK:
        return CRUX_NETWORK_FAILURE_NONE;
    case CRUX_CONFIG_SERVICE_ERR_STORE:
        return report.failed_result == CRUX_CONFIG_ERR_NOT_SUPPORTED
                   ? CRUX_NETWORK_FAILURE_NOT_SUPPORTED
                   : CRUX_NETWORK_FAILURE_STORAGE;
    case CRUX_CONFIG_SERVICE_ERR_BUSY:
        return CRUX_NETWORK_FAILURE_BUSY;
    default:
        return CRUX_NETWORK_FAILURE_NOT_READY;
    }
}

/* Updates the named parameters in memory, then saves. A failed update stops before any save, and
 * `*updated` is set only once every update is in memory. */
static crux_network_failure_t phase(const size_t *indexes, const uint32_t *numbers, size_t count,
                                    bool flag, bool *updated)
{
    for (size_t position = 0; position < count; ++position) {
        crux_config_service_result_t result =
            update_parameter(indexes[position], numbers[position], flag);

        if (result != CRUX_CONFIG_SERVICE_OK) {
            return failure_of_update(result);
        }
    }
    *updated = true;
    return save_marks();
}

/* What a save has put in the Configuration service's memory, and so perhaps in the store. A failed
 * save has to take it back. */
typedef struct {
    bool key;  /* The check key of the new set. */
    bool flag; /* The flag, set to true. */
} save_progress_t;

static crux_network_failure_t save_set(const crux_network_settings_t *set, bool dhcp,
                                       save_progress_t *used)
{
    const size_t values_at[3] = {P_ADDRESS, P_PREFIX, P_GATEWAY};
    const uint32_t values[3] = {set->address, set->prefix_length, set->gateway};
    const size_t check_at[1] = {P_CHECK};
    const uint32_t no_check[1] = {0u};
    const uint32_t check[1] = {dhcp ? network_dhcp_check_key()
                                    : crux_network_settings_check_key(set)};
    const size_t flag_at[1] = {P_FLAG};
    const uint32_t flag_number[1] = {0u};
    bool ignored = false; /* The zero and the values need no undoing: they never boot. */
    crux_network_failure_t failure;

    *used = (save_progress_t){false, false};
    failure = phase(check_at, no_check, 1u, false, &ignored);
    if (failure != CRUX_NETWORK_FAILURE_NONE) {
        return failure;
    }
    failure = phase(values_at, values, 3u, false, &ignored);
    if (failure != CRUX_NETWORK_FAILURE_NONE) {
        return failure;
    }
    failure = phase(check_at, check, 1u, false, &used->key);
    if (failure != CRUX_NETWORK_FAILURE_NONE) {
        return failure;
    }
    return phase(flag_at, flag_number, 1u, true, &used->flag);
}

/* Makes the set of a failed save one that cannot boot: the flag false, if the save had set it, and
 * a check key of zero, which no set has.
 *
 * In memory first, because the failed save left marks that a later save of any session would write,
 * and they would complete the set that the display calls failed. The flag goes first, so that such
 * a save between the two updates stores it false.
 *
 * Then in the store, which may hold the new values already: a failed write may have landed, or
 * another session's save may have written the marks before they were taken back. No save is made
 * when the zero is not in memory, because it would write the new check key.
 *
 * A save that failed before it used the check key needs none of this. The store holds the zero of
 * the first phase, or the old set, which may still be whole, and no mark completes a set.
 *
 * Best effort. If the store refuses the zero too, the mark stays for the next save. */
static void invalidate_failed_set(const save_progress_t *used)
{
    if (used->flag) {
        (void)update_parameter(P_FLAG, 0u, false);
    }
    if (used->key && update_parameter(P_CHECK, 0u, false) == CRUX_CONFIG_SERVICE_OK) {
        (void)save_marks();
    }
}

static bool save_once(bool on_worker)
{
    crux_network_settings_t set;
    crux_access_session_t session;
    crux_network_failure_t failure;
    save_progress_t used;
    bool dhcp;

    if (!svc.started || crux_mutex_lock(op_lock, CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS) != CRUX_OK) {
        return false;
    }
    if (!lock_state(CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS)) {
        (void)crux_mutex_unlock(op_lock);
        return false;
    }
    if (svc.job != JOB_QUEUED) {
        unlock_state();
        (void)crux_mutex_unlock(op_lock);
        return false;
    }
    worker_saves = on_worker;
    svc.job = JOB_RUNNING;
    set = svc.pending;
    dhcp = svc.pending_dhcp;
    session = svc.session;
    unlock_state();

    failure = save_set(&set, dhcp, &used);
    if (failure != CRUX_NETWORK_FAILURE_NONE) {
        /* Before the failure is published, so that it is not told while the set can still boot. */
        invalidate_failed_set(&used);
    }

    /* Nothing else ends a running save, so the state is still this thread's. A server-thread call
     * waits briefly, and this thread may wait longer, because nothing waits on it. */
    while (!lock_state(CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS)) {
    }
    if (failure == CRUX_NETWORK_FAILURE_NONE) {
        svc.job = JOB_NONE;
        svc.stored_valid = true;
        svc.stored_dhcp = dhcp;
        svc.stored = set;
    } else {
        /* A failed save may have changed stored bytes, so the stored set is not known to be whole.
         */
        svc.job = JOB_FAILED;
        svc.stored_valid = false;
    }
    svc.failure = failure;
    svc.session.value = 0u;
    unlock_state();
    worker_saves = false;
    (void)crux_mutex_unlock(op_lock);

    crux_network_settings_port_event(failure == CRUX_NETWORK_FAILURE_NONE
                                         ? CRUX_NETWORK_SETTINGS_EVENT_CHANGED
                                         : CRUX_NETWORK_SETTINGS_EVENT_SAVE_FAILED,
                                     session);
    return true;
}

/* One queued save of either interface, the first one's before the second one's. */
static bool save_any(bool on_worker)
{
#ifdef CRUX_NETWORK_SETTINGS_SECOND
    return save_once(on_worker) || network_second_save_once(on_worker);
#else
    return save_once(on_worker);
#endif
}

bool crux_network_settings_work_once(void)
{
    return save_any(false);
}

static void worker_main(void *argument)
{
    (void)argument;
#ifdef CRUX_SERVICE_PRIORITY_PLACEMENT
    /* First, so that the worker does its work at its per-service priority (ADR-0002 P3). */
    crux_service_priority_place(CRUX_SERVICE_THREAD_NETWORK_SETTINGS_WORKER);
#endif
    for (;;) {
#ifdef CRUX_SERVICE_PRIORITY_PLACEMENT
        /* Once per pass, which waits at most CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS, and during a
         * save (report_progress()). */
        crux_service_progress_report(CRUX_SERVICE_THREAD_NETWORK_SETTINGS_WORKER);
#endif
        (void)crux_semaphore_take(work_signal, CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS);
        while (save_any(true)) {
        }
    }
}

crux_network_result_t crux_network_settings_start_worker(void)
{
    static const crux_thread_options_t options = {0u, CRUX_THREAD_PRIORITY_LOW};

    if (!svc.started) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    if (worker_started) {
        return CRUX_NETWORK_OK;
    }
    if (crux_thread_create(&options, worker_main, NULL, &worker_thread) != CRUX_OK) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    worker_started = true;
    return CRUX_NETWORK_OK;
}

/* Recovery. */

crux_network_result_t crux_network_settings_recover(crux_access_session_t session)
{
    crux_network_failure_t failure;
    crux_config_service_result_t updated;
    crux_network_result_t result;
    bool failed_before = false;

    if (!svc.started) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    result = check_permission(session, CRUX_NETWORK_SETTINGS_PERMISSION_WRITE);
    if (result != CRUX_NETWORK_OK) {
        return result;
    }
    if (!svc.persistence) {
        return CRUX_NETWORK_ERR_NOT_SUPPORTED;
    }
    if (!lock_state(CRUX_NETWORK_SETTINGS_LOCK_WAIT_MS)) {
        return CRUX_NETWORK_ERR_BUSY;
    }
    if (svc.job == JOB_QUEUED || svc.job == JOB_RUNNING || svc.recovering) {
        unlock_state();
        return CRUX_NETWORK_ERR_BUSY;
    }
    svc.recovering = true;
    failed_before = svc.job == JOB_FAILED;
    unlock_state();

    if (crux_mutex_lock(op_lock, CRUX_NETWORK_SETTINGS_OP_WAIT_MS) != CRUX_OK) {
        while (!lock_state(CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS)) {
        }
        svc.recovering = false;
        unlock_state();
        return CRUX_NETWORK_ERR_BUSY;
    }
    /* Only the flag, and after a failed save also a check key of zero, which the failed save tried
     * to leave and may not have. The values stay stored and are not used until a save sets the flag
     * again. Without the zero, the check key that a failed save left marked would be written first,
     * and a power loss after it would make the failed set bootable. So nothing is saved then. */
    updated = failed_before ? update_parameter(P_CHECK, 0u, false) : CRUX_CONFIG_SERVICE_OK;
    if (updated == CRUX_CONFIG_SERVICE_OK) {
        updated = update_parameter(P_FLAG, 0u, false);
    }
    failure = updated == CRUX_CONFIG_SERVICE_OK ? save_marks() : failure_of_update(updated);
    while (!lock_state(CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS)) {
    }
    svc.recovering = false;
    if (failure == CRUX_NETWORK_FAILURE_NONE) {
        svc.stored_valid = false;
    }
    unlock_state();
    (void)crux_mutex_unlock(op_lock);

    crux_network_settings_port_event(failure == CRUX_NETWORK_FAILURE_NONE
                                         ? CRUX_NETWORK_SETTINGS_EVENT_SAVED_IGNORED
                                         : CRUX_NETWORK_SETTINGS_EVENT_SAVE_FAILED,
                                     session);
    if (failure == CRUX_NETWORK_FAILURE_NONE) {
        return CRUX_NETWORK_OK;
    }
    return failure == CRUX_NETWORK_FAILURE_BUSY ? CRUX_NETWORK_ERR_BUSY : CRUX_NETWORK_ERR_STORE;
}

#ifdef CRUX_NETWORK_SETTINGS_SECOND
/* What the second interface uses of this file. */

bool network_booted(void)
{
    return svc.booted;
}

bool network_started(void)
{
    return svc.started;
}

crux_network_result_t network_check_permission(crux_access_session_t session,
                                               const char *permission)
{
    return check_permission(session, permission);
}

bool network_lock(uint32_t wait_ms)
{
    return lock_state(wait_ms);
}

void network_unlock(void)
{
    unlock_state();
}

bool network_op_lock(uint32_t wait_ms)
{
    return crux_mutex_lock(op_lock, wait_ms) == CRUX_OK;
}

void network_op_unlock(void)
{
    (void)crux_mutex_unlock(op_lock);
}

void network_wake_worker(void)
{
    (void)crux_semaphore_give(work_signal);
}

void network_set_worker_saves(bool on_worker)
{
    worker_saves = on_worker;
}

crux_config_service_result_t network_update(const char *key, const crux_config_value_t *candidate)
{
    return update_value(key, candidate);
}

crux_network_failure_t network_save_marks(void)
{
    return save_marks();
}

crux_network_failure_t network_failure_of_update(crux_config_service_result_t result)
{
    return failure_of_update(result);
}

bool network_first_dhcp(void)
{
    return svc.dhcp;
}

bool network_first_default_overlaps(const crux_network_settings_t *settings)
{
    return network_overlap(&svc.config.defaults, settings);
}

bool network_first_next(crux_network_settings_t *next)
{
    if (svc.job == JOB_QUEUED || svc.job == JOB_RUNNING) {
        *next = svc.pending;
        return !svc.pending_dhcp;
    }
    *next = svc.stored_valid ? svc.stored : svc.config.defaults;
    return !(svc.stored_valid && svc.stored_dhcp);
}
#endif
