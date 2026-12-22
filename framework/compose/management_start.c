/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The composition zone of web management: the web part of the management start (web_start.h),
 * which access_start.c calls when the image has web management (CONFIG_CRUX_FRAMEWORK_MANAGEMENT).
 * It starts the TLS certificate right after Access, then registers the TLS material and starts
 * sessions, web management and the HTTPS listener, in the order of management_port.h. It names the
 * public headers of the Crux services, one composition interface the zone may name
 * (<crux/web_zephyr.h>) and one Zephyr header on the zone's allow-list,
 * <zephyr/net/tls_credentials.h>, because Crux takes no part in registering the TLS material:
 * Zephyr's own credential store carries it to the listener.
 *
 * The route sources, the packaged page and the route table are not here. They belong to the target
 * `app` and are named by framework/management/management.cmake.
 *
 * Status: built in CI for the board and run on native_sim; never run on a board. The order below
 * is the one of management_port.h, which was read in Crux's guide, module fixture and web start
 * header at the pinned revision.
 */

#include "web_start.h"

#include <crux/logging.h>
#include <crux/tls_certificate_start.h>
#include <crux/web.h>
#include <crux/web_management.h>
#include <crux/web_session.h>
#include <crux/web_zephyr.h>

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/net/tls_credentials.h>

/* A text that is no address would make Zephyr's server listen on every address, so the build asks
 * for one, and the start checks that it is a dotted IPv4 text. */
_Static_assert(sizeof(CONFIG_CRUX_WEB_BIND_ADDRESS) > 1u,
               "management listens on one address: set CONFIG_CRUX_WEB_BIND_ADDRESS");

#define LOG_TAG "mgmt"
/* Declared time limit of one handler, counted by the web core when it is exceeded. */
#define HANDLER_LIMIT_MS 100u
/* The names in the certificate, besides the address. */
#define CERTIFICATE_COMMON_NAME "crux"
#define CERTIFICATE_DNS_NAME "crux"

/* The result of the TLS certificate start (startup step 4), which the web start reads in step 10
 * and the status service reads on its own threads afterwards. It is written once, on the start
 * thread, before the status service starts; the atomic makes the later reads on other threads see
 * that one write. */
typedef enum {
    CERTIFICATE_NOT_STARTED = 0,
    CERTIFICATE_STORED,
    CERTIFICATE_MADE_AT_BOOT,
    CERTIFICATE_REFUSED,
    CERTIFICATE_IDENTITY_MISSING,
    /* Refused before the start established whether the key and the certificate are stored, such
     * as on a store read error or a lock that could not be made. The status service shows
     * "refused". */
    CERTIFICATE_UNREAD,
} certificate_state_t;

static atomic_int certificate_state = CERTIFICATE_NOT_STARTED;

/* The state of a refused TLS certificate start. With require_existing_identity, Crux returns
 * ERR_INVALID, ERR_MALFORMED and ERR_KEY_MISMATCH only after it found both records: from the stored
 * key or certificate record, or the certificate's parse and its key comparison (Crux
 * components/tls_certificate/src/tls_certificate.c, crux_tls_certificate_start()). Every other
 * result can come from a start that did not find both records: ERR_STORE and ERR_NOT_READY from a
 * store read or a lock, ERR_CRYPTO also from a key generation, ERR_TOO_LARGE only from building a
 * certificate. It leaves the identity's presence unknown, and the framework fails closed on it. */
static certificate_state_t refused_state(crux_tls_certificate_result_t result)
{
    switch (result) {
    case CRUX_TLS_CERTIFICATE_ERR_NO_IDENTITY:
        return CERTIFICATE_IDENTITY_MISSING;
    case CRUX_TLS_CERTIFICATE_ERR_INVALID:
    case CRUX_TLS_CERTIFICATE_ERR_MALFORMED:
    case CRUX_TLS_CERTIFICATE_ERR_KEY_MISMATCH:
        return CERTIFICATE_REFUSED;
    default:
        return CERTIFICATE_UNREAD;
    }
}

/* The bind address, parsed by the check before any step and named in the certificate. */
static uint8_t bind_octets[4];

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

/* The certificate names the listen address of the build, and a DNS name. After network settings
 * moved the device to another address the name does not match, and a client says so; the
 * certificate is made once and keeps its fingerprint. The options are
 * borrowed by Crux for the program's life, so they are static. The clock is not trusted before
 * time synchronisation, so the module's default start of validity applies, and the validity is
 * the module's default too. */
static void set_certificate_options(const uint8_t octets[4], bool require_existing_identity)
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
        .require_existing_identity = require_existing_identity,
    };
}

bool crux_framework_web_check(void)
{
    return crux_framework_mgmt_address_parse(CONFIG_CRUX_WEB_BIND_ADDRESS, bind_octets);
}

void crux_framework_web_certificate_start(bool require_existing_identity)
{
    /* The device key is made inside this call, from the hardware random source, when the store
     * holds none, so the deadline of the storage step covers a key generation unless the image
     * requires an existing identity (C9). A refusal, such as a stored certificate of another key,
     * turns only web management off. With require_existing_identity, Crux refuses a missing key or
     * certificate with CRUX_TLS_CERTIFICATE_ERR_NO_IDENTITY and writes nothing; the framework then
     * enters safe mode, as it does when the start could not establish whether both are stored
     * (refused_state(), specification section 5.5). */
    crux_tls_certificate_start_t how = CRUX_TLS_CERTIFICATE_STARTED;
    char text[CRUX_LOG_TEXT_MAX];

    set_certificate_options(bind_octets, require_existing_identity);
    const crux_tls_certificate_result_t certificate =
        crux_tls_certificate_start(&certificate_options, &how);
    if (certificate != CRUX_TLS_CERTIFICATE_OK) {
        atomic_store(&certificate_state, refused_state(certificate));
        (void)snprintf(text, sizeof text,
                       "tls certificate start refused result=%d: web management stays off",
                       (int)certificate);
        note(CRUX_LOG_ERROR, text);
    } else {
        atomic_store(&certificate_state, how == CRUX_TLS_CERTIFICATE_GENERATED
                                             ? CERTIFICATE_MADE_AT_BOOT
                                             : CERTIFICATE_STORED);
    }
}

void crux_framework_mgmt_port_certificate(char *text, size_t size)
{
    static const char *const names[] = {"not started", "stored", "made at boot", "refused",
                                        "identity missing"};
    int state = atomic_load(&certificate_state);

    /* An identity that the start could not read shows as "refused". */
    if (state == CERTIFICATE_UNREAD) {
        state = CERTIFICATE_REFUSED;
    }

    if (text != NULL && size > 0u) {
        (void)snprintf(text, size, "%s",
                       state >= 0 && (size_t)state < sizeof names / sizeof names[0] ? names[state]
                                                                                    : "unknown");
    }
}

bool crux_framework_mgmt_port_identity_absent(void)
{
    return atomic_load(&certificate_state) == CERTIFICATE_IDENTITY_MISSING;
}

bool crux_framework_mgmt_port_presence_known(void)
{
    const int state = atomic_load(&certificate_state);

    return state != CERTIFICATE_NOT_STARTED && state != CERTIFICATE_UNREAD;
}

management_port_status_t crux_framework_web_start(const management_port_config_t *config)
{
    char fingerprint[CRUX_TLS_CERTIFICATE_FINGERPRINT_TEXT_SIZE];
    char text[CRUX_LOG_TEXT_MAX];

    /* 4. Web management needs the certificate that the core part started (startup step 4). After
     * a refusal it stays off, and the services before it stay started (startup step 10). */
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
    const char *const address =
        config->listen_address != NULL ? config->listen_address : CONFIG_CRUX_WEB_BIND_ADDRESS;
    const crux_web_config_t web = {
        .authenticate = crux_web_session_authenticate,
        .authenticate_context = NULL,
        .request_deadline_ms = CONFIG_CRUX_WEB_REQUEST_DEADLINE_MS,
        .handler_limit_ms = HANDLER_LIMIT_MS,
        .bind_address = config->listen_address,
    };
    if (crux_web_start(&web) != CRUX_WEB_OK) {
        return failed("https listener");
    }
    (void)snprintf(text, sizeof text, "https management started on %s port %d", address,
                   CONFIG_CRUX_WEB_PORT);
    note(CRUX_LOG_INFO, text);
    return MANAGEMENT_PORT_OK;
}
