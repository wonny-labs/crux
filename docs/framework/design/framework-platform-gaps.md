# Framework: platform gaps

This page lists the constraints that Crux and Zephyr put on the [framework](framework.md) at the Crux pin of [specification section 1](framework-spec.md#1-scope-and-conventions), the Crux change that lifts each one, and the Crux interface behind each framework service.
It is the appendix of the [specification](framework-spec.md), which refers to the constraints as C1 to C23.
A statement holds at the pin unless it carries a Crux status word of [specification section 1](framework-spec.md#1-scope-and-conventions).
Priority 1 is the most urgent Crux change, and the delivery dependency names the first delivery stage or readiness level that needs the change; the two are independent.
The [interim states](framework-spec.md#85-interim-states) say which states each readiness level accepts.
When the pin moves, each gap is checked again. A gap whose Crux change is at the pin takes the state Resolved and keeps its number, evidence and references. Its interim state and replacement criterion stay in force until the framework adopts the change, and end then; the delivery dependency names the stage that needs the change.

## Summary

| Gap | Crux change | State | Priority | Delivery dependency |
|---|---|---|---|---|
| [C1](#c1-one-storage-provider-per-image) | None | — | — | None |
| [C2](#c2-one-reset-cause-owner) | None | — | — | None |
| [C3](#c3-one-watchdog-activation-per-boot) | None | — | — | None |
| [C4](#c4-configuration-saving-needs-a-power-cut-safe-file-system) | A LittleFS File provider with Configuration saving on it | Resolved | 1 | Framework completion stage (criteria 12 and 24); Framework Complete |
| [C5](#c5-settings-file-sources-under-a-crux-tests-path) | Settings File sources outside Crux's `tests/` | Resolved | 1 | Framework completion stage (criterion 32); Framework Complete |
| [C6](#c6-console-and-logging-uart) | A shared console and Logging UART | Resolved | 2 | None; a build option |
| [C7](#c7-ssh-and-tls-profiles) | Access on the Wolf profile; an SSH composition interface; web management and SSH in one image | Crux `main`; Crux `main` (`crux::ssh_zephyr` with `<crux/ssh_zephyr.h>`, Experimental, [ADR-0033](../../decisions/0033-ssh-start-as-a-composition-interface.md)); Crux `main`, Experimental ([ADR-0034](../../decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)) | 2; 3; — | Product Ready of a product that selects SSH or the Wolf profile |
| [C8](#c8-crux-service-threads-and-supervision) | A progress hook in Crux service threads | Resolved | 1 | Framework completion stage (criterion 33); Framework Complete |
| [C9](#c9-access-and-an-unusable-store) | A credential store erase; an erase that keeps the device identity; a TLS certificate start setting that requires an existing device identity | Resolved; Resolved; Resolved | 2 | Framework completion stage (criterion 42) for the erase and for keeping the device identity; Product readiness stage (RDY4) for requiring it at boot |
| [C10](#c10-image-state) | An image state provider for the update path | Resolved | 2 | Product readiness stage (RDY3) |
| [C11](#c11-simulated-watchdog-on-native_sim) | None | — | — | None |
| [C12](#c12-soc-gates) | Board-neutral driver gates | Crux change needed when a second board enters the scope (D9) | Deferred | A second board |
| [C13](#c13-linux-providers) | Linux providers | Designed with Crux's first Linux product | — | Linux functions stage |
| [C14](#c14-operator-reset-marker-and-crux-reboot) | None | — | — | None |
| [C15](#c15-size-limit-of-the-application-data-root) | A size limit per File root | Resolved | 1 | Framework completion stage (criterion 24); Framework Complete |
| [C16](#c16-security-counter) | A security counter in the image state contract and its storage | Crux change needed | 2 | Product readiness stage (RDY7) |
| [C17](#c17-security-event-persistence) | A composition-level sink that keeps security events in files | Resolved (Experimental) | 2 | Framework completion stage (criterion 44); Framework Complete |
| [C18](#c18-request-rate-limit) | A request rate limit in Crux Web | Crux change needed | 3 | Product readiness stage (criterion 45); Product Ready |
| [C19](#c19-credential-store-at-rest) | A hardware-bound key basis for the credential store | Crux change needed when a product's record (SEC9) asks for it | 3 | Product Ready of that product |
| [C20](#c20-removing-a-configuration-parameter) | A configuration service call that removes or disables a parameter | Resolved | Open | Framework completion stage; Framework Complete |
| [C21](#c21-creating-a-further-account) | A command or web route that creates an account | Resolved on the console; no web route | Open | Open |
| [C22](#c22-settings-file-initialisation-not-public) | The Settings File initialisation as a composition interface | Resolved | 1 | Framework completion stage (criteria 12 and 24); Framework Complete |
| [C23](#c23-module-commands-on-the-command-line) | Command tables registered at build time by each module, a check-only call and a guard; a build step that lists and checks every command | Resolved | 1 | Product Ready of a product with field commands |
| [Web adapter](#other-crux-changes) | A web adapter for the File service | Crux change needed | 3 | Product Ready of a product that offers HTTPS file transfer |

The pin is the Crux revision of [specification section 1](framework-spec.md#1-scope-and-conventions), and these gaps were checked again at it.
The framework uses the LittleFS File provider of C4 for files, the credential store and configuration saving in the `native_sim` storage scenario and in the board image `tests/board_images/network_settings`, which is only built; the other board images keep the FatFs provider, so the C4 interim state holds for them.
Only the application template's SSH build for the RT1060-EVKB uses the shared UART of C6; the interim state holds for every other image.
The framework sets the `require_existing_identity` setting of C9 only with the option `CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY`, which is off by default, so the C9 interim state holds for every image without it.
The framework uses the Crux change of C10 only with the option `CONFIG_CRUX_FRAMEWORK_UPDATE`, which is off by default. In an image with it the C10 interim state has ended; it holds for every other image. The framework has adopted the Crux changes of C20, C22 and C23, so their interim states have ended.
The pin has Zephyr v4.5.0 and therefore no HTTPS on the Wolf profile until a patch for Zephyr 4.5 exists; SSH uses plain sockets and does not need that patch ([C7](#c7-ssh-and-tls-profiles)).

## Service mapping

| Service | Crux interface | Use in the framework | At the pin | Target |
|---|---|---|---|---|
| Web management | Crux Access, web server on the selected TLS profile (`<crux/web_zephyr.h>`), configuration and status services, a packaged page, the reboot routes (`CONFIG_CRUX_REBOOT`) | HTTPS web UI: status, parameters; the reboot routes are not composed | Mbed TLS profile only; no further account ([C21](#c21-creating-a-further-account)) | Also the Wolf profile ([C7](#c7-ssh-and-tls-profiles)) |
| Serial command line | Crux console, `crux_cli_serial_start()` in `<crux/cli_zephyr.h>` | Command line with first-account setup (`!setup`); Access closes provisioning after the first save | On a second UART, or on the log UART in the template's SSH build for the RT1060-EVKB ([C6](#c6-console-and-logging-uart)) | Separate or shared UART as a build option |
| SSH command line and SFTP | Crux SSH and Crux File service | Command line and file transfer over SSH | `CONFIG_CRUX_FRAMEWORK_SSH` on the Wolf profile, without web management, or on Mbed TLS with wolfCrypt for SSH (C7) | Web management in the same image on a Supported profile |
| Health supervision | Crux System (reset cause, one hardware watchdog activation, `crux_system_reset()`), Zephyr task watchdog | [Specification section 4](framework-spec.md#4-operating-model) | Each started Crux service thread supervised by progress; Zephyr's threads indirectly ([C8](#c8-crux-service-threads-and-supervision)) | Unchanged |
| Time | Crux Time (monotonic clock, time authority), Zephyr SNTP | Wall time for logs, records and status; every timing decision uses the monotonic clock | Available | Unchanged |
| Logging | Crux Logging (UART logger) | Framework log modules; the application uses Crux Logging directly | Available | Unchanged |
| Configuration | Crux configuration service over the Crux Configuration Settings File provider | Framework and application parameters, shown in device management | Saved on LittleFS in the `native_sim` storage scenario ([C22](#c22-settings-file-initialisation-not-public)); not persistent on the FatFs board images ([C4](#c4-configuration-saving-needs-a-power-cut-safe-file-system)); the framework withdraws the parameters of a released application ([C20](#c20-removing-a-configuration-parameter)) | Saved on LittleFS |
| Network | Zephyr network configuration library, Crux Netif, Crux Sockets profile | Static address set before `main()` without waiting for the link; link state for health and status | Available | Unchanged |
| Storage | Crux File, one provider, one mount ([C1](#c1-one-storage-provider-per-image)) | Application data root, credential store roots, settings file | microSD FatFs provider on the board; LittleFS in the `native_sim` storage scenario and in the board image `tests/board_images/network_settings`, which is only built (C4) | LittleFS on the reference board's microSD card |
| Factory reset | Crux credential store erase (`<crux/credential_store_zephyr.h>`) | Removal of the application data, the SFTP area and the settings file (and of persisted events, once the framework keeps them, [C17](#c17-security-event-persistence)), then the erase of accounts, then a reset ([specification section 5.3](framework-spec.md#53-storage-or-access-failure-and-factory-reset-d15)) | The `access.manage` command with the account-only erase, which keeps the device identity ([C9](#c9-access-and-an-unusable-store)) | Unchanged; the erase method on the product medium is a product decision (RDY4) |
| Update | Crux image state contract | Health verdict for the confirmation of a test image | Images prepared for MCUboot; with `CONFIG_CRUX_FRAMEWORK_UPDATE`, [update commands](../capabilities.md#update-commands) with which an operator installs an image, and health-gated confirmation ([C10](#c10-image-state)) | Health-gated confirmation with a security counter ([C16](#c16-security-counter)) |
| Security events | Crux security events (`<crux/security_event.h>`) | The event list of [specification section 6.2](framework-spec.md#62-security-items), with framework identifiers from 0x8000 | A RAM ring drained to the log ([C17](#c17-security-event-persistence)) | Persisted, with an opt-out |

## Access controls at the pin

These Crux facts back [specification section 6.2](framework-spec.md#62-security-items).

| Control | Crux at the pin | Source |
|---|---|---|
| Failed logins | Delay buckets per source and per name: 5 free attempts, then a window that doubles from 1 s to 60 s, cleared after 15 minutes without a failure; a success clears the name bucket; no account lockout | `docs/access-contract.md` "Bounds"; `components/access/src/access_delay.c` |
| Login events | `access.login_failed`, `access.delayed`, `access.permission_denied`, account and provisioning events | `components/security_event/src/security_event_ids.inc` |
| Roles | Named roles with exact permission lists from the product policy, with no wildcards or inheritance; at least one role holds `access.manage`; the last enabled administrator cannot be removed | `components/access/include/crux/access.h` |
| Sessions | Idle and absolute limits from the product policy; 8 sessions with slot 0 reserved for serial, 3 per account, as compile-time defaults | `access.h`; `docs/access-contract.md` "Bounds" |
| Password rule | 12 to 128 bytes by default, or a product function; a PBKDF2-HMAC-SHA256 verifier with a default of 10,000 iterations, which the product measures and sets | `access.h`; `docs/access-contract.md` "Bounds" |
| Web route access | Each route declares an access class, enforced before the handler; `@public` is reserved for the login, its attempt result and static sign-in assets; the session module owns the CSRF and Origin rules | `components/web/include/crux/web.h:32-35`, `:74-80` |
| Request limits | A body limit per route up to `CRUX_WEB_BODY_BUFFER`, with 413 above it; a request deadline; `CONFIG_HTTP_SERVER_MAX_CLIENTS` and `CONFIG_CRUX_WEB_BACKLOG`; no request rate limit ([C18](#c18-request-rate-limit)) | `web.h`; `components/web/ports/zephyr/web_http_server.c:97-130` |
| TLS policy | The listener asks for TLS 1.3 alone with `TLS_AES_128_GCM_SHA256`, on both TLS profiles | `web_http_server.c:102-121` |

## Storage and configuration

### C1. One storage provider per image

- Evidence: Crux allows one File provider; the RAM disk provider depends on `!DISK_DRIVER_SDMMC` (`zephyr/Kconfig`), and its CMake stops the build when another File selection is on (`components/file/ports/zephyr/CMakeLists.txt`).
- Effect: one provider serves the application data, the credential store and the settings file; the RAM disk is a CI form for runners without a medium.
- Crux change: none.

### C4. Configuration saving needs a power-cut-safe file system

- Evidence: Crux's Settings File provider of Configuration exists in two selections (`zephyr/Kconfig:804-836`):
  - `CRUX_CONFIGURATION_SETTINGS_FILE` needs Reliance Edge (west group `crux-reliance`, source under GPLv2, test images only);
  - `CRUX_CONFIGURATION_SETTINGS_FILE_ANY_FS` refuses, at CMake and in its source, any image that has `FAT_FILESYSTEM_ELM`, because a FatFs rename removes the destination first and can lose the settings file at a power cut.
- At the pin: `CRUX_FILE_LITTLEFS_BLK_DEV` is a File provider on LittleFS over an SD card or eMMC disk on any board (`zephyr/Kconfig:672-697`); it mounts and formats nothing, so the composition mounts the volume, and `CRUX_CONFIGURATION_SETTINGS_FILE_ANY_FS` saves Configuration on it, shown on `native_sim` (`zephyr/Kconfig:819-836`).
- Effect: an image with the microSD FatFs provider has no save provider, and an image cannot keep FatFs for files and another file system for settings.
- Crux change: a LittleFS File provider with Configuration saving on it. State: Resolved. Priority 1.
- Interim state: the microSD FatFs provider serves files and the credential store, Configuration has no save provider, and the status service reports that parameters are not persistent.
- Replacement criterion: criteria 12 and 24 are replaced by: a save answers not supported, and the status service says that parameters are not persistent.

### C5. Settings File sources under a Crux `tests/` path

- Evidence: both Settings File selections build corrected copies of Zephyr's Settings File backend, and a product build must not reach a file under Crux's `tests/` for them.
- At the pin: the module prepares the corrected copies with `zephyr/settings_file.cmake` and `zephyr/prepare_settings_file.py` from `patches/zephyr/settings-file-error.patch` and `patches/zephyr/settings-store-error.patch` (`zephyr/CMakeLists.txt:200-217`; `patches/zephyr/README.md`).
- Crux change: move those sources out of `tests/`. State: Resolved. Priority 1.
- Acceptance: criterion 32, at a pin that contains the change.

### C9. Access and an unusable store

- Evidence: a credential store that reports itself unusable cannot reopen Crux Access in the same boot (`components/access/include/crux/access.h:91-93`).
- At the pin: `crux_credential_erase()` (`components/credential/ports/zephyr/include/crux/credential_store_zephyr.h`, target `crux::credential_store_zephyr`) is a composition interface that erases the credential store for a factory reset; it checks no permission, so the caller's trigger is the protection, the store is unusable until the next reset, and the settings file and files are the product's to remove.
- Evidence (at the pin): the full erase removes the accounts, the TLS key and certificate and the SSH host key, and Crux makes the device keys again at the next start, while [specification section 5.3](framework-spec.md#53-storage-or-access-failure-and-factory-reset-d15) keeps the device identity and section 5.5 puts a prepared device without its identity into safe mode.
- Crux change: an erase for a factory reset. State: Resolved. Priority 2.
- At the pin: `crux_credential_erase_accounts()` in the same header removes the accounts from both slots and keeps the TLS key, the TLS certificate and the SSH host key; it has the same caller rule and the same unusable state until the next reset as the full erase.
- Crux change: an erase that keeps the TLS key and certificate. State: Resolved. Priority 2.
- Evidence: `crux_tls_certificate_start()` ensures the device's TLS key, which makes a key when none is stored, makes and stores a self-signed certificate when none is stored, and then returns `CRUX_TLS_CERTIFICATE_GENERATED`, when the option `require_existing_identity` is false, its default (`components/tls_certificate/include/crux/tls_certificate_start.h`).
- At the pin: with `require_existing_identity` true, the start refuses a missing key or certificate with `CRUX_TLS_CERTIFICATE_ERR_NO_IDENTITY`, writes nothing and makes nothing active (`tls_certificate_start.h`).
- Evidence: Crux reads the credential store records only through its private adapter (`components/credential/adapter/crux_credential_adapter.h`), so the framework cannot check the TLS key and certificate records before that call.
- Effect: without the framework option `CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY`, the framework does not set `require_existing_identity`, so a boot of a prepared volume without the device identity makes a new identity instead of entering the safe mode of [specification section 5.5](framework-spec.md#55-device-preparation-d11).
- Crux change: a setting of the TLS certificate start that refuses a missing key or certificate and writes nothing to the credential store. State: Resolved. Priority 2.
- Adopted as an option: with `CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY` (needs web management and health supervision; off by default), the framework starts the TLS certificate with `require_existing_identity`; on `CRUX_TLS_CERTIFICATE_ERR_NO_IDENTITY` it enters safe mode for this boot before the application's `init`, logs "device identity missing: safe mode for this boot", and the status item `device.certificate` reads `identity missing` (`framework/src/framework.c`, `framework/compose/management_start.c`). When the core part does not finish, for example because the credential store is unusable, the identity is never checked, and when the TLS certificate start ends before it found both records or proved one missing, for example on a store read error, the check did not finish; in both cases the option fails closed: safe mode for this boot, with the log line "device identity not established: safe mode for this boot" ([specification section 5.5](framework-spec.md#55-device-preparation-d11) lists which results count as found). The `native_sim` scenario `identity_required` shows the refusal on a blank volume and shows that the credential store still reads empty, and `identity_required.store_unusable` and `identity_required.certificate_unread` show the two closed failures; that Crux leaves the store unchanged is shown by Crux's own test (`tests/tls_certificate/store.c`).
- Interim state: in an image without the option, until a product adopts it (RDY4, Product readiness stage), Crux makes a missing device identity at the start of the TLS certificate module ([specification section 4.1](framework-spec.md#41-startup-steps)), and the framework reports a certificate made at boot instead of entering safe mode (specification section 5.5).
- Replacement criterion: none; RDY4 needs the setting, and the status item `device.certificate` reports a certificate made at boot while this interim state applies.

### C15. Size limit of the application data root

- Evidence: Crux File reports a full volume as `CRUX_FILE_ERR_NO_SPACE` (Crux `docs/file-contract.md`); with one provider and one mount (C1), the application data, the credential store and the settings file share one volume.
- Effect: the application calls Crux File directly (specification section 3.2), so the framework cannot enforce the size limit of [specification section 5.4](framework-spec.md#54-storage-and-configuration) without a Crux mechanism; the framework owns the rule, and the product sets the limit.
- At the pin: a root can carry a byte limit, bound with `crux_file_zephyr_bind_root_limited(root, path, max_bytes)` in `<crux/file_zephyr.h>` (Crux `docs/file-contract.md`, "Root byte limits"); the framework binds the application data root with it (`framework/compose/storage_mount.c`).
- Crux change: a size limit per File root. State: Resolved. Priority 1.

### C20. Removing a configuration parameter

- Evidence: the configuration service takes one table at its start, borrowed for the program's life, and a second start changes nothing; its calls that start, list, read, update and save remove or disable no parameter (`components/config_service/include/crux/config_service.h`).
- At the pin: `crux_config_service_disable()` withdraws a parameter until the program starts again, one-way; afterwards every operation treats the name as missing, and an update accepted before the call keeps its unsaved mark, so the next save still writes it (`components/config_service/include/crux/config_service.h:275-309`). That later save calls the parameter's validator under the service lock; a failed save keeps the unsaved mark, and each later save that reaches the parameter calls the validator again until one succeeds; so the parameter, its storage, its spec and its validation context stay borrowed for the program's life (`components/config_service/include/crux/config_service.h:285-293`).
- Crux change: a configuration service call that removes or disables a parameter. State: Resolved. Priority: open.
- Adopted: when the framework releases the application's registrations after a failed activation or `start`, or a reported application fault ([specification section 3.3](framework-spec.md#33-call-order-and-concurrency)), it calls `crux_config_service_disable()` for each parameter of the table, on the application thread after the release, and retries on the supervisor thread while the service is busy (`framework/src/framework.c`, `withdraw_released_parameters()`; `framework/compose/access_start.c`). This holds whenever the configuration service has started, also when a later step of the services part refused (`crux_framework_mgmt_port_config_started()`). A read then answers the parameter as missing, and the web route answers 404. The table stays borrowed for the program's life. The `native_sim` scenarios `application` and `serial_only.status_refused` (a refused status start, then a failed start) show it. The interim state and its replacement criterion have ended.

### C22. Settings File initialisation not public

- Evidence: the Settings File provider answers every record read with `NOT_READY` until `crux_config_zephyr_init()` has run (`components/configuration/ports/zephyr/configuration_settings.c:54-59`); the include directory of the provider's private header is `PRIVATE` to `crux_configuration_zephyr` (`components/configuration/ports/zephyr/CMakeLists.txt:41`).
- At the pin: `crux_config_zephyr_init()` is declared in the composition interface `<crux/configuration_zephyr.h>`, target `crux::configuration_zephyr`, which exists only with a Settings File selection (`CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER`); the private header now only includes it (`components/configuration/ports/zephyr/include/crux/configuration_zephyr.h`, `components/configuration/ports/zephyr/CMakeLists.txt:52-65`, Crux `docs/composition-interfaces.md:59-64`).
- Crux change: publish the initialisation as a composition interface, as for the credential store erase. State: Resolved. Priority 1.
- Adopted: in an image with a Settings File selection, the composition zone links `crux::configuration_zephyr` and calls `crux_config_zephyr_init()` in the core part of the Access start, after the volume is mounted and its roots are bound, and before the credential store, the application's `init` and the configuration service start (`framework/compose/access_start.c`; the header is on the composition allow-list of [specification section 7.3](framework-spec.md#73-source-zones-and-os-neutrality)). A failure is logged as `configuration saving not ready result=N` and leaves only saving off: loads and saves answer `NOT_READY`, and the rest of the start goes on. The `native_sim` storage scenario saves a parameter on LittleFS and reads it after a restart (criteria 12 and 24). An image without a Settings File selection, such as every FatFs image, is unchanged and keeps the C4 interim state.

## Supervision and reset

### C2. One reset-cause owner

- Evidence: Crux grants one permission to clear the reset cause; the boot diagnostic owner reads once and passes what it captured (`components/system/include/crux/system.h:80-88`; `components/mgmt_status/include/crux/management_status.h:89-90`, `:103`).
- Effect: the framework's health service is the owner, and the status service and the boot counter receive the copy.
- Crux change: none.

### C3. One watchdog activation per boot

- Evidence: Crux System starts "the boot's single watchdog activation" with one timeout (`components/system/include/crux/system.h:100-108`) and offers no auto-arm, stop or reconfiguration (`zephyr/Kconfig:333-334`); the supported timeout range is provider-specific.
- Effect: startup and runtime supervision share one timeout T, which is chosen once ([specification section 4.1](framework-spec.md#41-startup-steps)).
- Crux change: none; the framework solves startup supervision with the single Crux watchdog token, unless a board measurement shows that one timeout cannot cover both startup and runtime.

### C8. Crux service threads and supervision

- Evidence: a Crux service thread that blocks without a timeout cannot be supervised by progress.
- At the pin: `crux_service_progress_register()` (`components/service_priority/ports/zephyr/include/crux/service_priority_zephyr.h`, target `crux::service_priority_zephyr`) registers one function that each started Crux service thread calls once per pass of its loop, at least about once a second when idle: the security event drain, the reboot worker, the network settings worker, the web session and web management workers and the console.
- Evidence (at the pin): the HTTP server thread is not a Crux service thread and does not report, so it stays indirectly supervised with Zephyr's network and logging threads. The SSH server reports as one activity, whose hang raises an alarm only ([specification section 4.3](framework-spec.md#43-runtime-supervision)).
- Crux change: a supervision hook in Crux service threads. State: Resolved. Priority 1.
- Acceptance: criterion 33, at a pin that contains the change.

### C11. Simulated watchdog on `native_sim`

- Evidence: the simulated watchdog of `native_sim` (`CONFIG_CRUX_SYSTEM_NATIVE_SIM_WATCHDOG`) restarts the process after a missed feed, which then reads the reset cause SOFTWARE, never WATCHDOG (`zephyr/Kconfig:336-347`).
- Effect: `native_sim` shows only part of the boot counter's watchdog path and never the WATCHDOG cause; host tests and a board show the case with that cause.
- Crux change: none.

### C14. Operator reset marker and Crux Reboot

- Evidence: Crux Reboot asks the composition's policy callback when a request arrives, on the requesting thread, and again just before the reset, on the thread that carries out the request; the callback "may be called more than once for one request" and receives no argument that names the check (`components/reboot/include/crux/reboot.h:19-21`, `:92-102`, at the pin and on Crux `main`).
- Evidence: Crux Reboot offers no call that runs once immediately before the reset.
- Evidence: the order of the calls does not identify the last check, because a request that fails before the second check (`CRUX_REBOOT_FAILURE_NO_TIMER`, `CRUX_REBOOT_FAILURE_SAVE_IN_FLIGHT`) makes no second call, a request made while another is pending runs no policy, and the always-allow policy calls no callback (`components/reboot/src/reboot.c:227-228`, `:265-270` and `:402-416` at the pin).
- Evidence: `crux_reboot_work_once()` carries out the accepted request on the calling thread: the delay, the bounded wait for events and saves, the second policy check, then the reset; a composition with no worker thread calls it itself (`reboot.h:178-187`, `:225-233`).
- Evidence: after a second check that allows the restart, the next step is the reset, and the call returns only when no reset happened (`reboot.c:422-428`).
- Evidence (at the pin): the settle wait inside `crux_reboot_work_once()` reports progress as `CRUX_SERVICE_THREAD_REBOOT_WORKER` on the calling thread (`reboot.c:357-360`), which `service_priority_zephyr.h:21-25` documents as the one exception to its rule that a thread that is not started never reports; the framework's progress function ignores that identifier, a project-specific workaround ([C8](#c8-crux-service-threads-and-supervision)).
- Effect: the framework starts no Crux reboot worker, and its own reboot thread calls `crux_reboot_work_once()`, so a policy call on that thread is the last step before the reset ([specification section 5.1](framework-spec.md#51-retained-region-and-reset-classification-d4)); documented but optional (`reboot.h:178-182`; Crux `docs/reboot-service.md`, "A final check before the reset").
- Effect: one call can wait for its lock, the delay and the settle wait (1 s, 1 s and 15 s at their defaults, `reboot.c:34-46`), plus the time of its polls, the policy call and its event, so the reboot thread's channel follows the reload rule of [specification section 5.1](framework-spec.md#51-retained-region-and-reset-classification-d4).
- Crux change: none.
- Interim state: none.

## Console and logging

### C6. Console and logging UART

Zephyr's usual way to share one UART is the shell's log backend (`CONFIG_SHELL_LOG_BACKEND`), which queues log messages and multiplexes them with the shell's output.
Crux refuses every form of it:

| Where | What it refuses |
|---|---|
| `components/logging/ports/zephyr/logging_binding.c:66` | A build with `CONFIG_CRUX_SERIAL` whose `crux-serial0` UART is the logging UART ("Crux Logging conflicts with Crux Serial"), except in the shared console mode |
| `components/logging/ports/zephyr/logging_binding.c:61` | The Zephyr shell's serial backend on the logging UART |
| `components/logging/ports/zephyr/logging_binding.c:50-58` | The Zephyr console on the logging UART, except with logging-only routing (no shell, no console input) |
| `components/logging/ports/zephyr/CMakeLists.txt:27-37` | `CONFIG_SHELL_LOG_BACKEND` and every log backend other than the UART backend; the exception is the Crux console backend, which replaces the UART backend in the shared console mode, where `CONFIG_LOG_BACKEND_UART` must be off (`components/logging/ports/zephyr/CMakeLists.txt:11-19`, `:51-53`) |
| `components/cli/ports/zephyr/include/crux/cli_zephyr.h:26-27` | Any Zephyr console, log backend, shell or other Crux Serial user on the console's `crux-serial0` UART, except that Crux Logging may share it in the shared console mode (`zephyr/Kconfig:226-229`) |
| `zephyr/Kconfig:188` | More than "one explicitly dedicated UART" for Crux Serial |
| `zephyr/Kconfig:197`, `:274-282` | A Zephyr shell in an image with the Crux command line, unless the image is marked as a development image |

- At the pin: `CONFIG_CRUX_CLI_CONSOLE_UART_SHARED` puts the console and Crux Logging on one UART through a Crux Logging backend that queues log text and lets the console print it while it waits for input (`zephyr/Kconfig:255-271`); the separate UART stays the default.
- Effect: the framework starts the console in either mode. On the RT1060-EVKB the base image and the default build of the application template use a second UART, LPUART3 on header pins, connected with a USB-serial adapter and named by the alias; the template's SSH build shares LPUART1, the debug USB serial port.
- Crux change: a build option that selects a separate console UART or one UART shared by the console and Crux Logging. State: Resolved. Priority 2.
- At the pin: Crux Logging accepts the `native_sim` PTY UART as the log UART (`components/logging/ports/zephyr/logging_binding.c`).
- Interim state: the separate UART stays the default of the base image and the template. Replacement criterion: none.

### C23. Module commands on the command line

- Evidence: a command line that takes one table from the composition gives a product no place to add a command, because the application interface has no call that registers one ([specification section 3.2](framework-spec.md#32-context)).
- At the pin: a module states its command table with `CRUX_CLI_MODULE()`, and `crux_cli_zephyr_modules()` gives the records of the image (`components/cli/ports/zephyr/include/crux/cli_zephyr.h`). `crux_cli_check()` checks tables and changes nothing, and `crux_cli_set_guard()` sets one hook that can only refuse a command (`components/cli/include/crux/cli.h`).
- Crux change: the records, the check-only call and the guard. A build step that lists every command of the image and fails on an invalid one. State: Resolved. Priority 1.
- At the pin: `scripts/check-cli-commands.py` runs with the final link of a board image with the console, and in every build on `native_sim`. It stores the list as `zephyr/crux_cli_commands.tsv` and fails the build on an invalid module ([command line contract](../../cli-contract.md#registering-module-commands-at-build-time)).
- Adopted: the framework collects the records, states its own table with one (`framework/compose/supervision_record.c`), chooses the modules (`framework/src/cli_modules.c`) and guards the commands of the application (`framework/src/app_commands.c`), as specification section 3.2 says. It passes its rules for a product to the build step (`framework/cmake/cli_commands.cmake`). Host tests cover the choice and the guard in every state.
  The `native_sim` scenario `commands` runs a product module with the application running, stopped by the operator, started again, released after a reported fault, with a fault latched by a failed stop, in safe mode, and after a failed `init`, and with a read-only account.
  Only Host tests cover a stop in progress, an application that is initialised and not started or that is held for a start prerequisite, and an image with no application.
- Interim state: none.
- Limit: the `network` commands are in an image only with the framework's network settings ([capabilities](../capabilities.md#network-address)).

## Security profiles

### C7. SSH and TLS profiles

- Evidence: Crux Access, and every management service that depends on it (serial console, configuration service, status service, web sessions, web management, TLS certificate, reboot, File service and network settings), takes the Mbed profile of PSA Crypto or wolfPSA, with `CONFIG_WOLFPSA_THREAD_SAFE` on a multi-threaded wolfCrypt from the wolfSSL module's Kconfig settings, and refuses any other provider by name (`zephyr/access_psa_profile.cmake`; Crux `docs/management-in-a-product.md`, step 3). The Wolf profile builds and runs on `native_sim` only in a workspace with the wolf projects; no default workflow runs it.
- Evidence: a composition outside Crux starts Crux SSH through the composition interface `<crux/ssh_zephyr.h>` (`crux::ssh_zephyr`); the provider interface stays private.
- Evidence: `CONFIG_CRUX_SSH` needs the Wolf profile, or Mbed TLS as the only TLS stack with wolfCrypt for SSH ([ADR-0034](../../decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md), Experimental). Crux refuses any other image with SSH and Mbed TLS, because two TLS stacks are not a supported image (`components/ssh/ports/zephyr/crypto_profile.cmake`).
- Evidence: HTTPS on the Wolf profile needs a Zephyr patch for its TLS socket backend, whose application in a product is open in Crux (Crux `docs/management-in-a-product.md:59`); at the pin, whose Zephyr is v4.5.0, the wolfSSL line stays on Zephyr v4.4.2 until a patch for Zephyr 4.5 exists (Crux `patches/zephyr/README.md`). SSH uses plain sockets and does not need that patch.
- Evidence: wolfSSL and wolfSSH are available under GPL-3.0-or-later or a commercial licence ([dependencies](../dependencies.md), group `crux-secure-management`), and this repository is Apache-2.0.
- Crux change: Crux Access on the Wolf profile, needed for the Wolf HTTPS profile and for SSH. State: Crux `main`. Priority 2.
- Crux change: an SSH composition interface. State: Crux `main`: `crux::ssh_zephyr` with `<crux/ssh_zephyr.h>`, Experimental ([ADR-0033](../../decisions/0033-ssh-start-as-a-composition-interface.md)). Priority 3.
- Crux change: web management and SSH in one image. State: Crux `main`, Experimental ([ADR-0034](../../decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)). Two TLS stacks in one image stay refused.
- Interim state: an image on the Wolf profile has SSH and SFTP (`CONFIG_CRUX_FRAMEWORK_SSH`) and no web management. An image with both is Experimental and refuses remote syslog; the application template builds it with `-DFILE_SUFFIX=web_ssh`. Replacement criterion: that profile becomes Supported (ADR-0034 X4), or Crux supports HTTPS on the Wolf profile.

## Update

### C10. Image state

- Evidence: Crux's image state contract (`components/image_state`) had a host provider only, with no Zephyr or MCUboot provider.
- At the pin: the contract also has a Zephyr provider (`CONFIG_CRUX_IMAGE_STATE`, `components/image_state/ports/zephyr/`). It reads and writes the slots through MCUboot's bootutil library (`image_state_bootutil.c`) and reads the boot data from the bootloader information of Zephyr's retention subsystem (`image_state_blinfo.c`). Its bootutil part runs on `native_sim` with a model in place of the bootloader, its boot data reader is only compiled, and nothing ran on a board ([image state contract](../../image-state-contract.md)). With `CONFIG_CRUX_FRAMEWORK_UPDATE` the framework composes it through the [update agent](../../update-agent-contract.md): `tests/framework/update` runs it on `native_sim`, and the board image `tests/board_images/framework_update` is only built. With `CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM`, on by default with it, `framework/src/update_trial.c` implements the port of `framework/src/image_state_port.h` and runs `framework/src/image_trial.c`.
- Crux change: an image state provider for the update path. State: Resolved. Priority 2.
- Interim state, ended for an image with the update commands: the images are prepared for MCUboot, with no health-gated confirmation. An image without them keeps this state. Criterion 25 stays a host test; the board evidence belongs to RDY3.

### C16. Security counter

- Evidence: Crux's image state contract has query, test request and confirm operations and no security counter (`components/image_state/include/crux/image_state.h`).
- Evidence: the update agent has an experimental security counter check (gate G8, `CONFIG_CRUX_UPDATE_AGENT_COUNTER`, off by default). It refuses an image whose counter is below the higher of a stored minimum and the running image's verified counter, keeps the stored minimum in two copies behind private ports, and raises it only after a confirmed trial boot. It is tested on Host and `native_sim`. An experimental counter store on a flash partition exists (`CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH`, off by default); on a board, only a build-only test image uses it ([update agent contract](../../update-agent-contract.md#security-counter-check-g8)).
- Evidence: anti-rollback is an application-side check only (gates G5 and G8 of the update agent; [update agent contract](../../update-agent-contract.md#design-choices-and-their-sources)).
- Crux change: a security counter check on the update path and its storage, with the secure boot work. The update agent owns the check, not the image state contract, because the image state contract stores nothing and the agent is the only writer on the update path. A product composition that uses the counter store on a board is still needed. State: Crux change needed. Priority 2.
- Contract items for that work: the stored minimum advances only when an image is confirmed, and a reverted trial image leaves the earlier image bootable. G8 meets both on Host and `native_sim`.
- Interim state: nothing enforces the image security counter in a product, because G8 is off by default and on a board only a build-only test image uses its store. Replacement criterion: RDY7 needs a store provider in the composition and G8 turned on.

## Security events and at-rest protection

### C17. Security event persistence

- Evidence: Crux security events go to a RAM ring that a reset loses, and a low-priority thread hands the ring to Logging; the records are not tamper-proof (`components/security_event/include/crux/security_event.h:11-19`).
- Evidence: the only reader of the ring, `crux_security_event_read()`, needs an Access session with `events.read` (`security_event.h:305-329`), and the framework has no session of its own.
- Effect: persisted events share the volume with the credential store and the settings file, so they have a size limit and rotation that the product sets ([specification section 6.2](framework-spec.md#62-security-items)).
- With this change: the drain hands each line, after the log, to an optional sink (`crux_security_event_set_sink()` in `security_event.h`), and the file store `crux_security_event_store_attach(root)` in `<crux/security_event_store.h>` appends it to at most `CONFIG_CRUX_SECURITY_EVENT_STORE_FILES` files of `CONFIG_CRUX_SECURITY_EVENT_STORE_FILE_BYTES` in a File root that the composition binds, as a framework composition would (Crux `docs/security-event-contract.md`, "File store"). A failed write is counted in `sink_errors` and never reaches the emitter. A reader reads the files through the File service; a reader that holds a file open stops storage until it closes, so the composition limits who may read the area. The store is not tamper-proof and shares its volume. The framework's on/off option (D16) maps to `CONFIG_CRUX_SECURITY_EVENT_STORE`, and its size and rotation to the two size options.
- Crux change: a composition-level sink that the framework uses to persist events. State: Resolved (Experimental). Priority 2.
- Interim state, in force until the framework adopts the change: security events reach the log only. Replacement criterion: none; criterion 44 needs the framework to adopt it.
- Remaining: the framework composition that binds the root and attaches the store, and criterion 44's evidence on a target; no power-cut test on a board has been made.

### C18. Request rate limit

- Evidence: Crux Web bounds connections, backlog, request body and request time, and has no request rate limit; the login delay covers logins only ([Access controls at the pin](#access-controls-at-the-pin)).
- Effect: the framework cannot add a rate limit without wrapping the web server, which the repository rule against pass-through wrappers forbids.
- Crux change: a request rate limit per source in Crux Web. State: Crux change needed. Priority 3.
- Interim state: web management has no request rate limit. Replacement criterion: none; criterion 45 needs the change.

### C19. Credential store at rest

- Evidence: the PSA provider declares the basis `BASIS_DEVICE_ID_KEY` with no confidentiality against the medium and the chip ID; a card moved to another board reads unusable; rollback is not detected; a writer without the chip ID can overwrite both headers so that the store reads empty, which reopens provisioning (`docs/credential-store.md`, "Limits").
- Effect: SEC9 is a mandatory product record, and first-account setup on the serial command line (SEC1) is the barrier after a blanked store.
- Crux change: a hardware-bound key basis per SoC. State: Crux change needed when a product's record asks for it. Priority 3.

## Accounts

### C21. Creating a further account

- Evidence: the console's built-in commands `account create`, `account remove`, `account role`, `account password` and `account key` create, remove and change accounts on serial and SSH, for a session with `access.manage` (`components/cli/src/cli_commands.c`, [the account commands](../../cli-contract.md#account-commands)). `crux_cli_init()` always registers them, so the framework's images have them with no change. Host tests only; not run on a board.
- Evidence: no web route creates an account (`components/web`), and first-account setup is open only while no account exists (`components/cli/ports/zephyr/include/crux/cli_zephyr.h`).
- Effect: an administrator can create a further account in the field from the console, such as one of the read-only role. A new account is not made to change its password at first login, because `crux_access_account_create()` has no such option (`components/access/include/crux/access.h`).
- Crux change: the console commands are built. A web route is not. State: Resolved on the console; no web route. Priority: open.
- Product Ready: open whether this gap blocks it.

## Boards and operating systems

### C12. SoC gates

These refuse a board whose logging UART, serial console UART, watchdog or entropy source is not the NXP driver that Crux and this repository accept, or name RT1060 nodes:

| Where | What refuses | Services blocked |
|---|---|---|
| `components/logging/ports/zephyr/logging_binding.c:35-40` | "Crux Logging unsupported UART resource": only an `nxp,lpuart` node and the `native_sim` emulated and PTY UARTs | Logging, and every configuration on it |
| `components/serial/ports/zephyr/serial_binding.c:15-19` | "Crux Serial unsupported UART resource": only an `nxp,lpuart` node, and the `native_sim` emulated UART, for the alias `crux-serial0` | The serial command line |
| `components/system/ports/zephyr/system_binding.c:66` | "Crux System unsupported watchdog driver: crux-watchdog0 must be an nxp,imx-wdog node" | Health supervision, device management |
| `framework/management/entropy.cmake:17-21` (this repository) | Needs `CONFIG_ENTROPY_MCUX_TRNG` | Device management |
| `tests/framework/fixture/image/boards/*.overlay`, `tests/framework/fixture/image/conf/base.conf` (this repository) | Name RT1060 nodes and RT1060 Ethernet driver options | Network, health supervision, device management |

- Evidence: Crux's FatFs providers on a real medium are chosen by generic disk and devicetree facts, not by a SoC or board name (`zephyr/Kconfig:572-575`), and the board-neutral Reliance Edge provider links source under GPLv2.
- Crux change: board-neutral driver gates. State: Crux change needed when a second board enters the scope (decision D9). Priority: deferred.

### C13. Linux providers

- Evidence: Crux has Linux providers for File, Logging, Netif, Serial, Sync, System, Thread, Time and Interrupt (`components/*/ports/linux`), and they are test providers until a Linux product is defined (Crux ADR-0003 R5).
- Evidence: Access, command line, Configuration, configuration service, management status, Web, Sockets, TLS certificate, credential store, Reboot, security events, SSH, File service and network settings have Zephyr providers only; the PSA ports of Access, credential store, TLS certificate and Web are crypto ports, not OS providers.
- Crux change: Linux providers for those components, which Crux designs when its first Linux product is defined (Crux ADR-0003 R5).

## Other Crux changes

- A web adapter for the File service, which HTTPS file transfer needs ([specification section 6.2](framework-spec.md#62-security-items)). State: Crux change needed. Priority 3.
