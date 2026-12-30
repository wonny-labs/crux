/* SPDX-License-Identifier: Apache-2.0 */
/* The second network interface of the network settings service: its one parameter, its boot, its
 * state and its requests. See <crux/network_settings_second.h> and
 * docs/network-settings-service.md.
 *
 * What is stored is one text, so a save is one write, and a power cut leaves the old text or the
 * new one. A failed write may have landed, so a failed save puts the old text back and writes it.
 *
 * The state lock and the operation lock of network_settings.c cover this state as they cover that
 * of the first interface, so a request sees both. `refused` is written on the thread that calls
 * crux_network_second_check_leases() and read on any. */
#include "network_settings_internal.h"
#include "network_settings_port.h"

#include <crux/network_settings_second.h>
#include <crux/network_settings_second_port.h>
#ifdef CRUX_NETWORK_SETTINGS_DHCP
#include <crux/network_settings_dhcp_port.h>
#endif

#include <stdatomic.h>
#include <string.h>

#define SCHEMA_VERSION 1u
#define DHCP_TEXT "dhcp"
/* An address, a slash, two digits and a terminator. */
#define TEXT_SIZE (CRUX_NETWORK_SETTINGS_IPV4_TEXT_SIZE + 3u)

static const crux_config_spec_t spec = {
    CRUX_NETWORK_SECOND_KEY,
    SCHEMA_VERSION,
    {.type = CRUX_CONFIG_STRING, .data.string = {.text = "", .length = 0u}},
    NULL,
    NULL};
static crux_config_param_t param;
static char param_text[TEXT_SIZE];

static const crux_config_service_entry_t entry = {&param, CRUX_NETWORK_SETTINGS_PERMISSION_PRIVATE,
                                                  CRUX_NETWORK_SETTINGS_PERMISSION_PRIVATE, false,
                                                  CRUX_CONFIG_ACTIVATION_RESTART};

/* What a text asks for. */
typedef enum { CHOICE_DEFAULT, CHOICE_STATIC, CHOICE_DHCP } choice_kind_t;
typedef struct {
    choice_kind_t kind;
    crux_network_settings_t values; /* Zero unless static. */
} choice_t;

typedef enum { JOB_NONE, JOB_QUEUED, JOB_RUNNING, JOB_FAILED } job_t;

static struct {
    bool booted;
    bool persistence;
    bool dhcp; /* This boot started DHCP. Set at boot only. */
    crux_network_settings_t defaults;
    crux_network_boot_report_t boot;
    choice_t stored; /* What the next boot finds. The default when that is not known. */
    job_t job;
    bool recovering;
    crux_network_failure_t failure;
    choice_t pending;
    crux_access_session_t session;
    char text[TEXT_SIZE]; /* The last text that the store held for certain. Under op_lock. */
} second;

/* The lease of this interface was refused, and its client is stopped until the next attempt. */
typedef struct {
    atomic_bool refused;
    uint64_t since_ms; /* Only the thread of the check. */
} refusal_t;
static refusal_t first_refusal, second_refusal;

const crux_config_service_entry_t *crux_network_second_entries(size_t *count)
{
    if (count != NULL) {
        *count = CRUX_NETWORK_SECOND_ENTRY_COUNT;
    }
    return &entry;
}

/* The networks. */

bool network_overlap(const crux_network_settings_t *a, const crux_network_settings_t *b)
{
    const uint32_t shorter =
        a->prefix_length < b->prefix_length ? a->prefix_length : b->prefix_length;

    return shorter == 0u || ((a->address ^ b->address) >> (32u - shorter)) == 0u;
}

void network_report_in_use(crux_network_findings_t *findings)
{
    if (findings != NULL) {
        findings->count = 1u;
        findings->items[0].field = CRUX_NETWORK_FIELD_ADDRESS;
        findings->items[0].problem = CRUX_NETWORK_PROBLEM_SUBNET_IN_USE;
    }
}

/* The static address of this interface at the next boot, beside the address that the first one gets
 * then, or NULL for DHCP on the first. False for none. Under the state lock. */
static bool next_beside(const crux_network_settings_t *first, crux_network_settings_t *next)
{
    if (second.stored.kind == CHOICE_DHCP) {
        return false;
    }
    if (second.stored.kind == CHOICE_STATIC &&
        (first == NULL || !network_overlap(first, &second.stored.values))) {
        *next = second.stored.values;
        return true;
    }
    *next = second.defaults;
    return first == NULL || !network_overlap(first, &second.defaults);
}

bool network_second_overlaps(const crux_network_settings_t *first)
{
    const choice_t *next =
        second.job == JOB_QUEUED || second.job == JOB_RUNNING ? &second.pending : &second.stored;

    if (next->kind == CHOICE_DHCP) {
        return false;
    }
    return network_overlap(first, next->kind == CHOICE_STATIC ? &next->values : &second.defaults);
}

/* The text. */

static void write_text(const choice_t *choice, char *text)
{
    size_t used;

    text[0] = '\0';
    if (choice->kind == CHOICE_DHCP) {
        memcpy(text, DHCP_TEXT, sizeof(DHCP_TEXT));
    } else if (choice->kind == CHOICE_STATIC) {
        crux_network_settings_format_ipv4(choice->values.address, text);
        used = strlen(text);
        text[used++] = '/';
        if (choice->values.prefix_length >= 10u) {
            text[used++] = (char)('0' + choice->values.prefix_length / 10u);
        }
        text[used++] = (char)('0' + choice->values.prefix_length % 10u);
        text[used] = '\0';
    }
}

/* Reads what write_text() writes, and nothing else. */
static bool read_text(const char *text, choice_t *choice)
{
    const char *slash = strchr(text, '/');
    char again[TEXT_SIZE];

    memset(choice, 0, sizeof(*choice));
    if (text[0] == '\0') {
        choice->kind = CHOICE_DEFAULT;
        return true;
    }
    if (strcmp(text, DHCP_TEXT) == 0) {
        choice->kind = CHOICE_DHCP;
        return crux_network_settings_dhcp_supported();
    }
    choice->kind = CHOICE_STATIC;
    if (slash == NULL ||
        !crux_network_settings_parse_ipv4(text, (size_t)(slash - text), &choice->values.address)) {
        return false;
    }
    for (const char *digit = slash + 1; *digit >= '0' && *digit <= '9'; ++digit) {
        choice->values.prefix_length =
            choice->values.prefix_length * 10u + (uint32_t)(*digit - '0');
    }
    if (!crux_network_settings_validate(&choice->values, NULL)) {
        return false;
    }
    write_text(choice, again);
    return strcmp(text, again) == 0;
}

/* The decision and the boot. */

static bool init_param(crux_config_param_t *parameter, char *storage)
{
    memset(parameter, 0, sizeof(*parameter));
    return crux_config_init_string(parameter, &spec, storage, TEXT_SIZE) == CRUX_CONFIG_OK;
}

static crux_network_boot_reason_t load(crux_config_param_t *parameter, choice_t *choice)
{
    const crux_config_result_t loaded = crux_config_load(parameter);
    crux_config_value_t value;

    memset(choice, 0, sizeof(*choice));
    if (loaded == CRUX_CONFIG_ERR_NOT_SUPPORTED) {
        return CRUX_NETWORK_BOOT_NOT_SUPPORTED;
    }
    if (loaded == CRUX_CONFIG_DEFAULT_MISSING) {
        return CRUX_NETWORK_BOOT_NOT_STORED;
    }
    if (loaded == CRUX_CONFIG_DEFAULT_REJECTED) {
        return CRUX_NETWORK_BOOT_RECORD_INVALID;
    }
    if (loaded != CRUX_CONFIG_OK || crux_config_read(parameter, &value) != CRUX_CONFIG_OK) {
        return CRUX_NETWORK_BOOT_STORE_ERROR;
    }
    if (!read_text(value.data.string.text, choice)) {
        memset(choice, 0, sizeof(*choice));
        return CRUX_NETWORK_BOOT_VALUES_INVALID;
    }
    switch (choice->kind) {
    case CHOICE_STATIC:
        return CRUX_NETWORK_BOOT_SAVED;
    case CHOICE_DHCP:
        return CRUX_NETWORK_BOOT_SAVED_DHCP;
    case CHOICE_DEFAULT:
    default:
        return CRUX_NETWORK_BOOT_DISABLED;
    }
}

#ifdef CRUX_NETWORK_SETTINGS_TESTING
crux_network_boot_reason_t network_second_test_reboot(crux_network_settings_t *values)
{
    static crux_config_param_t scratch;
    static char scratch_text[TEXT_SIZE];
    choice_t choice;
    crux_network_boot_reason_t reason;

    if (!init_param(&scratch, scratch_text)) {
        return CRUX_NETWORK_BOOT_STORE_ERROR;
    }
    reason = load(&scratch, &choice);
    if (values != NULL) {
        *values = choice.values;
    }
    return reason;
}
#endif

static bool start_client(void)
{
#ifdef CRUX_NETWORK_SETTINGS_DHCP
    return crux_network_second_port_dhcp_start();
#else
    return false;
#endif
}

/* Applies the address, unless the first interface runs a static one in the same network. */
static bool apply(const crux_network_settings_t *settings, const crux_network_settings_t *first)
{
    if (first != NULL && network_overlap(first, settings)) {
        second.boot.reason = CRUX_NETWORK_BOOT_OVERLAP;
        return false;
    }
    second.boot.values = *settings;
    return crux_network_second_port_apply(settings);
}

crux_network_result_t crux_network_second_boot(const crux_network_settings_config_t *config,
                                               crux_network_boot_report_t *report)
{
    crux_network_boot_report_t other;
    const crux_network_settings_t *first = NULL;
    bool saved = false;

    if (!network_booted()) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    if (config == NULL || config->defaults.has_gateway ||
        !crux_network_settings_validate(&config->defaults, NULL) ||
        network_first_default_overlaps(&config->defaults)) {
        return CRUX_NETWORK_ERR_INVALID_ARGUMENT;
    }
    crux_network_settings_boot_report(&other);
    if (!network_first_dhcp()) {
        first = &other.values;
    }
    /* Only a Host test boots twice, as for the first interface. */
    memset(&second, 0, sizeof(second));
    atomic_store(&first_refusal.refused, false);
    atomic_store(&second_refusal.refused, false);
    second.defaults = config->defaults;
    second.defaults.gateway = 0u;
    if (!init_param(&param, param_text)) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    second.boot.reason = load(&param, &second.stored);
    second.persistence = second.boot.reason != CRUX_NETWORK_BOOT_NOT_SUPPORTED;
    second.boot.persistence = second.persistence;
    memcpy(second.text, param_text, sizeof(second.text));

    if (second.stored.kind != CHOICE_DEFAULT) {
        if (second.stored.kind == CHOICE_DHCP) {
            saved = start_client();
            second.dhcp = saved;
        } else {
            saved = apply(&second.stored.values, first);
        }
        if (!saved && second.boot.reason != CRUX_NETWORK_BOOT_OVERLAP) {
            second.boot.reason = CRUX_NETWORK_BOOT_APPLY_FAILED;
        }
    }
    second.boot.source = saved ? CRUX_NETWORK_SOURCE_SAVED : CRUX_NETWORK_SOURCE_DEFAULT;
    second.boot.applied = saved || apply(&second.defaults, first);
    second.booted = true;
    if (report != NULL) {
        *report = second.boot;
    }
    return CRUX_NETWORK_OK;
}

bool network_second_ready(void)
{
    crux_config_value_t value;
    char text[TEXT_SIZE];

    return second.booted &&
           crux_config_service_try_read(spec.key, &value, text, sizeof(text)) ==
               CRUX_CONFIG_SERVICE_OK &&
           value.type == CRUX_CONFIG_STRING;
}

/* The leases. */

bool network_first_refused(void)
{
    return atomic_load(&first_refusal.refused);
}

#ifdef CRUX_NETWORK_SETTINGS_DHCP
/* What a port reports for an address whose netmask has no prefix length. */
static bool has_no_network(const crux_network_lease_t *lease)
{
    return lease->state == CRUX_NETWORK_LEASE_HELD && lease->values.prefix_length == 0u;
}

void network_hide_no_network(crux_network_lease_t *lease)
{
    if (has_no_network(lease)) {
        *lease = (crux_network_lease_t){.state = CRUX_NETWORK_LEASE_SEARCHING};
    }
}
#endif

void crux_network_second_lease(crux_network_lease_t *lease)
{
    if (lease == NULL) {
        return;
    }
    memset(lease, 0, sizeof(*lease));
#ifdef CRUX_NETWORK_SETTINGS_DHCP
    if (atomic_load(&second_refusal.refused)) {
        lease->state = CRUX_NETWORK_LEASE_REFUSED;
    } else if (second.dhcp) {
        crux_network_second_port_dhcp_lease(lease);
        network_hide_no_network(lease);
    }
#endif
}

#ifdef CRUX_NETWORK_SETTINGS_DHCP
static void retry(refusal_t *refusal, bool (*start)(void), uint64_t now_ms)
{
    if (!atomic_load(&refusal->refused) ||
        now_ms - refusal->since_ms < CRUX_NETWORK_SECOND_RETRY_MS) {
        return;
    }
    refusal->since_ms = now_ms;
    if (start()) {
        atomic_store(&refusal->refused, false);
    }
}

/* The flag first, so that nobody reads the stopped client as one that never ran. */
static void refuse(refusal_t *refusal, void (*stop)(void), uint64_t now_ms)
{
    refusal->since_ms = now_ms;
    atomic_store(&refusal->refused, true);
    stop();
}

/* Without a network the lease cannot be compared, so it goes whatever the other interface has. */
static bool refuse_no_network(refusal_t *refusal, void (*read)(crux_network_lease_t *),
                              void (*stop)(void), uint64_t now_ms)
{
    crux_network_lease_t lease = {0};

    read(&lease);
    if (!has_no_network(&lease)) {
        return false;
    }
    refuse(refusal, stop, now_ms);
    return true;
}

crux_network_refused_t crux_network_second_check_leases(uint64_t now_ms)
{
    crux_network_settings_t first = {0};
    crux_network_settings_t own = {0};

    if (!second.booted || (!second.dhcp && !network_first_dhcp())) {
        return CRUX_NETWORK_REFUSED_NONE;
    }
    retry(&first_refusal, crux_network_settings_port_dhcp_start, now_ms);
    retry(&second_refusal, crux_network_second_port_dhcp_start, now_ms);
    if (network_first_dhcp() &&
        refuse_no_network(&first_refusal, crux_network_settings_port_dhcp_lease,
                          crux_network_settings_port_dhcp_stop, now_ms)) {
        return CRUX_NETWORK_REFUSED_FIRST;
    }
    if (second.dhcp && refuse_no_network(&second_refusal, crux_network_second_port_dhcp_lease,
                                         crux_network_second_port_dhcp_stop, now_ms)) {
        return CRUX_NETWORK_REFUSED_SECOND;
    }
    if (!crux_network_settings_port_running(&first) || !crux_network_second_port_running(&own) ||
        !network_overlap(&first, &own)) {
        return CRUX_NETWORK_REFUSED_NONE;
    }
    if (second.dhcp) {
        refuse(&second_refusal, crux_network_second_port_dhcp_stop, now_ms);
        return CRUX_NETWORK_REFUSED_SECOND;
    }
    refuse(&first_refusal, crux_network_settings_port_dhcp_stop, now_ms);
    return CRUX_NETWORK_REFUSED_FIRST;
}
#else
crux_network_refused_t crux_network_second_check_leases(uint64_t now_ms)
{
    (void)now_ms;
    return CRUX_NETWORK_REFUSED_NONE;
}
#endif

/* The state. */

static bool same(const crux_network_settings_t *a, const crux_network_settings_t *b)
{
    return a->address == b->address && a->prefix_length == b->prefix_length;
}

bool network_second_pending(void)
{
    return second.job == JOB_QUEUED || second.job == JOB_RUNNING || second.recovering;
}

crux_network_result_t crux_network_second_get(crux_access_session_t session,
                                              crux_network_state_t *state)
{
    crux_network_state_t result;
    crux_network_settings_t first;
    crux_network_settings_t next = {0};
    crux_network_result_t allowed;
    bool has_next;

    if (!network_started()) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    allowed = network_check_permission(session, CRUX_NETWORK_SETTINGS_PERMISSION_READ);
    if (allowed != CRUX_NETWORK_OK) {
        return allowed;
    }
    if (state == NULL) {
        return CRUX_NETWORK_ERR_INVALID_ARGUMENT;
    }
    memset(&result, 0, sizeof(result));
    if (!network_lock(CRUX_NETWORK_SETTINGS_LOCK_WAIT_MS)) {
        return CRUX_NETWORK_ERR_BUSY;
    }
    result.source = second.boot.source;
    result.dhcp = second.dhcp;
    result.saved_dhcp = second.stored.kind == CHOICE_DHCP;
    result.has_saved = second.stored.kind == CHOICE_STATIC;
    result.saved = second.stored.values;
    result.save = second.job == JOB_FAILED   ? CRUX_NETWORK_SAVE_FAILED
                  : network_second_pending() ? CRUX_NETWORK_SAVE_PENDING
                                             : CRUX_NETWORK_SAVE_NONE;
    result.failure = second.failure;
    has_next = next_beside(network_first_next(&first) ? &first : NULL, &next);
    network_unlock();

    result.has_running = crux_network_second_port_running(&result.running);
    if (!result.has_running) {
        memset(&result.running, 0, sizeof(result.running));
    }
    crux_network_second_lease(&result.lease);
    if (result.dhcp || result.saved_dhcp) {
        result.reboot_required = result.dhcp != result.saved_dhcp;
    } else if (result.has_running) {
        result.reboot_required = !has_next || !same(&next, &result.running);
    } else {
        /* An overlap left this interface without an address, and the next boot has one for it. */
        result.reboot_required = has_next && second.boot.reason == CRUX_NETWORK_BOOT_OVERLAP;
    }
    *state = result;
    return CRUX_NETWORK_OK;
}

/* The request. */

static crux_network_result_t queue_save(crux_access_session_t session, const choice_t *choice)
{
    crux_network_settings_t first;

    if (!second.persistence) {
        return CRUX_NETWORK_ERR_NOT_SUPPORTED;
    }
    if (!network_lock(CRUX_NETWORK_SETTINGS_LOCK_WAIT_MS)) {
        return CRUX_NETWORK_ERR_BUSY;
    }
    if (network_second_pending()) {
        network_unlock();
        return CRUX_NETWORK_ERR_BUSY;
    }
    if (choice->kind == CHOICE_STATIC && network_first_next(&first) &&
        network_overlap(&first, &choice->values)) {
        network_unlock();
        return CRUX_NETWORK_ERR_REJECTED;
    }
    second.job = JOB_QUEUED;
    second.failure = CRUX_NETWORK_FAILURE_NONE;
    second.pending = *choice;
    second.session = session;
    network_unlock();
    network_wake_worker();
    return CRUX_NETWORK_OK;
}

crux_network_result_t crux_network_second_request(crux_access_session_t session,
                                                  const crux_network_settings_t *settings,
                                                  crux_network_findings_t *findings)
{
    choice_t choice = {.kind = CHOICE_STATIC};
    crux_network_result_t result;

    if (findings != NULL) {
        findings->count = 0u;
    }
    if (!network_started()) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    result = network_check_permission(session, CRUX_NETWORK_SETTINGS_PERMISSION_WRITE);
    if (result != CRUX_NETWORK_OK) {
        return result;
    }
    if (settings == NULL || settings->has_gateway) {
        return CRUX_NETWORK_ERR_INVALID_ARGUMENT;
    }
    if (!crux_network_settings_validate(settings, findings)) {
        return CRUX_NETWORK_ERR_REJECTED;
    }
    choice.values = *settings;
    choice.values.gateway = 0u;
    result = queue_save(session, &choice);
    if (result == CRUX_NETWORK_ERR_REJECTED) {
        network_report_in_use(findings);
    }
    return result;
}

crux_network_result_t crux_network_second_request_dhcp(crux_access_session_t session)
{
    const choice_t choice = {.kind = CHOICE_DHCP};
    crux_network_result_t allowed;

    if (!network_started()) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    allowed = network_check_permission(session, CRUX_NETWORK_SETTINGS_PERMISSION_WRITE);
    if (allowed != CRUX_NETWORK_OK) {
        return allowed;
    }
    if (!crux_network_settings_dhcp_supported()) {
        return CRUX_NETWORK_ERR_NOT_SUPPORTED;
    }
    return queue_save(session, &choice);
}

/* The save. */

/* Under the operation lock. `*updated` says that the text reached the service's memory, and so
 * perhaps the store. */
static crux_network_failure_t save_text(const char *text, bool *updated)
{
    const crux_config_value_t value = {.type = CRUX_CONFIG_STRING,
                                       .data.string = {.text = text, .length = strlen(text)}};
    const crux_config_service_result_t result = network_update(spec.key, &value);
    crux_network_failure_t failure;

    *updated = result == CRUX_CONFIG_SERVICE_OK;
    if (!*updated) {
        return network_failure_of_update(result);
    }
    failure = network_save_marks();
    if (failure == CRUX_NETWORK_FAILURE_NONE && text != second.text) {
        memcpy(second.text, text, strlen(text) + 1u);
    }
    return failure;
}

/* Saves the choice. After a failure `*kept` says that the store holds the earlier text: nothing was
 * written, or it was written back. If the store refuses that too, its mark stays for the next save.
 */
static crux_network_failure_t save_choice(const choice_t *choice, bool *kept)
{
    char text[TEXT_SIZE];
    bool updated;
    crux_network_failure_t failure;

    write_text(choice, text);
    failure = save_text(text, &updated);
    *kept = failure == CRUX_NETWORK_FAILURE_NONE || !updated ||
            save_text(second.text, &updated) == CRUX_NETWORK_FAILURE_NONE;
    return failure;
}

bool network_second_save_once(bool on_worker)
{
    choice_t choice;
    crux_access_session_t session;
    crux_network_failure_t failure;
    bool kept;

    if (!network_started() || !network_op_lock(CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS)) {
        return false;
    }
    if (!network_lock(CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS)) {
        network_op_unlock();
        return false;
    }
    if (second.job != JOB_QUEUED) {
        network_unlock();
        network_op_unlock();
        return false;
    }
    second.job = JOB_RUNNING;
    choice = second.pending;
    session = second.session;
    network_unlock();

    network_set_worker_saves(on_worker);
    failure = save_choice(&choice, &kept);
    network_set_worker_saves(false);

    /* As in network_settings.c: nothing else ends a running save, and nothing waits on this. */
    while (!network_lock(CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS)) {
    }
    if (failure == CRUX_NETWORK_FAILURE_NONE) {
        second.job = JOB_NONE;
        second.stored = choice;
    } else {
        second.job = JOB_FAILED;
        if (!kept) {
            memset(&second.stored, 0, sizeof(second.stored));
        }
    }
    second.failure = failure;
    second.session.value = 0u;
    network_unlock();
    network_op_unlock();

    crux_network_settings_port_event(failure == CRUX_NETWORK_FAILURE_NONE
                                         ? CRUX_NETWORK_SETTINGS_EVENT_SECOND_CHANGED
                                         : CRUX_NETWORK_SETTINGS_EVENT_SECOND_SAVE_FAILED,
                                     session);
    return true;
}

/* Recovery. */

crux_network_result_t crux_network_second_recover(crux_access_session_t session)
{
    crux_network_failure_t failure;
    crux_network_result_t result;
    bool updated;

    if (!network_started()) {
        return CRUX_NETWORK_ERR_NOT_READY;
    }
    result = network_check_permission(session, CRUX_NETWORK_SETTINGS_PERMISSION_WRITE);
    if (result != CRUX_NETWORK_OK) {
        return result;
    }
    if (!second.persistence) {
        return CRUX_NETWORK_ERR_NOT_SUPPORTED;
    }
    if (!network_lock(CRUX_NETWORK_SETTINGS_LOCK_WAIT_MS)) {
        return CRUX_NETWORK_ERR_BUSY;
    }
    if (network_second_pending()) {
        network_unlock();
        return CRUX_NETWORK_ERR_BUSY;
    }
    second.recovering = true;
    network_unlock();

    if (!network_op_lock(CRUX_NETWORK_SETTINGS_OP_WAIT_MS)) {
        while (!network_lock(CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS)) {
        }
        second.recovering = false;
        network_unlock();
        return CRUX_NETWORK_ERR_BUSY;
    }
    failure = save_text("", &updated);
    while (!network_lock(CRUX_NETWORK_SETTINGS_WORKER_WAIT_MS)) {
    }
    second.recovering = false;
    if (failure == CRUX_NETWORK_FAILURE_NONE) {
        memset(&second.stored, 0, sizeof(second.stored));
    }
    network_unlock();
    network_op_unlock();

    crux_network_settings_port_event(failure == CRUX_NETWORK_FAILURE_NONE
                                         ? CRUX_NETWORK_SETTINGS_EVENT_SECOND_SAVED_IGNORED
                                         : CRUX_NETWORK_SETTINGS_EVENT_SECOND_SAVE_FAILED,
                                     session);
    if (failure == CRUX_NETWORK_FAILURE_NONE) {
        return CRUX_NETWORK_OK;
    }
    return failure == CRUX_NETWORK_FAILURE_BUSY ? CRUX_NETWORK_ERR_BUSY : CRUX_NETWORK_ERR_STORE;
}
