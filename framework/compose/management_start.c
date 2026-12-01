/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The composition zone of management: the one place that starts Crux's HTTPS management. It
 * implements the port that framework/src declares (management_port.h) in the order that the port
 * documents, with the public headers of the Crux services, the two composition interfaces the zone
 * may name (<crux/file_zephyr.h> through the storage port, and <crux/web_zephyr.h>) and one Zephyr
 * header on the zone's allow-list, <zephyr/net/tls_credentials.h>, because Crux takes no part in
 * registering the TLS material: Zephyr's own credential store carries it to the listener.
 *
 * The roles, the session limits and the three permission names are the product's policy
 * (management_policy.h, plain C). This file copies the policy into the Crux type member by member
 * and refuses to start when the product's copy of a permission name is not the Crux text. The
 * password rule is left to Crux's reference rule. No account is made here: in the base image the
 * first account is made from the serial console (cli_start.c), which starts after this sequence.
 *
 * The route sources, the packaged page and the route table are not here. They belong to the target
 * `app` and are named by framework/management/management.cmake.
 *
 * Status: built in CI for the board and run on native_sim; never run on a board. The order below
 * is the one of management_port.h, which was read in Crux's guide, module fixture and web start
 * header at the pinned revision.
 *
 * A credential store that Crux reports as unusable (CRUX_CREDENTIAL_ERR_UNUSABLE) ends the start,
 * because nothing after it could keep a key or an account. That is fine on a RAM disk, where the
 * store is made again blank at every start, and it is to be revisited for a persistent medium,
 * where a damaged store would then leave management off until someone repairs it.
 */

#include "../src/framework_events.h"
#include "../src/management_port.h"
#include "../src/storage_port.h"

#include <crux/access.h>
#include <crux/config_service.h>
#include <crux/credential_store.h>
#include <crux/credential_store_zephyr.h>
#include <crux/file.h>
#include <crux/logging.h>
#include <crux/management_status.h>
#include <crux/security_event.h>
#include <crux/status.h>
#include <crux/system.h>
#include <crux/time.h>
#include <crux/tls_certificate_start.h>
#include <crux/web.h>
#include <crux/web_management.h>
#include <crux/web_session.h>
#include <crux/web_zephyr.h>

#include <errno.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/fs/fs.h>
#include <zephyr/net/tls_credentials.h>

/* A text that is no address would make Zephyr's server listen on every address, so the build asks
 * for one, and the start checks that it is a dotted IPv4 text. */
_Static_assert(sizeof(CONFIG_CRUX_WEB_BIND_ADDRESS) > 1u,
               "management listens on one address: set CONFIG_CRUX_WEB_BIND_ADDRESS");

#define LOG_TAG "mgmt"
/* The roles that the copy into the Crux type holds. The product has two. */
#define ROLES_MAX 4u
/* Declared time limit of one handler, counted by the web core when it is exceeded. */
#define HANDLER_LIMIT_MS 100u
/* The names in the certificate, besides the address. */
#define CERTIFICATE_COMMON_NAME "crux-controller"
#define CERTIFICATE_DNS_NAME "crux-controller"

/* One start of each part per program. Crux's init functions run once, so a start that began cannot
 * be retried. core_done is set when the core part succeeded, which the services part needs. */
static bool started;
static bool core_done;
static bool services_started;

static crux_access_role_t access_roles[ROLES_MAX];
static crux_access_policy_t access_policy;

/* The result of the TLS certificate start in the core part (startup step 4), which the services
 * part reads in step 10 and the status service reads on its own threads afterwards. It is written
 * once, on the start thread, before the status service starts; the atomic makes the later reads on
 * other threads see that one write. */
typedef enum {
    CERTIFICATE_NOT_STARTED = 0,
    CERTIFICATE_STORED,
    CERTIFICATE_MADE_AT_BOOT,
    CERTIFICATE_REFUSED,
} certificate_state_t;

static atomic_int certificate_state = CERTIFICATE_NOT_STARTED;

/* The framework's own security events (framework_events.h), declared to Crux with their names. Each
 * records a change, so Crux still admits it when its ring is nearly full. */
static const crux_security_event_project_id_t framework_events[] = {
    {FRAMEWORK_EVENT_FACTORY_RESET, "device.factory_reset", CRUX_SECURITY_EVENT_CHANGE},
    {FRAMEWORK_EVENT_SAFE_MODE, "device.safe_mode", CRUX_SECURITY_EVENT_CHANGE},
    {FRAMEWORK_EVENT_TIME_STEP, "device.time_step", CRUX_SECURITY_EVENT_CHANGE},
};

static const char *const certificate_dns_names[] = {CERTIFICATE_DNS_NAME};
static uint8_t certificate_ipv4[1][4];
static crux_tls_certificate_options_t certificate_options;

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

/* Copy the policy into the Crux type, member by member. The strings are the product's, borrowed
 * for the program's life, and the arrays are static for the same reason. */
static void copy_policy(const management_policy_t *policy)
{
    for (size_t index = 0; index < policy->role_count; index++) {
        access_roles[index] = (crux_access_role_t){
            .name = policy->roles[index].name,
            .permissions = policy->roles[index].permissions,
            .permission_count = policy->roles[index].permission_count,
        };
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

/* The generated certificate to Zephyr's TLS credentials, before the listener. The material is the
 * program's to keep: its bytes stay valid until the program ends, it is not copied, released or
 * logged, and it goes to Zephyr by pointer. A listener with no certificate under the tag does not
 * listen and does not say so, so both registrations are checked. */
static int tls_credentials_register(void)
{
    static crux_tls_certificate_material_t material;

    if (crux_tls_certificate_material_take(&material) != CRUX_TLS_CERTIFICATE_OK) {
        return -1;
    }
    int result = tls_credential_add(CONFIG_CRUX_WEB_TLS_SEC_TAG, TLS_CREDENTIAL_PUBLIC_CERTIFICATE,
                                    material.certificate, material.certificate_length);
    if (result == 0) {
        result = tls_credential_add(CONFIG_CRUX_WEB_TLS_SEC_TAG, TLS_CREDENTIAL_PRIVATE_KEY,
                                    material.private_key, material.private_key_length);
    }
    return result;
}

/* The certificate names the one address that the listener binds, and a DNS name. The options are
 * borrowed by Crux for the program's life, so they are static. The clock is not trusted before
 * time synchronisation, so the module's default start of validity applies, and the validity is
 * the module's default too. */
static void set_certificate_options(const uint8_t octets[4])
{
    memcpy(certificate_ipv4[0], octets, 4u);
    certificate_options = (crux_tls_certificate_options_t){
        .names =
            {
                .common_name = CERTIFICATE_COMMON_NAME,
                .dns_names = certificate_dns_names,
                .dns_count = sizeof certificate_dns_names / sizeof certificate_dns_names[0],
                .ipv4 = (const uint8_t(*)[4])certificate_ipv4,
                .ipv4_count = 1u,
            },
        .not_before_s = CRUX_TLS_CERTIFICATE_DEFAULT_NOT_BEFORE_S,
        .validity_days = 0u,
    };
}

/* The core part refused at a step of the medium or the roots. */
static management_port_status_t failed_storage(const char *step)
{
    (void)failed(step);
    return MANAGEMENT_PORT_ERR_STORAGE;
}

/* The most files that one factory reset removes from the application data root; a bound that keeps
 * the loop finite if a removal keeps failing silently. */
#define FACTORY_RESET_FILES_MAX 1024u

/* Remove every file of the application data root. Crux File lists only regular files, and offers no
 * directory call, so the root is flat. The listing is closed before each removal. */
static bool remove_app_files(void)
{
    /* crux_file_dir_read() needs at least 64 bytes for a name. */
    char name[64];
    crux_file_info_t info;

    for (size_t count = 0u; count < FACTORY_RESET_FILES_MAX; count++) {
        crux_file_dir_t *dir = NULL;
        bool end = false;
        crux_file_result_t result = crux_file_dir_open(STORAGE_PORT_APP_ROOT, &dir);

        if (result == CRUX_FILE_ERR_NOT_READY || result == CRUX_FILE_ERR_INVALID_ARGUMENT) {
            return true; /* no data root in this image */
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
        if (crux_file_remove_at(STORAGE_PORT_APP_ROOT, name) != CRUX_FILE_OK) {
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
    if (!remove_app_files()) {
        note(CRUX_LOG_ERROR, "factory reset: the application data could not be removed");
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

management_port_status_t crux_framework_mgmt_port_start(const management_port_config_t *config)
{
    const management_port_status_t core = crux_framework_mgmt_port_core_start(config);

    return core != MANAGEMENT_PORT_OK ? core : crux_framework_mgmt_port_services_start(config);
}

management_port_status_t crux_framework_mgmt_port_core_start(const management_port_config_t *config)
{
    uint8_t octets[4];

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
    if (!crux_framework_mgmt_address_parse(CONFIG_CRUX_WEB_BIND_ADDRESS, octets)) {
        return failed("bind address");
    }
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

    /* 2. The credential store, then Access with the product's roles. A store that is unusable
     * ends here: nothing after it could keep a key or an account. */
    if (crux_credential_start(STORAGE_PORT_STORE_ROOT_A, STORAGE_PORT_STORE_ROOT_B) !=
        CRUX_CREDENTIAL_OK) {
        return failed("credential store");
    }
    copy_policy(config->policy);
    if (crux_access_init(&access_policy) != CRUX_ACCESS_OK) {
        return failed("access");
    }
    core_done = true;

    /* 3. The TLS certificate module, right after the credential store and Access (startup step 4,
     * specification sections 4.1 and 5.5). The device key is made inside this call, from the
     * hardware random source, when the store holds none, so the deadline of this step covers a
     * key generation until Crux's setting that requires an existing identity is used (C9). A
     * refusal, such as a stored certificate of another key, turns only web management off: the
     * core part stays started, Access serves the command line, and the serial console is the
     * operator's path to recover the certificate. */
    crux_tls_certificate_start_t how = CRUX_TLS_CERTIFICATE_STARTED;
    char text[CRUX_LOG_TEXT_MAX];

    set_certificate_options(octets);
    const crux_tls_certificate_result_t certificate =
        crux_tls_certificate_start(&certificate_options, &how);
    if (certificate != CRUX_TLS_CERTIFICATE_OK) {
        atomic_store(&certificate_state, CERTIFICATE_REFUSED);
        (void)snprintf(text, sizeof text,
                       "tls certificate start refused result=%d: web management stays off",
                       (int)certificate);
        note(CRUX_LOG_ERROR, text);
    } else {
        atomic_store(&certificate_state, how == CRUX_TLS_CERTIFICATE_GENERATED
                                             ? CERTIFICATE_MADE_AT_BOOT
                                             : CERTIFICATE_STORED);
    }
    return MANAGEMENT_PORT_OK;
}

void crux_framework_mgmt_port_certificate(char *text, size_t size)
{
    static const char *const names[] = {"not started", "stored", "made at boot", "refused"};
    const int state = atomic_load(&certificate_state);

    if (text != NULL && size > 0u) {
        (void)snprintf(text, size, "%s",
                       state >= 0 && (size_t)state < sizeof names / sizeof names[0] ? names[state]
                                                                                    : "unknown");
    }
}

management_port_status_t
crux_framework_mgmt_port_services_start(const management_port_config_t *config)
{
    crux_reset_cause_t cause = {0};
    char fingerprint[CRUX_TLS_CERTIFICATE_FINGERPRINT_TEXT_SIZE];
    char text[CRUX_LOG_TEXT_MAX];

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

    /* 3. The configuration service with the configuration's parameter table (the application's,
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

    /* 4. Web management needs the certificate that the core part started (startup step 4). After
     * a refusal it stays off, and the services above stay started (startup step 10). */
    const int certificate = atomic_load(&certificate_state);

    if (certificate != CERTIFICATE_STORED && certificate != CERTIFICATE_MADE_AT_BOOT) {
        return MANAGEMENT_PORT_ERR_TLS_CERTIFICATE;
    }

    /* 5. The material to Zephyr's credentials, before the listener, and the fingerprint to the log
     * so that a person can compare it with what the client shows (trust on first use). */
    if (tls_credentials_register() != 0) {
        return failed("tls credentials");
    }
    if (crux_tls_certificate_fingerprint(fingerprint) != CRUX_TLS_CERTIFICATE_OK) {
        return failed("certificate fingerprint");
    }
    (void)snprintf(text, sizeof text, "certificate sha256=%s source=%s", fingerprint,
                   certificate == CERTIFICATE_MADE_AT_BOOT ? "generated" : "stored");
    note(CRUX_LOG_INFO, text);

    /* 6. Sessions and management, each with its worker. HTTPS only, and the one accepted Origin is
     * the request's own host, because no list is given. */
    static const crux_web_session_config_t sessions = {"https", NULL, 0u};
    if (crux_web_session_init(&sessions) != CRUX_WEB_OK ||
        crux_web_session_start_worker() != CRUX_WEB_OK) {
        return failed("web session");
    }
    thread_started(config, MANAGEMENT_PORT_THREAD_WEB_SESSION);
    if (crux_web_management_init() != CRUX_WEB_OK ||
        crux_web_management_start_worker() != CRUX_WEB_OK) {
        return failed("web management");
    }
    thread_started(config, MANAGEMENT_PORT_THREAD_WEB_MANAGEMENT);

    /* 7. The listener. It opens on Zephyr's own thread, so a success here is not a connection. */
    static const crux_web_config_t web = {
        .authenticate = crux_web_session_authenticate,
        .authenticate_context = NULL,
        .request_deadline_ms = CONFIG_CRUX_WEB_REQUEST_DEADLINE_MS,
        .handler_limit_ms = HANDLER_LIMIT_MS,
    };
    if (crux_web_start(&web) != CRUX_WEB_OK) {
        return failed("https listener");
    }
    (void)snprintf(text, sizeof text, "https management started on %s port %d",
                   CONFIG_CRUX_WEB_BIND_ADDRESS, CONFIG_CRUX_WEB_PORT);
    note(CRUX_LOG_INFO, text);
    return MANAGEMENT_PORT_OK;
}
