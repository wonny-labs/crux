/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The composition zone of Access: the one place that starts the storage, the security events, the
 * credential store, Crux Access and the configuration and status services. It implements the port
 * that framework/src declares (management_port.h) in the order that the port documents, with the
 * public headers of the Crux services, the composition interfaces the zone may name
 * (<crux/file_zephyr.h> through the storage port, and <crux/credential_store_zephyr.h> for the
 * factory reset) and one Zephyr header on the zone's allow-list, <zephyr/fs/fs.h>, for the
 * settings file. It names nothing of TLS or the web: with web management
 * (CONFIG_CRUX_FRAMEWORK_MANAGEMENT) it calls the web part of the zone (web_start.h,
 * management_start.c) at the two places that the port names, and without it the image has no TLS
 * certificate, web server or listener.
 *
 * The roles, the session limits and the three permission names are the product's policy
 * (management_policy.h, plain C). This file copies the policy into the Crux type member by member
 * and refuses to start when the product's copy of a permission name is not the Crux text. The
 * password rule is left to Crux's reference rule. No account is made here: in the base image the
 * first account is made from the serial console (cli_start.c), which starts after this sequence.
 *
 * Status: built in CI for the board and run on native_sim; never run on a board.
 *
 * A credential store that Crux reports as unusable (CRUX_CREDENTIAL_ERR_UNUSABLE) ends the start,
 * because nothing after it could keep a key or an account. That is fine on a RAM disk, where the
 * store is made again blank at every start, and it is to be revisited for a persistent medium,
 * where a damaged store would then leave device management off until someone repairs it.
 */

#include "../src/configuration_close.h"
#include "../src/file_area_port.h"
#include "../src/framework_events.h"
#include "../src/management_port.h"
#include "../src/reset_erase.h"
#include "../src/reset_report.h"
#include "../src/root_clear.h"
#include "../src/storage_port.h"

#ifdef CONFIG_CRUX_FRAMEWORK_MANAGEMENT
#include "web_start.h"
#endif
#ifdef CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER
/* Configuration saving on the mounted volume (gap C22): a composition interface of Crux. */
#include <crux/configuration_zephyr.h>
#endif

#include <crux/access.h>
#include <crux/config_service.h>
#include <crux/configuration.h>
#include <crux/credential_store.h>
#include <crux/credential_store_zephyr.h>
#include <crux/logging.h>
#include <crux/management_status.h>
#include <crux/security_event.h>
#include <crux/status.h>
#include <crux/system.h>
#include <crux/time.h>

#include <errno.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <zephyr/fs/fs.h>

#define LOG_TAG "mgmt"
/* The log lines when the root of the file area cannot be bound, and when a factory reset cannot
 * empty it. */
#ifdef FILE_AREA_PORT_SFTP
#define FILE_AREA_NOT_BOUND "sftp root not bound: sftp is not available"
#define FILE_AREA_NOT_REMOVED "factory reset: the SFTP files could not be removed"
#else
#define FILE_AREA_NOT_BOUND "file area not bound: it is not available"
#define FILE_AREA_NOT_REMOVED "factory reset: the uploaded files could not be removed"
#endif
/* The roles that the copy into the Crux type holds. The product has two. */
#define ROLES_MAX 4u

/* One start of each part per program. Crux's init functions run once, so a start that began cannot
 * be retried. core_done is set when the core part succeeded, which the services part needs. */
static bool started;
static bool core_done;
static bool services_started;
/* True when Crux refused to make the settings store ready, once per boot: no save writes then. */
static bool saving_never_ready;
/* True once the configuration service has started, which a withdrawal needs, also when a later step
 * of the services part refused. Written on the start thread before any release can be seen; read on
 * the start, application and supervisor threads. */
static atomic_bool configuration_started;
/* The table that it started with, borrowed for the program's life. Written before
 * configuration_started is set, and read only after it was seen set. */
static const crux_config_service_entry_t *service_table;
static size_t service_table_count;

static crux_access_role_t access_roles[ROLES_MAX];
static crux_access_policy_t access_policy;

/* The framework's own security events (framework_events.h), declared to Crux with their names. Each
 * records a change, so Crux still admits it when its ring is nearly full. */
static const crux_security_event_project_id_t framework_events[] = {
    {FRAMEWORK_EVENT_FACTORY_RESET, "device.factory_reset", CRUX_SECURITY_EVENT_CHANGE},
    {FRAMEWORK_EVENT_SAFE_MODE, "device.safe_mode", CRUX_SECURITY_EVENT_CHANGE},
    {FRAMEWORK_EVENT_TIME_STEP, "device.time_step", CRUX_SECURITY_EVENT_CHANGE},
    {FRAMEWORK_EVENT_LOG_CHANGED, "log.setting_changed", CRUX_SECURITY_EVENT_CHANGE},
    {FRAMEWORK_EVENT_LOG_CLEARED, "log.files_cleared", CRUX_SECURITY_EVENT_CHANGE},
    {FRAMEWORK_EVENT_CRASH_CLEARED, "crash.files_cleared", CRUX_SECURITY_EVENT_CHANGE},
    {FRAMEWORK_EVENT_RESET_REPORTED, "device.reset_reported", CRUX_SECURITY_EVENT_CHANGE},
};

static void note(crux_log_level_t level, const char *text)
{
    (void)crux_log_write(level, LOG_TAG, text);
}

/* Say which step refused and refuse the start. Nothing serves. */
static management_port_status_t failed(const char *step)
{
    char text[CRUX_LOG_TEXT_MAX];

    (void)snprintf(text, sizeof text, "management start refused at %s", step);
    note(CRUX_LOG_ERROR, text);
    return MANAGEMENT_PORT_ERR_STEP_FAILED;
}

/* Tell the framework that a Crux service thread has just started (gap C8). */
static void thread_started(const management_port_config_t *config, management_port_thread_t thread)
{
    if (config->thread_started != NULL) {
        config->thread_started(thread);
    }
}

/* The product's three permission names are copies, because management_policy.h has no Crux
 * include. They must be the text that the services check, or a role would grant nothing or the
 * wrong thing, so the start compares them with the Crux macros. */
static bool permission_names_agree(void)
{
    return crux_framework_mgmt_permissions_match(CRUX_ACCESS_PERMISSION_MANAGE,
                                                 CRUX_MGMT_STATUS_PERMISSION_READ,
                                                 CRUX_CONFIG_SERVICE_PERMISSION_SAVE);
}

static bool management_role_count_fits(const management_policy_t *policy)
{
    return policy->role_count <= ROLES_MAX;
}

/* The most permissions of one role, those that the image adds included. */
#define ROLE_PERMISSIONS_MAX 16u

/* The whole list of each role that gains a permission. */
static const char *role_permissions[ROLES_MAX][ROLE_PERMISSIONS_MAX];

/* The permissions of the file area (file_area_port.h), by what a role may already do: a role that
 * manages accounts reads and writes, a role that reads the status reads, as in Crux's reference
 * composition (docs/native-management-services.md: the viewer reads, the guest does not see the
 * area). The framework adds them to these two kinds of role only. A role of the product's policy
 * that names file.read or file.write itself keeps them: the product grants them on purpose. */
static const management_grant_t file_grants[] = {
    {MANAGEMENT_PERMISSION_STATUS_READ, FILE_AREA_PORT_PERMISSION_READ},
    {MANAGEMENT_PERMISSION_ACCESS_MANAGE, FILE_AREA_PORT_PERMISSION_READ},
    {MANAGEMENT_PERMISSION_ACCESS_MANAGE, FILE_AREA_PORT_PERMISSION_WRITE},
};

#define FILE_GRANTS (sizeof file_grants / sizeof file_grants[0])

/* The permission to read the log files. A role that only reads the status does not get it: the
 * files hold whatever the image logs, over many starts. */
static const management_grant_t log_grants[] = {
    {MANAGEMENT_PERMISSION_ACCESS_MANAGE, FILE_AREA_PORT_PERMISSION_LOG_READ},
};

#define LOG_GRANTS (sizeof log_grants / sizeof log_grants[0])

/* Give one role every permission that the image adds: those of the two file areas and those of the
 * configuration. This is the one place that adds to a role, because a list always starts from the
 * policy's role, so a second place would drop what the first one added. A role whose list does not
 * fit keeps its own list, and the log says so; Access never sees a duplicate (access.c refuses
 * one). */
static void add_permissions(size_t index, const management_role_t *role,
                            const management_port_config_t *config)
{
    const char *added[FILE_GRANTS + LOG_GRANTS + MANAGEMENT_PORT_GRANTS_MAX];
    size_t added_count = 0u;
    size_t count = 0u;
    char text[CRUX_LOG_TEXT_MAX];

    if (config->file_area) {
        added_count = crux_framework_mgmt_grants_for(role, file_grants, FILE_GRANTS, added);
    }
    if (config->log_files > 0u) {
        added_count +=
            crux_framework_mgmt_grants_for(role, log_grants, LOG_GRANTS, &added[added_count]);
    }
    added_count += crux_framework_mgmt_grants_for(role, config->grants, config->grant_count,
                                                  &added[added_count]);
    if (added_count == 0u) {
        return;
    }
    if (!crux_framework_mgmt_role_with(role, added, added_count, role_permissions[index],
                                       ROLE_PERMISSIONS_MAX, &count)) {
        (void)snprintf(text, sizeof text, "role %s has too many permissions: none added",
                       role->name);
        note(CRUX_LOG_ERROR, text);
        return;
    }
    access_roles[index].permissions = role_permissions[index];
    access_roles[index].permission_count = count;
}

/* Copy the policy into the Crux type, member by member. The strings are the product's, borrowed
 * for the program's life, and the arrays are static for the same reason. Each role gains the
 * permissions that the image adds. */
static void copy_policy(const management_port_config_t *config)
{
    const management_policy_t *policy = config->policy;

    for (size_t index = 0; index < policy->role_count; index++) {
        const management_role_t *role = &policy->roles[index];

        access_roles[index] = (crux_access_role_t){
            .name = role->name,
            .permissions = role->permissions,
            .permission_count = role->permission_count,
        };
        add_permissions(index, role, config);
    }
    access_policy = (crux_access_policy_t){
        .roles = access_roles,
        .role_count = policy->role_count,
        .session_idle_limit_s = policy->session_idle_limit_s,
        .session_absolute_limit_s = policy->session_absolute_limit_s,
        /* NULL selects the reference rule of Crux Access. */
        .password_acceptable = NULL,
    };
}

/* The core part refused at a step of the medium or the roots. */
static management_port_status_t failed_storage(const char *step)
{
    (void)failed(step);
    return MANAGEMENT_PORT_ERR_STORAGE;
}

/* The calls of the erase (reset_erase.h). */
static bool remove_settings(bool temporary)
{
#ifdef CONFIG_SETTINGS_FILE
    const int result =
        fs_unlink(temporary ? CONFIG_SETTINGS_FILE_PATH ".cmp" : CONFIG_SETTINGS_FILE_PATH);

    return result == 0 || result == -ENOENT;
#else
    (void)temporary;
    return true;
#endif
}

static bool erase_store(bool whole)
{
    const crux_credential_result_t erase =
        whole ? crux_credential_erase() : crux_credential_erase_accounts();

    if (erase != CRUX_CREDENTIAL_OK) {
        char text[CRUX_LOG_TEXT_MAX];

        (void)snprintf(text, sizeof text, "factory reset: account erase failed result=%d",
                       (int)erase);
        note(CRUX_LOG_ERROR, text);
        return false;
    }
    return true;
}

/* The four directories, and the four that older images used for the same data, are emptied with the
 * file system's own calls in every image with Access, also when this image did not bind them (no
 * application, file area, file log or crash records): an earlier image on the same volume can have
 * left entries there, of any type. A directory that is
 * not on the volume is not created; one that cannot be read or emptied fails the reset before the
 * accounts are erased. At most ROOT_CLEAR_ENTRIES_MAX entries go from each directory
 * (root_clear.h). */
static const reset_erase_port_t reset_erase = {crux_framework_root_reset, remove_settings,
                                               erase_store};

management_port_status_t crux_framework_mgmt_port_reset_erase(bool whole_store)
{
    switch (crux_framework_reset_erase(&reset_erase, whole_store)) {
    case RESET_ERASE_DONE:
        note(CRUX_LOG_WARN,
             whole_store
                 ? "factory reset: application data and the whole credential store removed"
                 : "factory reset: application data removed, accounts erased, identity kept");
        return MANAGEMENT_PORT_OK;
    case RESET_ERASE_APPLICATION:
        note(CRUX_LOG_ERROR, "factory reset: the application data could not be removed");
        break;
    case RESET_ERASE_FILE_AREA:
        note(CRUX_LOG_ERROR, FILE_AREA_NOT_REMOVED);
        break;
    case RESET_ERASE_LOGS:
        note(CRUX_LOG_ERROR, "factory reset: the log files could not be removed");
        break;
    case RESET_ERASE_CRASHES:
        note(CRUX_LOG_ERROR, "factory reset: the crash records could not be removed");
        break;
    case RESET_ERASE_SETTINGS:
        note(CRUX_LOG_ERROR, "factory reset: the settings file could not be removed");
        break;
    default:
        return MANAGEMENT_PORT_ERR_STEP_FAILED;
    }
    return MANAGEMENT_PORT_ERR_STORAGE;
}

management_port_status_t crux_framework_mgmt_port_factory_reset(void)
{
    if (!core_done) {
        return MANAGEMENT_PORT_ERR_NOT_READY;
    }
    /* A console or HTTPS session is still open, and the network settings worker runs: from here on
     * no save of theirs writes, so the settings file stays removed. */
    if (atomic_load(&configuration_started) &&
        !crux_framework_configuration_close(service_table, service_table_count,
                                            !saving_never_ready)) {
        return MANAGEMENT_PORT_ERR_STEP_FAILED;
    }
    /* The framework has stopped SSH, the file log and the crash record store before this call
     * (framework.c, factory_reset()), so no SFTP session holds or writes a file. A console session
     * stays open: a product command that writes the file area meanwhile can leave a file there or
     * fail the reset. The storage worker may still list the data root; it only reads, each LittleFS
     * or FatFs call takes the file system's lock (Crux File requires CONFIG_FS_FATFS_REENTRANT),
     * and the directory itself stays, so the worst is one wrong fullness reading before the device
     * resets. */
    return crux_framework_mgmt_port_reset_erase(false);
}

management_port_status_t crux_framework_mgmt_port_withdraw(const void *parameters,
                                                           size_t parameter_count)
{
    const crux_config_service_entry_t *entries = parameters;
    management_port_status_t status = MANAGEMENT_PORT_OK;

    if (parameters == NULL) {
        return MANAGEMENT_PORT_ERR_INVALID_ARGUMENT;
    }
    if (!atomic_load(&configuration_started)) {
        return MANAGEMENT_PORT_ERR_NOT_READY;
    }
    /* Every entry is tried on each call; a withdrawn one answers OK again. The table is never
     * written or freed: the service keeps pointing at it. */
    for (size_t index = 0u; index < parameter_count; index++) {
        switch (crux_config_service_disable(crux_config_key(entries[index].parameter))) {
        case CRUX_CONFIG_SERVICE_OK:
        case CRUX_CONFIG_SERVICE_ERR_NOT_FOUND:
            break;
        case CRUX_CONFIG_SERVICE_ERR_BUSY:
        case CRUX_CONFIG_SERVICE_ERR_NOT_READY:
            if (status == MANAGEMENT_PORT_OK) {
                status = MANAGEMENT_PORT_ERR_NOT_READY;
            }
            break;
        default:
            status = MANAGEMENT_PORT_ERR_STEP_FAILED;
            break;
        }
    }
    return status;
}

bool crux_framework_mgmt_port_config_started(void)
{
    return atomic_load(&configuration_started);
}

management_port_status_t crux_framework_mgmt_port_start(const management_port_config_t *config)
{
    const management_port_status_t core = crux_framework_mgmt_port_core_start(config);

    return core != MANAGEMENT_PORT_OK ? core : crux_framework_mgmt_port_services_start(config);
}

management_port_status_t crux_framework_mgmt_port_core_start(const management_port_config_t *config)
{
    if (started) {
        return MANAGEMENT_PORT_ERR_ALREADY_STARTED;
    }
    if (config == NULL || !crux_framework_mgmt_policy_valid(config->policy) ||
        !management_role_count_fits(config->policy) ||
        config->grant_count > MANAGEMENT_PORT_GRANTS_MAX ||
        !crux_framework_mgmt_version_valid(config->platform_version) ||
        !crux_framework_mgmt_version_valid(config->project_version)) {
        return MANAGEMENT_PORT_ERR_INVALID_ARGUMENT;
    }
    if (!permission_names_agree()) {
        return failed("permission names");
    }
#ifdef CONFIG_CRUX_FRAMEWORK_MANAGEMENT
    if (!crux_framework_web_check()) {
        return failed("bind address");
    }
#endif
    /* From here on a step has begun, and Crux's init functions cannot be repeated. */
    started = true;

    /* 1. Events first, so that everything after can emit. Then the clock, the medium and the two
     * roots of the store. */
    if (crux_security_event_init(framework_events,
                                 sizeof framework_events / sizeof framework_events[0]) != CRUX_OK) {
        return failed("security events");
    }
    if (crux_realtime_init() != CRUX_OK) {
        return failed("time");
    }
    const storage_port_status_t mounted = crux_framework_reset_mount(STORAGE_PORT_IMAGE_POLICY);

    if (mounted != STORAGE_PORT_OK) {
        if (STORAGE_PORT_IMAGE_POLICY == STORAGE_PORT_KEEP_VOLUME &&
            mounted == STORAGE_PORT_ERR_MOUNT) {
            /* The restart comes first: after a read error the data may still be good, and
             * preparing the device deletes it. */
            char text[CRUX_LOG_TEXT_MAX];

            (void)snprintf(text, sizeof text,
                           "storage volume not mounted (error %d), not formatted: restart first, "
                           "prepare only if it stays",
                           crux_framework_storage_port_last_error());
            note(CRUX_LOG_ERROR, text);
        }
        return failed_storage("medium");
    }
    if (crux_framework_storage_port_store_bind() != STORAGE_PORT_OK) {
        return failed_storage("store roots");
    }
    if (config->bind_app_root &&
        crux_framework_storage_port_app_bind(config->app_root_max_bytes) != STORAGE_PORT_OK) {
        return failed_storage("application data root");
    }
    /* The root of the file area. A failure here turns only the area off: the File service starts
     * later and marks the area not ready, and SSH still starts. */
    if (config->file_area && crux_framework_storage_port_files_bind() != STORAGE_PORT_OK) {
        note(CRUX_LOG_ERROR, FILE_AREA_NOT_BOUND);
    }
    /* The same for the root of the log files: the file log then stays off and says so. */
    if (config->log_files > 0u &&
        crux_framework_storage_port_logs_bind(config->log_files, config->log_file_bytes) !=
            STORAGE_PORT_OK) {
        note(CRUX_LOG_ERROR, "file log root not bound: no log is written to files");
    }
    /* And for that of the crash records: a record then stays in RAM. */
    if (config->crash_files > 0u &&
        crux_framework_storage_port_crashes_bind(config->crash_files, config->crash_file_bytes,
                                                 config->crash_text_bytes) != STORAGE_PORT_OK) {
        note(CRUX_LOG_ERROR, "crash record root not bound: no crash record is stored");
    }

    /* 2. The credential store. The reset by the input comes right after it, because the accounts go
     * through the store, and before saving, Access and everything else that reads the volume. */
    const crux_credential_result_t store =
        crux_credential_start(STORAGE_PORT_STORE_ROOT_A, STORAGE_PORT_STORE_ROOT_B);
    const bool store_usable = store == CRUX_CREDENTIAL_OK;

    if (config->store_started != NULL && !config->store_started(store_usable)) {
        return failed("factory reset");
    }
#ifdef CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER
    /* With a Settings File selection, configuration saving, once the volume is mounted and its
     * roots are bound, before the application's init loads a parameter and before the
     * configuration service starts (Crux <crux/configuration_zephyr.h>). A failure leaves only
     * saving off: loads and saves then answer CRUX_CONFIG_ERR_NOT_READY, and the rest starts. */
    const crux_config_result_t saving = crux_config_zephyr_init();

    saving_never_ready = saving != CRUX_CONFIG_OK;
    if (saving_never_ready) {
        char text[CRUX_LOG_TEXT_MAX];

        (void)snprintf(text, sizeof text, "configuration saving not ready result=%d", (int)saving);
        note(CRUX_LOG_ERROR, text);
    }
#endif

    /* Access with the product's roles. A store that is unusable ends here: nothing after it could
     * keep a key or an account. */
    if (!store_usable) {
        return failed("credential store");
    }
    copy_policy(config);
    if (crux_access_init(&access_policy) != CRUX_ACCESS_OK) {
        return failed("access");
    }
    core_done = true;

#ifdef CONFIG_CRUX_FRAMEWORK_MANAGEMENT
    /* 3. With web management, the TLS certificate module, right after the credential store and
     * Access (startup step 4, specification sections 4.1 and 5.5). A refusal turns only web
     * management off: the core part stays started, Access serves the command line, and the
     * serial console is the operator's path to recover the certificate. With
     * require_existing_identity, a refused missing identity, or a start that could not establish
     * whether the identity is stored, also puts the boot into safe mode, which the caller decides
     * (crux_framework_mgmt_port_presence_known()). */
    crux_framework_web_certificate_start(config->require_existing_identity);
#endif
    return MANAGEMENT_PORT_OK;
}

management_port_status_t
crux_framework_mgmt_port_services_start(const management_port_config_t *config)
{
    crux_reset_cause_t cause = {0};

    if (config == NULL) {
        return MANAGEMENT_PORT_ERR_INVALID_ARGUMENT;
    }
    if (services_started) {
        return MANAGEMENT_PORT_ERR_ALREADY_STARTED;
    }
    if (!core_done) {
        return MANAGEMENT_PORT_ERR_NOT_READY;
    }
    services_started = true;

    /* 4. The configuration service with the configuration's parameter table (the application's,
     * registered in its init, or none), the status service with the reset cause and the
     * configuration's items, and the event thread, then the configuration's hook. The cause is the
     * copy that the boot diagnostic owner gives (gap C2), or, without one, a read here that never
     * clears the flags. It is set before the initialiser that holds it, because the members of an
     * initialiser are not evaluated in a fixed order. */
    service_table = config->parameters;
    service_table_count = service_table != NULL ? config->parameter_count : 0u;
    if (crux_config_service_start(service_table, service_table_count) != CRUX_CONFIG_SERVICE_OK) {
        return failed("configuration service");
    }
    atomic_store(&configuration_started, true);
    crux_status_t cause_status = (crux_status_t)config->reset_cause_status;

    if (config->reset_cause_given) {
        cause.supported = config->reset_cause_supported;
        cause.causes = config->reset_cause_causes;
    } else {
        cause_status = crux_system_reset_cause_get(&cause);
    }
    const crux_mgmt_status_config_t status = {
        .platform_version = config->platform_version,
        .project_version = config->project_version,
        .boot_reset_cause_status = cause_status,
        .boot_reset_cause = cause,
        .project_items = (const crux_mgmt_status_item_t *)config->status_items,
        .project_item_count = config->status_items != NULL ? config->status_item_count : 0u,
    };
    if (crux_mgmt_status_start(&status) != CRUX_OK) {
        return failed("status");
    }
    if (crux_security_event_start() != CRUX_OK) {
        return failed("security event thread");
    }
    thread_started(config, MANAGEMENT_PORT_THREAD_EVENT_DRAIN);
    if (config->after_events != NULL && config->after_events() != 0) {
        return failed("services of the configuration");
    }

#ifdef CONFIG_CRUX_FRAMEWORK_MANAGEMENT
    /* 5 to 7. With web management: the TLS material, sessions, web management and the listener. */
    return crux_framework_web_start(config);
#else
    note(CRUX_LOG_INFO, "device services started without web management");
    return MANAGEMENT_PORT_OK;
#endif
}
