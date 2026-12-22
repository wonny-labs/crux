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

#include "../src/framework_events.h"
#include "../src/management_port.h"
#include "../src/ssh_port.h"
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
#include <crux/file.h>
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
/* The roles that the copy into the Crux type holds. The product has two. */
#define ROLES_MAX 4u

/* One start of each part per program. Crux's init functions run once, so a start that began cannot
 * be retried. core_done is set when the core part succeeded, which the services part needs. */
static bool started;
static bool core_done;
static bool services_started;
/* True when the image serves SFTP (management_port.h, sftp_area); set by the core part. */
static bool sftp_area;
/* True once the configuration service has started, which a withdrawal needs, also when a later step
 * of the services part refused. Written on the start thread before any release can be seen; read on
 * the start, application and supervisor threads. */
static atomic_bool configuration_started;

static crux_access_role_t access_roles[ROLES_MAX];
static crux_access_policy_t access_policy;

/* The framework's own security events (framework_events.h), declared to Crux with their names. Each
 * records a change, so Crux still admits it when its ring is nearly full. */
static const crux_security_event_project_id_t framework_events[] = {
    {FRAMEWORK_EVENT_FACTORY_RESET, "device.factory_reset", CRUX_SECURITY_EVENT_CHANGE},
    {FRAMEWORK_EVENT_SAFE_MODE, "device.safe_mode", CRUX_SECURITY_EVENT_CHANGE},
    {FRAMEWORK_EVENT_TIME_STEP, "device.time_step", CRUX_SECURITY_EVENT_CHANGE},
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

/* The most permissions of one role in an image with SFTP, the file permissions included. */
#define SFTP_ROLE_PERMISSIONS_MAX 16u

/* With SFTP, each role's permissions followed by the file permissions it gains. */
static const char *sftp_role_permissions[ROLES_MAX][SFTP_ROLE_PERMISSIONS_MAX];

/* The file permissions of the SFTP area (ssh_port.h): a role that manages accounts (the
 * administrator) reads and writes, and every other role (the read-only role) reads. Returns the
 * role's new count, or 0 when the role's list does not fit. */
static size_t add_file_permissions(size_t index, const management_role_t *role)
{
    const bool manages = crux_framework_mgmt_role_manages(role);
    const size_t added = manages ? 2u : 1u;
    const char **list = sftp_role_permissions[index];

    if (role->permission_count + added > SFTP_ROLE_PERMISSIONS_MAX) {
        return 0u;
    }
    for (size_t at = 0; at < role->permission_count; at++) {
        list[at] = role->permissions[at];
    }
    list[role->permission_count] = SSH_PORT_PERMISSION_FILE_READ;
    if (manages) {
        list[role->permission_count + 1u] = SSH_PORT_PERMISSION_FILE_WRITE;
    }
    return role->permission_count + added;
}

/* Copy the policy into the Crux type, member by member. The strings are the product's, borrowed
 * for the program's life, and the arrays are static for the same reason. With SFTP the roles gain
 * the file permissions; false when a role's list does not fit. */
static bool copy_policy(const management_policy_t *policy, bool sftp_area)
{
    for (size_t index = 0; index < policy->role_count; index++) {
        const management_role_t *role = &policy->roles[index];

        access_roles[index] = (crux_access_role_t){
            .name = role->name,
            .permissions = role->permissions,
            .permission_count = role->permission_count,
        };
        if (sftp_area) {
            const size_t count = add_file_permissions(index, role);

            if (count == 0u) {
                return false;
            }
            access_roles[index].permissions = sftp_role_permissions[index];
            access_roles[index].permission_count = count;
        }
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

/* The most files that one factory reset removes from one root; a bound that keeps the loop finite if
 * a removal keeps failing silently. */
#define FACTORY_RESET_FILES_MAX 1024u

/* Remove every file of a root: the application data root, or the SFTP area's. Crux File lists only
 * regular files, and offers no directory call, so the root is flat. The listing is closed before
 * each removal. A root that this image never bound counts as empty. */
static bool remove_root_files(crux_file_root_t root)
{
    /* crux_file_dir_read() needs at least 64 bytes for a name. */
    char name[64];
    crux_file_info_t info;

    for (size_t count = 0u; count < FACTORY_RESET_FILES_MAX; count++) {
        crux_file_dir_t *dir = NULL;
        bool end = false;
        crux_file_result_t result = crux_file_dir_open(root, &dir);

        if (result == CRUX_FILE_ERR_NOT_READY || result == CRUX_FILE_ERR_INVALID_ARGUMENT) {
            return true; /* the root is not bound in this image */
        }
        if (result != CRUX_FILE_OK) {
            return false;
        }
        result = crux_file_dir_read(dir, name, sizeof name, &info, &end);
        (void)crux_file_dir_close(&dir);
        if (result != CRUX_FILE_OK) {
            return false;
        }
        if (end) {
            return true;
        }
        if (crux_file_remove_at(root, name) != CRUX_FILE_OK) {
            return false;
        }
    }
    return false;
}

#ifdef CONFIG_SETTINGS_FILE
/* A settings file that is gone afterwards: removed, or never there. */
static bool unlinked(const char *path)
{
    const int result = fs_unlink(path);

    return result == 0 || result == -ENOENT;
}
#endif

management_port_status_t crux_framework_mgmt_port_factory_reset(void)
{
    if (!core_done) {
        return MANAGEMENT_PORT_ERR_NOT_READY;
    }
    if (!remove_root_files(STORAGE_PORT_APP_ROOT)) {
        note(CRUX_LOG_ERROR, "factory reset: the application data could not be removed");
        return MANAGEMENT_PORT_ERR_STORAGE;
    }
    /* The files that operators transferred by SFTP go with the application data. */
    if (sftp_area && !remove_root_files(STORAGE_PORT_FILES_ROOT)) {
        note(CRUX_LOG_ERROR, "factory reset: the SFTP files could not be removed");
        return MANAGEMENT_PORT_ERR_STORAGE;
    }
#ifdef CONFIG_SETTINGS_FILE
    /* The temporary first: a reset in between leaves the settings file, never a temporary alone
     * (Crux docs/framework/management-in-a-product.md, "Factory reset"). */
    if (!unlinked(CONFIG_SETTINGS_FILE_PATH ".cmp") || !unlinked(CONFIG_SETTINGS_FILE_PATH)) {
        note(CRUX_LOG_ERROR, "factory reset: the settings file could not be removed");
        return MANAGEMENT_PORT_ERR_STORAGE;
    }
#endif
    const crux_credential_result_t erase = crux_credential_erase_accounts();

    if (erase != CRUX_CREDENTIAL_OK) {
        char text[CRUX_LOG_TEXT_MAX];

        (void)snprintf(text, sizeof text, "factory reset: account erase failed result=%d",
                       (int)erase);
        note(CRUX_LOG_ERROR, text);
        return MANAGEMENT_PORT_ERR_STEP_FAILED;
    }
    note(CRUX_LOG_WARN, "factory reset: application data removed, accounts erased, identity kept");
    return MANAGEMENT_PORT_OK;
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
    if (crux_framework_storage_port_mount(STORAGE_PORT_FORMAT_ON_FAILED_MOUNT) != STORAGE_PORT_OK) {
        return failed_storage("medium");
    }
    if (crux_framework_storage_port_store_bind() != STORAGE_PORT_OK) {
        return failed_storage("store roots");
    }
    if (config->bind_app_root &&
        crux_framework_storage_port_app_bind(config->app_root_max_bytes) != STORAGE_PORT_OK) {
        return failed_storage("application data root");
    }
    /* The root of the SFTP area, which the SSH step gives to the File service. A failure here turns
     * only SFTP off: the File service then refuses the unbound root, and the SSH step fails. */
    sftp_area = config->sftp_area;
    if (sftp_area && crux_framework_storage_port_files_bind() != STORAGE_PORT_OK) {
        note(CRUX_LOG_ERROR, "sftp root not bound: ssh will not start");
    }
#ifdef CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER
    /* With a Settings File selection, configuration saving, once the volume is mounted and its
     * roots are bound, before the application's init loads a parameter and before the
     * configuration service starts (Crux <crux/configuration_zephyr.h>). A failure leaves only
     * saving off: loads and saves then answer CRUX_CONFIG_ERR_NOT_READY, and the rest starts. */
    const crux_config_result_t saving = crux_config_zephyr_init();

    if (saving != CRUX_CONFIG_OK) {
        char text[CRUX_LOG_TEXT_MAX];

        (void)snprintf(text, sizeof text, "configuration saving not ready result=%d", (int)saving);
        note(CRUX_LOG_ERROR, text);
    }
#endif

    /* 2. The credential store, then Access with the product's roles. A store that is unusable
     * ends here: nothing after it could keep a key or an account. */
    if (crux_credential_start(STORAGE_PORT_STORE_ROOT_A, STORAGE_PORT_STORE_ROOT_B) !=
        CRUX_CREDENTIAL_OK) {
        return failed("credential store");
    }
    if (!copy_policy(config->policy, sftp_area)) {
        return failed("sftp permissions");
    }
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
    if (crux_config_service_start((const crux_config_service_entry_t *)config->parameters,
                                  config->parameters != NULL ? config->parameter_count : 0u) !=
        CRUX_CONFIG_SERVICE_OK) {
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
