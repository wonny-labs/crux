/* SPDX-License-Identifier: Apache-2.0 */
#ifndef MANAGEMENT_PORT_H
#define MANAGEMENT_PORT_H

/*
 * The product-owned port of the Access services and, when built, HTTPS management. framework/src
 * declares it, and the composition zone (framework/compose) is the place where an implementation
 * would call the Crux services and the Zephyr web server, so this header names no Crux, Zephyr or
 * composition header. It includes only ISO C and the policy header of this repository, so that it
 * needs nothing from Crux to be read or tested. The implementation copies the policy into the Crux
 * type and sets no password rule, so that Crux uses its reference rule.
 *
 * The composition zone implements the port in framework/compose/access_start.c and the web part in
 * framework/compose/management_start.c. The framework start (framework/src/framework.c) calls it
 * in the base image, and
 * tests/framework/fixture/image/src/composition.c calls it in the management configuration. The
 * order below is a reading of three Crux sources at the pinned revision, and it has not run on a
 * board: the "Boot order" section of docs/management-in-a-product.md, the header
 * components/tls_certificate/include/crux/tls_certificate_start.h (start the module once the
 * credential store has started and before any TLS listener), and the header
 * components/web/ports/zephyr/include/crux/web_zephyr.h (services started, TLS material registered
 * under the security tag, then the session and management init with their workers, then start).
 * The guide and Crux's module test start the TLS certificate module after the configuration and
 * status services; this port starts it right after Access, so that its result is known before the
 * application's init (specification sections 4.1 and 5.5; a project-specific workaround that the
 * start header allows).
 *
 *   1. security event init, realtime init, mount the medium and bind the two store roots
 *   2. credential store start, then Access init with the policy below
 *   3. TLS certificate start; a refusal is kept and turns only web management off
 *   4. config service start, management status start, then security event start, then the
 *      configuration's hook (the framework starts Crux Reboot there)
 *   5. take the certificate material and register it under the web security tag, and fail the
 *      start if either registration fails (the web listener does not report a missing certificate)
 *   6. web session init and web management init, each with its worker
 *   7. web start, with the session authenticate function
 *
 * A framework image must not attach the security event file store yet, at any step: no root is
 * bound for it, and a factory reset does not erase its files.
 *
 * The guide puts the first account between steps 3 and 4. This port does not create one: that
 * is the serial console's work (cli_port.h), which the framework starts after this sequence.
 *
 * crux_framework_mgmt_port_start() runs the whole sequence once, on one thread, before any request.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "management_policy.h"

/* Most entries of the grants of a configuration (management_port_config_t). */
#define MANAGEMENT_PORT_GRANTS_MAX 9u

typedef enum {
    MANAGEMENT_PORT_OK = 0,
    MANAGEMENT_PORT_ERR_INVALID_ARGUMENT = -1,
    MANAGEMENT_PORT_ERR_ALREADY_STARTED = -2, /* A second start; nothing changed. */
    MANAGEMENT_PORT_ERR_STEP_FAILED = -3,     /* A step of the sequence refused; nothing serves. */
    MANAGEMENT_PORT_ERR_STORAGE = -4,   /* The medium, a store root or the data root failed. */
    MANAGEMENT_PORT_ERR_NOT_READY = -5, /* The services part before a successful core part. */
    /* The TLS certificate start refused: steps 1 to 3 had started and stay started, and web
     * management (steps 5 to 7) is off. */
    MANAGEMENT_PORT_ERR_TLS_CERTIFICATE = -6,
} management_port_status_t;

/* The Crux service threads that the sequence starts (gap C8). */
typedef enum {
    MANAGEMENT_PORT_THREAD_EVENT_DRAIN = 0, /* the security event thread, step 4 */
    MANAGEMENT_PORT_THREAD_WEB_SESSION,     /* the web session worker, step 6 */
    MANAGEMENT_PORT_THREAD_WEB_MANAGEMENT,  /* the web management worker, step 6 */
} management_port_thread_t;

typedef struct {
    /* The roles and the session limits, borrowed for the program's life. */
    const management_policy_t *policy;
    /* At most 63 bytes each, from the build. Borrowed for the call. */
    const char *platform_version;
    const char *project_version;
    /*
     * The reset cause that the boot diagnostic owner captured once, for the status service: the
     * crux_status_t of the read, and the supported and latched masks of crux_reset_cause_t. When
     * reset_cause_given is false, the port reads the cause itself and never clears it, which suits
     * an image whose own code reports and clears the cause.
     */
    bool reset_cause_given;
    int reset_cause_status;
    uint32_t reset_cause_supported;
    uint32_t reset_cause_causes;
    /*
     * Items that the status service shows besides its own: an array of crux_mgmt_status_item_t,
     * which this header cannot name, borrowed for the program's life, or NULL with a count of zero.
     */
    const void *status_items;
    size_t status_item_count;
    /* Called once the security events run, after the TLS certificate start; a result other than
     * zero refuses the start. NULL for none. */
    int (*after_events)(void);
    /* Called on the starting thread right after the Crux call that starts a service thread
     * returned success, so that the framework gives the thread its task watchdog channel (gap C8).
     * NULL for none. */
    void (*thread_started)(management_port_thread_t thread);
    /* Called in the core part once the credential store has started or refused to, before
     * configuration saving and Access, with whether the store is usable. False ends the core part
     * there: the volume was erased (reset_input.h). NULL for none. */
    bool (*store_started)(bool usable);
    /* True: the core part also binds the application data root
     * (crux_framework_storage_port_app_bind()), with the byte limit app_root_max_bytes (gap C15).
     */
    bool bind_app_root;
    uint64_t app_root_max_bytes;
    /* The parameter table of the configuration service: an array of crux_config_service_entry_t,
     * borrowed for the program's life, or NULL with a count of zero. */
    const void *parameters;
    size_t parameter_count;
    /* With web management: start the TLS certificate with Crux's require_existing_identity, so a
     * missing key or certificate is refused and nothing is written (specification section 5.5).
     * False makes a missing identity, as Crux does by default. */
    bool require_existing_identity;
    /* True: the image has the file area (file_area_port.h). The core part also binds the area's
     * root (crux_framework_storage_port_files_bind()), whose failure turns only the area off;
     * Access gives each role that holds MANAGEMENT_PERMISSION_ACCESS_MANAGE
     * FILE_AREA_PORT_PERMISSION_READ and FILE_AREA_PORT_PERMISSION_WRITE, each other role that
     * holds MANAGEMENT_PERMISSION_STATUS_READ FILE_AREA_PORT_PERMISSION_READ, and adds them to no
     * other role (a product may name them in its own roles); a role whose list would grow past the
     * Access start's limit keeps its own list, and the log says so. The factory reset empties the
     * area's directory in every image (crux_framework_mgmt_port_factory_reset()). */
    bool file_area;
    /* The most log files of the image (CONFIG_CRUX_LOG_FILE_FILES) and the most bytes of each, or 0
     * without the file log (log_file_start.h). The core part binds their root
     * (crux_framework_storage_port_logs_bind()), whose failure turns only the file log off, and
     * Access gives each role that holds MANAGEMENT_PERMISSION_ACCESS_MANAGE
     * FILE_AREA_PORT_PERMISSION_LOG_READ, under the same limit. The factory reset empties the
     * directory in every image. */
    unsigned long log_files;
    unsigned long log_file_bytes;
    /* The most crash records of the image (CRASH_STORE_RECORDS_MAX) and the most bytes of the two
     * files of each, or 0 without them (crash_store.h). The core part binds their root
     * (crux_framework_storage_port_crashes_bind()), whose failure turns only the store off. The
     * factory reset empties the directory in every image. */
    unsigned long crash_files;
    unsigned long crash_file_bytes;
    unsigned long crash_text_bytes;
    /* Permissions that the image adds to the roles of the policy, besides those of the file areas,
     * by what a role holds already: at most MANAGEMENT_PORT_GRANTS_MAX, or NULL with a count of
     * zero. Borrowed for the core part's call; the names are borrowed for the program's life. A
     * role whose list would grow past the Access start's limit keeps its own list, without any
     * added permission, and the log says so. */
    const management_grant_t *grants;
    size_t grant_count;
    /* With web management: the one address that the listener binds, a dotted IPv4 text, borrowed
     * for the services part's call; NULL for the address of the build
     * (CONFIG_CRUX_WEB_BIND_ADDRESS). The certificate names the address of the build either way. */
    const char *listen_address;
} management_port_config_t;

/* Start the Access services and, when built, HTTPS management, or refuse and leave it off. Returns
 * once, never serves a half start. It runs the core part and then the services part, with the same
 * configuration, and returns the result of the part that refused. */
management_port_status_t crux_framework_mgmt_port_start(const management_port_config_t *config);

/*
 * The two parts of the sequence, for the start function, whose application init (startup step 5)
 * runs between them:
 *   core      steps 1 to 3 above (the medium, the store roots and, with bind_app_root, the data
 *             root, the credential store, Access and, with web management, the TLS certificate):
 *             startup steps 3 and 4;
 *   services  steps 4 to 7 (configuration with the parameter table, status with the items, the
 *             event thread and the hook, and with web management the TLS material, sessions,
 *             management and the listener): startup steps 6, 7 and 10.
 * Without web management (CONFIG_CRUX_FRAMEWORK_MANAGEMENT off) the parts start no TLS certificate,
 * web server or listener, and the services part answers MANAGEMENT_PORT_OK once the event thread
 * and the hook have started.
 * The core part checks the configuration and runs once; the services part runs once, after a
 * successful core part (MANAGEMENT_PORT_ERR_NOT_READY otherwise), and reads the status items and
 * the parameters of its own configuration, so they can be known only after init. A refused TLS
 * certificate start does not fail the core part; the services part then answers
 * MANAGEMENT_PORT_ERR_TLS_CERTIFICATE after it started configuration, status and the event thread,
 * and only web management stays off. Any other refusal of the services part returns its error; the
 * services that started before it stay started (crux_framework_mgmt_port_config_started()), and
 * the start function reports configuration and status failed and starts no command line and no
 * reboot thread.
 */
management_port_status_t
crux_framework_mgmt_port_core_start(const management_port_config_t *config);
management_port_status_t
crux_framework_mgmt_port_services_start(const management_port_config_t *config);

/* What happened to the TLS certificate in the core part, as the status service shows it: "not
 * started", "stored", "made at boot" (Crux made the key and a self-signed certificate in this boot,
 * specification section 5.5), "refused" (also when the start could not read whether the key and
 * the certificate are stored), or "identity missing" (require_existing_identity was set and the key
 * or the certificate is not stored). It copies a value, does not block and touches no storage, as a
 * status item source must. */
void crux_framework_mgmt_port_certificate(char *text, size_t size);

/* True when the core part's TLS certificate start refused a missing device identity, which happens
 * only with require_existing_identity; the caller then enters safe mode for this boot. */
bool crux_framework_mgmt_port_identity_absent(void);

/* True when the core part's TLS certificate start established whether the key and the certificate
 * are stored: it ran, and it did not end before it found both records or proved one missing (such
 * as on a store read error or a lock that could not be made). With require_existing_identity the
 * caller enters safe mode for this boot when this is false (specification section 5.5). */
bool crux_framework_mgmt_port_presence_known(void);

/*
 * The data part of a factory reset (specification section 5.3), after a successful core part, on
 * the framework's reboot thread just before the reset, once the application has stopped and, in an
 * image with SSH, after the framework has stopped SSH: end saving for this boot
 * (configuration_close.h), so that no open session or worker writes a setting back; then remove
 * every entry, of any type and any name, below the directories "state" (application data), "update"
 * (file area), "log" (log files) and "crash" (crash records), and below "app", "sftp", "logs" and
 * "crashes", where older images kept the same data, in every image with Access and also when this
 * image did not bind those roots; the framework has stopped writing log files and crash records
 * before this call (root_clear.h, crux_framework_root_reset()), then the settings file (its
 * temporary first), then erase the accounts of the credential store and keep the device identity
 * (crux_credential_erase_accounts()). A directory that does not empty, such as one with an entry
 * the file system refuses to remove, or one that cannot be read, such as a file named "update",
 * fails the reset before the erase. No security event is persisted (gap C17), so none is removed.
 * The erase comes last, because it reopens first-account setup; a reset before it leaves the
 * accounts in place, and the operator repeats the factory reset until it succeeds. Returns
 * MANAGEMENT_PORT_OK, MANAGEMENT_PORT_ERR_STORAGE when an entry could not be removed (nothing was
 * erased), MANAGEMENT_PORT_ERR_STEP_FAILED when saving did not end (nothing was removed) or the
 * erase failed, or MANAGEMENT_PORT_ERR_NOT_READY before the core part.
 */
management_port_status_t crux_framework_mgmt_port_factory_reset(void);

/*
 * The erase alone (reset_erase.h), which the call above runs once saving has ended, and which the
 * reset input runs in the core part, where nothing has started yet that could write. With
 * whole_store the whole credential store goes with the device identity, for a store whose accounts
 * cannot be erased apart because it is unusable. The device must restart afterwards, whatever the
 * result: MANAGEMENT_PORT_OK, MANAGEMENT_PORT_ERR_STORAGE when an entry could not be removed (the
 * accounts are as they were), or MANAGEMENT_PORT_ERR_STEP_FAILED when the store's erase failed.
 */
management_port_status_t crux_framework_mgmt_port_reset_erase(bool whole_store);

/*
 * Withdraw the parameters of a table that the services part gave to the configuration service, once
 * the framework has released the application's registrations (gap C20): each entry is disabled with
 * crux_config_service_disable(), which is one-way. The service still points at the table, so it
 * stays borrowed for the program's life. It polls the service's lock and never waits, so any thread
 * may call it, one at a time. Returns MANAGEMENT_PORT_OK when every entry is withdrawn (an entry
 * withdrawn before, or one the service does not know, counts), MANAGEMENT_PORT_ERR_NOT_READY when
 * an entry waits for the lock or the services part has not started the configuration service (call
 * it again later), MANAGEMENT_PORT_ERR_INVALID_ARGUMENT for a missing table, or
 * MANAGEMENT_PORT_ERR_STEP_FAILED when the service refused an entry for another reason.
 */
management_port_status_t crux_framework_mgmt_port_withdraw(const void *parameters,
                                                           size_t parameter_count);

/* True once the services part has started the configuration service with the parameter table of
 * its configuration, also when a later step of that part refused: the service then holds the table,
 * and a withdrawal after a release needs it. It reads a value and never blocks, so any thread may
 * call it. */
bool crux_framework_mgmt_port_config_started(void);

#endif
