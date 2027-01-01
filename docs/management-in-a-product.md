# Secure management in a product

Status: a how-to for a product team that uses Crux as a west module and wants HTTPS web management, the SSH command line and SFTP, without reading the code.
It says what to enable, what to provide yourself, and how to operate the result.
It adds no behaviour and no decision.
The evidence behind each part, the security assumptions, the clients and browsers that ran, what CI covers and the open decisions are in the [secure management review guide](secure-management-review.md), which is also the page for reviewing the security model.
The page is not re-verified with every change: the authoritative state is the code and the CI at the revision you use.

This guide composes the services yourself (ADR-0004 Route A, which [ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md) M5 keeps); the optional [framework](framework/README.md) composes them for a product in its base image. It can also start SSH and SFTP, which the application template leaves off unless the product builds one of its two SSH variants: [Serve SSH and SFTP](../templates/product/README.md#serve-ssh-and-sftp).

To check a board on your own bench, use your own board test procedure: none exists in this repository.

**Nothing in this guide has a published record of a run on a board.** Some parts it describes ran in the [template board run](component-readiness.md#template-board-run); web management has no published board record.
Which checks cover each part, and at which level, is in [what is verified, and where](secure-management-review.md#what-is-verified-and-where).

The terms are in [the glossary](management-glossary.md). How to read the tables:

| Word | Meaning here |
| --- | --- |
| **Real** | The code that a product links ran, with real cryptography and a real client, on `native_sim`. |
| **Host** | Ran in a Host test, usually on fakes of the layers around it. |
| **Not built** | The code does not exist. |
| "must" | The build or the program enforces it. A product team cannot choose otherwise without changing Crux. |

## What you get, and what is not built

The checks of each part are in [evidence for each part](secure-management-review.md#evidence-for-each-part).

| Part | What it gives a product | Where |
| --- | --- | --- |
| Access core | Accounts, roles, permissions and sessions that every channel shares. 8 session slots, slot 0 reserved for serial. | [Access contract](access-contract.md) |
| Credential store | Accounts, device keys and certificates in two sealed slots. Protection basis is a device ID, and the store is **not confidential**. | [Credential store](credential-store.md) |
| Factory reset | An erase of the credential store, or of its accounts only, for a trigger that the product owns. Crux offers no trigger. | [Factory reset](#factory-reset) |
| Security events | Bounded records of management activity, through Logging. Kept in files only with `CONFIG_CRUX_SECURITY_EVENT_STORE` (Experimental, **off by default**): the composition binds a root and calls `crux_security_event_store_attach()` between the events' init and start. | [Security event contract](security-event-contract.md#file-store) |
| HTTPS adapter | The Zephyr HTTP server behind a route table with a mandatory access class. TLS 1.3 only, one suite, no plain listener. | [HTTPS composition](https-composition.md), [web contract](web-contract.md) |
| Login, sessions, CSRF and `Origin` checks | Cookie sessions, a synchronizer token, `Origin` verification and a custom header on the login poll. | [Web session](web-session.md) |
| Status, configuration, account routes | `GET /api/v1/status`, the configuration list, read, update and save. | [Management APIs](web-management-apis.md) |
| Network settings | `GET` and `PUT /api/v1/network`. With a console, `network show` and `network set` on serial and SSH, `network recover` on serial (`CONFIG_CRUX_NETWORK_SETTINGS_CLI`, on by default). DHCP is an option, chosen on the command line only (`CONFIG_CRUX_NETWORK_SETTINGS_DHCP`), and so is a second interface (`CONFIG_CRUX_NETWORK_SETTINGS_SECOND`). | [Network settings](network-settings-service.md) |
| Reboot routes | `GET` and `POST /api/v1/system/reboot`. | [Reboot service](reboot-service.md) |
| Packaged web assets | A built frontend folder, compressed, hashed and served as public `GET` routes, with a content policy and a size budget. | [Web assets](web-assets.md) |
| TLS certificate model | A P-256 key and a self-signed certificate made at first boot, requests, and checked uploads. | [TLS certificate](tls-certificate.md) |
| Command line, serial | Registry, login, first-account setup `!setup`. | [Command line contract](cli-contract.md) |
| Command line over SSH | `shell` and `exec` entry points on the wolfSSH provider. | [Command line over SSH](cli-over-ssh.md), [integrated image](ssh-integrated-image.md) |
| SFTP | File transfer on the file service, direct writes only, no times. | [SFTP design](sftp-design.md) |
| Account commands | `account list`, `create`, `remove`, `role`, `password` and `key`, under `access.manage`, on the serial console and SSH. Host tests only. | [Account commands](cli-contract.md#account-commands) |
| Module commands | A module of the product adds its commands to the image with one record at build time (Experimental, needs `CONFIG_CRUX_CLI_CONSOLE`). | [Registering module commands](cli-contract.md#registering-module-commands-at-build-time) |
| Update commands | `update apply`, `status`, `confirm`, `acknowledge` and `cancel`, with `CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT` (Experimental, **off by default**). An image without SSH has them on the serial console only, with no SFTP upload; with SSH they are on SSH too, for sessions with `update.install` or `update.read`. Tested on the Host and, in a framework image, on `native_sim`; no board run, and no run over SSH. Without `CONFIG_CRUX_UPDATE_AGENT_COUNTER`, rollback protection is not enabled and the update agent reads no security counter. | [Update commands](update-agent-contract.md#update-commands) |
| Example frontends | A Preact and an Angular example, and a mock server. Examples, not a product interface. | [Web guide](../web/README.md), [end to end](web-e2e-native.md) |

What is **not built**, and so is the product's work or an open decision:

| Item | State | Where it is tracked |
| --- | --- | --- |
| **Host key holding.** `crux_ssh_start()` (`<crux/ssh_zephyr.h>`, Experimental) loads the key from the credential store, hands it to the provider, which keeps its own copy, and wipes its buffer before it returns; the provider wipes its copy at `crux_ssh_stop()`. | The product never holds the private key. `crux_ssh_host_key_fingerprint()` gives the public fingerprint to print. There is no command to replace the key. | [Composition interface](composition-interfaces.md#the-ssh-start), [wolfSSH provider](ssh-wolf-provider.md) decision 24 |
| **First account.** | The test images provision it in code. The serial `!setup` loop runs on Host, and on `native_sim` in the test fixture `tests/native/cli_console` and in the framework's interactive image (scenario `crux.framework.native_sim.interactive`). **A product creates its first account in that serial setup step, from a password a person types, with nothing in the image.** The RT1060-EVKB bench image instead embeds a password from a file as plaintext, a test form accepted under its bench declaration only. | [Command line contract](cli-contract.md), [bench first account](rt1060-bench-first-account.md#what-a-product-does-instead) |
| **User key registration.** | An administrator registers a key with the command `account key add`. No web route does. **A product can also register keys itself** with `crux_access_account_add_key`: [how](#registering-a-user-key). Apart from that command, only test code calls it today. | [Issue #318](https://github.com/wonny-labs/crux/issues/318) |
| **Certificate registration.** | No test composition under `tests/native/` registers the device certificate with the listener, and no web route exists for it. The framework's web management start does it. The product's adapter registers the material with `tls_credential_add` ([ADR-0004](decisions/0004-product-composition-of-management-services.md), C4); this may be revisited before the certificate step. The RT1060 bench image and the [Mbed management image](rt1060-mbed-management-image.md) do this in code that has not run on a board. | [TLS certificate](tls-certificate.md#what-is-built-faked-and-untested) ("Registration with Zephyr's TLS credentials") |
| **A frontend.** | The product builds its own. Crux serves a built folder. | [Web guide](../web/README.md) |
| **Interface binding.** | Which interface a listener binds is the composition's. Both listeners can be bound to one IPv4 address: `CONFIG_CRUX_WEB_BIND_ADDRESS` and `CONFIG_CRUX_SSH_BIND_ADDRESS`, empty by default, which keeps every address. For an address that is known only at run time, `crux_web_start()` takes `bind_address` in `crux_web_config_t` ([web contract](web-contract.md#where-the-server-listens)). The RT1060-EVKB bench image sets both. Zephyr's HTTP server falls back to every address for a text that is not an address, so `crux_web_start()` returns `CRUX_WEB_ERR_FAILED` for a web bind text that is not an address of an enabled family, and the server does not start (`native_sim`, `tests/native/web_http/bad-bind.conf`). | [Integrated image](ssh-integrated-image.md#what-a-consumer-uses-and-what-is-test-only), [RT1060 report](rt1060-management-image-feasibility.md#listeners-d10) |
| Persisting a configuration or network change | **Off by default.** A Configuration save provider exists over the Zephyr Settings File backend (`CONFIG_CRUX_CONFIGURATION_SETTINGS_FILE` on Reliance Edge, or `_ANY_FS`, which refuses FatFs); the composition starts it with `crux_config_zephyr_init()`. It is not qualified, and no physical restart is shown. The management test images select none, so their saves answer `not_supported`. | [Configuration readiness](component-readiness.md#readiness-table), [management APIs](web-management-apis.md) |
| `GET /api/v1/events` | Built: name `CRUX_WEB_MANAGEMENT_EVENTS_ROUTES` to `crux_web_routes()` and give `events.read` to the roles that may read security events. Host tests only. | [Security event contract](security-event-contract.md#read-over-https) |
| Web file upload and download, a browser console | Not built. | [Issue #188](https://github.com/wonny-labs/crux/issues/188), [Issue #204](https://github.com/wonny-labs/crux/issues/204) |
| A board | No published record; parts ran in the [template board run](component-readiness.md#template-board-run). A Mbed-profile image for RT1060-EVK Rev B that is meant to run there (HTTPS only, a test-only first account, a RAM disk) is written; `psa-crypto.yml` cross-builds it without flashing on each pull request and push to `main` that changes more than documentation, and the image has not run: [RT1060 Mbed management image](rt1060-mbed-management-image.md). | Every document above |

## Steps

The numbers follow the order of a first integration. Steps 1 to 3 are the same for HTTPS and SSH.

1. **Import Crux and fetch the optional stacks.** Import `crux` in your west manifest, as the [application template](../templates/product/west.yml) does, and enable the group that holds the TLS and SSH libraries: `west config manifest.group-filter -- +crux-secure-management`, then `west update`. The group is off by default in Crux's manifest. The template's manifest switches it on for the Mbed profile and blocks the wolf projects by name, so a product on the Wolf profile removes those three names from its `name-blocklist`. See [product composition](product-composition.md).
2. **Choose a TLS profile.** The Mbed profile gives HTTPS only. The Wolf profile gives HTTPS and SSH. Mbed TLS with wolfCrypt for SSH gives both on an unmodified Zephyr v4.5.0 and is **Experimental**: read its risks in [ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md) first, and add [`wolf-ssh-mbedtls.conf`](../components/ssh/ports/zephyr/wolf-ssh-mbedtls.conf). `CONFIG_CRUX_SSH` is refused at configuration with any other image that has Mbed TLS. The Wolf profile also needs a Zephyr patch for its TLS socket backend that this repository does not store, and how a product applies it is not decided yet (the recommended route is a Zephyr fork in your own manifest): [HTTPS composition](https-composition.md#how-a-product-applies-the-wolfssl-patch). The public wolfSSL and wolfSSH are offered under GPL-3.0-or-later or a commercial licence: [product composition](product-composition.md), licence bullet.
3. **Set the Kconfig symbols.** The table [below](#kconfig) lists the web and SSH symbols that Crux defines. `zephyr/Kconfig` has others, such as `CRUX_CLI` and `CRUX_DEVELOPMENT_IMAGE`, which the command line contract describes. The network, TLS credentials, PSA algorithm, key type and file system symbols, but not the locks of the PSA core (see below), come from the profile files that the test images use, which are the reference: [`tests/native/management_composition/profile-psa.conf`](../tests/native/management_composition/profile-psa.conf), [`tests/native/web_https/mbed.conf`](../tests/native/web_https/mbed.conf) or [`wolf.conf`](../tests/native/web_https/wolf.conf), and [`tests/native/management_services/prj.conf`](../tests/native/management_services/prj.conf). **For SSH** the reference list is the one in [`tests/native/management_ssh/CMakeLists.txt`](../tests/native/management_ssh/CMakeLists.txt): it adds [`tests/native/tls_offload_probe/wolf.conf`](../tests/native/tls_offload_probe/wolf.conf) and [`components/ssh/ports/zephyr/wolf-ssh.conf`](../components/ssh/ports/zephyr/wolf-ssh.conf). The module refuses `CONFIG_CRUX_SSH` unless `CONFIG_WOLFSSH_SETTINGS_FILE` is `crux_wolfssh_settings.h`, which `wolf-ssh.conf` sets. **SSH also needs the security event core at link time**: the access adapter calls `crux_security_event_emit`, so an image that selects `CONFIG_CRUX_SSH` must link the core, or it does not link. `CONFIG_CRUX_ACCESS` builds it, because it selects `CONFIG_CRUX_SECURITY_EVENT`; a composition that gets Access some other way links the core itself. **The locks of the Mbed profile's PSA core** are a public module option, not a test file: set `CONFIG_CRUX_PSA_THREADING=y` (**Experimental**), as the snippet below does. `CONFIG_CRUX_ACCESS` refuses an Mbed profile image without locks, and the refusal names this option. A product that has locks of its own sets `CONFIG_TF_PSA_CRYPTO_USER_CONFIG_FILE` to its header instead and leaves this option off. **On the Wolf profile** `CONFIG_CRUX_ACCESS` takes wolfPSA (`CONFIG_WOLFPSA`) with its own lock, `CONFIG_WOLFPSA_THREAD_SAFE=y`, which is wolfPSA's default. That lock covers wolfPSA's key store, that is its list of volatile keys, its key identifiers and the import of a persistent key. It covers nothing else. It locks only in a multi-threaded wolfCrypt. The module therefore checks twice. The configuration refuses `CONFIG_WOLFSSL_SINGLE_THREADED=y`, a wolfSSL settings file and the external wolfSSL library. The build then compiles `zephyr/access_psa_lock_check.c` in the wolfCrypt library and in the wolfPSA library, and stops when `SINGLE_THREADED` is defined there or wolfPSA's lock is off, whatever set it: a compile definition, a compiler option or a header. It does not see a definition that you set on another single source file of those libraries. The module adds `WOLFSSL_AESGCM_STREAM` to the image itself, because the credential store's AES-GCM needs it on wolfPSA and the wolfSSL module has no Kconfig option for it.
   **Pass:** the configuration completes, and the build's `zephyr/.config` still sets each `CONFIG_CRUX_*` symbol that you asked for. Zephyr turns a symbol with an unmet dependency into `n` with a warning only ([`CRUX_SSH`](#kconfig)).
4. **Name the routes and the frontend in CMake.** See the snippet below.
5. **Write the composition.** Start the layers in the [boot order](#boot-order). A product writes this code. The test composition is [`tests/native/management_composition/composition`](../tests/native/management_composition/composition), and it is **test-only**: it refuses to build outside a declared `native_sim` test image.
6. **Provide what is not built**: the host key, the first account, user keys, the certificate, the frontend, the interface binding. See the table above.
7. **Review the route list.** `crux_web_routes(... REVIEWED <file>)` fails the build for a public or session-only route that is not on your reviewed list. Start from [`components/web/reviewed-routes.txt`](../components/web/reviewed-routes.txt), and add the one line `public GET @assets` if you package a folder, as [`tests/native/management_services/reviewed-routes.txt`](../tests/native/management_services/reviewed-routes.txt) does.
   **Pass:** the build completes with your reviewed list.

The snippet below shows the Crux part of a product's `CMakeLists.txt` and `prj.conf`. `CRUX_DIR` is the directory of the `crux` project in your workspace, and the product sets it. The test images compute their own from the location of their `CMakeLists.txt`.

```cmake
# CMakeLists.txt of the product, after find_package(Zephyr) and project()
include(${CRUX_DIR}/cmake/CruxWebAssets.cmake)
include(${CRUX_DIR}/cmake/CruxWebRoutes.cmake)

# The module does not include these files for you: a product's CMake must, as the test composition does
# in tests/native/management_composition/composition/services.cmake. Each sets the variables below.
include(${CRUX_DIR}/components/web/session/sources.cmake)
include(${CRUX_DIR}/components/web/management/sources.cmake)

# The route sources of the Crux services you compose. Leave out a service to leave out its routes.
set(route_sources
    ${CRUX_WEB_SESSION_ROUTES}               # session routes, including the password change, 5
    ${CRUX_WEB_MANAGEMENT_ROUTES}            # status and configuration, 5
    ${CRUX_WEB_MANAGEMENT_NETWORK_ROUTES}    # network settings, 2
    # ${CRUX_WEB_MANAGEMENT_REBOOT_ROUTES}   # reboot: composed only by the RT1060 Mbed image, not run
    src/my_routes.c)                         # your own CRUX_WEB_ROUTE() uses
target_sources(app PRIVATE ${route_sources})

# The product links crux::web itself: crux_web_assets() and crux_web_routes() give Crux's own sources what they
# need and add no usage target to your target.
target_link_libraries(app PRIVATE crux::web)

# Your built frontend folder, with index.html at its top. Call it before crux_web_routes().
crux_web_assets(app FOLDER ${CMAKE_SOURCE_DIR}/frontend/dist STYLE strict)
crux_web_routes(app SOURCES ${route_sources} ZEPHYR_RESOURCES REVIEWED ${CMAKE_SOURCE_DIR}/reviewed-routes.txt)

# SSH (CONFIG_CRUX_SSH=y), on the Wolf profile or beside Mbed TLS (ADR-0034). The module builds the server; start code calls crux_ssh_start().
target_link_libraries(app PRIVATE crux::ssh_zephyr)
```

```kconfig
# prj.conf of the product: only the symbols that Crux defines. The rest comes from the profile files.
CONFIG_CRUX_ACCESS=y
CONFIG_CRUX_PSA_THREADING=y  # Mbed profile only: the core's locks (Experimental)
CONFIG_CRUX_WEB=y
CONFIG_CRUX_WEB_PORT=443

CONFIG_CRUX_SSH=y            # Wolf profile, or Mbed TLS with wolf-ssh-mbedtls.conf
CONFIG_CRUX_SSH_CLI=y
CONFIG_CRUX_SSH_SFTP=y
CONFIG_CRUX_SSH_PORT=22
```

**The snippet is not complete.** The route sources also need their `CRUX_WEB_SESSION_SOURCES`, `CRUX_WEB_SESSION_PSA_PORT`, `CRUX_WEB_MANAGEMENT_SOURCES` and `CRUX_WEB_MANAGEMENT_NETWORK_SOURCES` added to `app`, the adapter linked, and the services started, which `services.cmake` and `crux_native_management_services.c` show for the test image. A product writes this part.
The snippets were not compiled or run as written: [what was checked](secure-management-review.md#the-product-guides-snippets).

## Boot order

The order below is the one the SSH image runs, and the services image runs the same order without the last two SSH steps: [services image](native-management-services.md#boot-order), [integrated image](ssh-integrated-image.md#boot-order). The network settings boot must run before the Configuration service starts, because the service owns the parameters.

```mermaid
sequenceDiagram
    participant P as Product start code
    participant C as Core layers
    participant W as HTTPS services
    participant S as SSH
    P->>C: events, Time, disk and file roots, credential store, Access, device keys
    C->>C: network settings boot, then the Configuration service, status, event thread
    P->>P: first account, other accounts (product work)
    P->>W: TLS certificate, network settings worker, file service, CLI tables, sessions, routes, listener
    P->>S: add user keys (product work), then start: host key from the store, CLI provider, listener
    Note over W,S: both share one Access session table
```

## Kconfig

The web and SSH symbols are in [`zephyr/Kconfig`](../zephyr/Kconfig), and so are others that this table leaves out, such as `CRUX_CLI`, `CRUX_CLI_LINE_MAX` and `CRUX_DEVELOPMENT_IMAGE`: see the [command line contract](cli-contract.md). "Read by" says who uses the value.

| Symbol | Default | What it sets | Read by |
| --- | --- | --- | --- |
| `CRUX_WEB` | off | The web adapter. Selects the Zephyr HTTP server with header capture, wildcard resources and status phrases. Needs `NETWORKING`. Defines the composition target `crux::web_zephyr` for `<crux/web_zephyr.h>` (Experimental, ADR-0004), which declares `crux_web_start()`; the target is rejected in a portable consumer. | Module |
| `CRUX_WEB_PORT` | 443 | Listening port, or 0 for an ephemeral one | Adapter |
| `CRUX_WEB_BACKLOG` | 4 | Connections the listening socket queues | Adapter |
| `CRUX_WEB_BIND_ADDRESS` | empty | The one IPv4 address to listen on, empty for every address. `bind_address` of `crux_web_config_t` replaces it. | Adapter |
| `CRUX_WEB_TLS_SEC_TAG` | 1 | TLS security tag of the credentials | Adapter, composition |
| `CRUX_WEB_BODY_BUFFER` | 1024 | Bytes of request body held per client | Adapter |
| `CRUX_WEB_SEND_TIMEOUT_MS` | 250 | Longest wait of one socket send, on the server thread | Patched server core |
| `CRUX_WEB_RESPONSE_PIECE` | 1024 | Bytes of a response body passed to the server at a time | Adapter |
| `CRUX_WEB_RESPONSE_DEADLINE_MS` | 3000 | Longest time one response may keep the server thread. It also sizes the largest asset: a different value in `crux_web_assets` fails the build. | Adapter, packager |
| `CRUX_WEB_REQUEST_DEADLINE_MS` | 5000 | Whole-request deadline, from the headers to the last body byte | Composition, in `crux_web_config_t` |
| `CRUX_WEB_PLAIN_HTTP_FOR_TESTS` | off | Plain HTTP on loopback. `native_sim` only, for adapter tests. | Module |
| `HTTP_SERVER_VERSION_2` | n | Set to `n` when `CRUX_WEB` is on (`configdefault`) | Zephyr |
| `HTTP_SERVER_MAX_HEADER_LEN`, `_CAPTURE_HEADER_COUNT`, `_CAPTURE_HEADER_BUFFER_SIZE`, `_STACK_SIZE` | 512, 7, 1024, 4096 | Defaults that Crux sets when `CRUX_WEB` is on (`configdefault`). The header sizes fit the two cookies and the custom header. | Zephyr |
| `NET_SOCKETS_TLS_CONNECT_TIMEOUT` | 2000 | Default when `CRUX_WEB` is on. **A client that opens a connection and sends nothing stops every client for this long**, and it also bounds every outbound TLS connect of the image. | Zephyr |
| `CRUX_ACCESS` | off | **Experimental** ([ADR-0004](decisions/0004-product-composition-of-management-services.md)). Builds Access, the credential store and the security events, which are wired to each other, and registers them with the Zephyr link. **Selects** `CRUX_CREDENTIAL`, `CRUX_SECURITY_EVENT`, `CRUX_THREAD`, `CRUX_SYNC` and `CRUX_TIME`, so a product's `prj.conf` names this one symbol (ADR-0004 C6). Starts nothing. Defines the portable targets `crux::access`, `crux::credential_store` and `crux::security_event` (ADR-0004). The configuration is refused unless it has a PSA Crypto provider with its locks: the Mbed profile with `CRUX_PSA_THREADING` (or the product's own core locks), or wolfPSA with `WOLFPSA_THREAD_SAFE` on the wolfSSL module's Kconfig settings and without `WOLFSSL_SINGLE_THREADED` (step 3 above says what the build checks as well), to which the module adds `WOLFSSL_AESGCM_STREAM`. It also needs a Crux File provider, `CRUX_LOGGING` and `HWINFO`. | Module |
| `CRUX_PSA_THREADING` | off | **Experimental** ([ADR-0001](decisions/0001-application-boundary-and-api-stability.md) Decision 4): the name and what it builds may change in any release. The locks of TF-PSA-Crypto's core on `k_mutex` and `k_condvar`, which `CRUX_ACCESS` needs on the Mbed profile. Needs `PSA_CRYPTO_PROVIDER_MBEDTLS` and `MULTITHREADING`, so it is never on in a Wolf profile image. Sets `CONFIG_TF_PSA_CRYPTO_USER_CONFIG_FILE` to the module's header: another file there is refused at configuration. Nothing selects it. | Module |
| `CRUX_CREDENTIAL`, `CRUX_SECURITY_EVENT` | off | **Experimental.** Selected by `CRUX_ACCESS` and with no prompt: the three cannot be linked apart. | Module |
| `CRUX_SECURITY_EVENT_STORE` | off | **Experimental**. Keeps each security event line in files in a root that the composition binds. Needs `CRUX_ACCESS`. Not tamper-proof; a reader that holds a store file open stops it. [Limits](security-event-contract.md#file-store). | Module |
| `CRUX_SECURITY_EVENT_STORE_FILE_BYTES`, `_FILES` | 16384, 4 | The size at which a new file starts, and the files kept: at most 64 KiB with the defaults | Module |
| `CRUX_UPDATE_AGENT_MANAGEMENT` | off | **Experimental**. The update commands. Needs `CRUX_UPDATE_AGENT`, `CRUX_CLI_CONSOLE` and `CRUX_FILE_SERVICE`. The commands are in the image as the module record `crux_update_agent`. A framework image sets `CRUX_FRAMEWORK_UPDATE` too, or the build stops. [Limit](update-agent-contract.md#update-commands). | Module |
| `CRUX_UPDATE_AGENT_RECOVERY_REQUEST` | off | **Experimental**. The command `update recovery`, as the module record `crux_update_recovery`. Needs `CRUX_UPDATE_AGENT_MANAGEMENT` and `RETENTION_BOOT_MODE`, and a bootloader with serial recovery. [Limits](update-agent-contract.md#request-for-serial-recovery). | Module |
| `CRUX_CONFIG_SERVICE` | off | **Experimental**. Builds the Configuration service and the Configuration core. Needs `CRUX_ACCESS`. **Selects** `CRUX_CONFIGURATION_CORE` and `CRUX_SYNC` (Access already brings Thread and Time). Starts nothing. Defines the portable target `crux::config_service`. Without the Settings File selection there is no save provider: a save returns `CRUX_CONFIG_SERVICE_ERR_STORE` with `CRUX_CONFIG_ERR_NOT_SUPPORTED` in the report's `failed_result`. | Module |
| `CRUX_MGMT_STATUS` | off | **Experimental**. Builds the status service and its System, Time, network, credential and event sources. Needs `CRUX_ACCESS`, and the configuration refuses an image without `CRUX_SYSTEM` or `CRUX_NETIF`. **Selects** `CRUX_CONFIGURATION_CORE`, `CRUX_SYNC` and `CRUX_TIME`. Defines the portable target `crux::mgmt_status` (ADR-0004). | Module |
| `CRUX_CONFIGURATION_CORE` | off | **Experimental.** No prompt. With a Settings File selection on (`CRUX_CONFIGURATION_SETTINGS_FILE` or `CRUX_CONFIGURATION_SETTINGS_FILE_ANY_FS`, which select `CRUX_CONFIGURATION_SETTINGS_PROVIDER`) it builds nothing. Defines the portable target `crux::configuration` when the Settings File selection is off (that selection already defines the same name). Selected by `CRUX_CONFIG_SERVICE`, `CRUX_MGMT_STATUS` and `CRUX_REBOOT`. | Module |
| `CRUX_NETWORK_SETTINGS` | off | **Experimental**. Builds the network settings service and its check. Needs `CRUX_ACCESS` and `CRUX_CONFIG_SERVICE`. **Selects** `CRUX_THREAD` and `CRUX_SYNC`. The apply port is the application's (ADR-0004 C3), declared in `<crux/network_settings_apply_port.h>`: an image without one does not link, unless one of the next two symbols is set. Its commands come from `CRUX_NETWORK_SETTINGS_CLI`. Defines the portable target `crux::network_settings` (ADR-0004). | Module |
| `CRUX_NETWORK_SETTINGS_NO_APPLY` | off | **Experimental.** The apply port that applies nothing and reports no running values, for `native_sim` and for an image whose application applies nothing. Do not set it where the application implements the port. | Module |
| `CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR` | off | **Experimental.** Crux's apply port on the default Zephyr interface. Needs `NET_NATIVE_IPV4`, and is refused beside `CRUX_NETWORK_SETTINGS_NO_APPLY` and `NET_IPV4_AUTO`. Do not set it where the application implements the port. [Limits](network-settings-service.md#the-zephyr-apply-port). | Module |
| `CRUX_NETWORK_SETTINGS_DHCP` | off | **Experimental.** DHCP as a choice beside a static address. Needs `NET_DHCPV4`, and is refused beside `CRUX_NETWORK_SETTINGS_NO_APPLY`. An application with its own apply port also implements `<crux/network_settings_dhcp_port.h>`. [DHCP](network-settings-service.md#dhcp). | Module |
| `CRUX_NETWORK_SETTINGS_SECOND` | off | **Experimental.** A second interface with an address of its own. Refused beside `CRUX_NETWORK_SETTINGS_NO_APPLY`, `NET_IPV4_FORWARDING` and `NET_IPV6_FORWARDING`. Its parameter joins the composition's table. An application with its own apply port also implements `<crux/network_settings_second_port.h>`. [Second interface](network-settings-service.md#second-interface). | Module |
| `CRUX_NETWORK_SETTINGS_CLI` | on, with the service and `CRUX_CLI_CONSOLE` | **Experimental.** Adds `network show`, `set` and `recover` as a module record. A composition that passes its own command table for them sets it to `n`, or the registry refuses the duplicate. | Module |
| `CRUX_TLS_CERTIFICATE` | off | **Experimental**. Builds the TLS certificate module, its X.509 encoder and its PSA ports. Needs `CRUX_ACCESS`. **Selects** `CRUX_SYNC`. Registers nothing with Zephyr's TLS credentials: the application does (ADR-0004 C4). Starts nothing. Defines the portable target `crux::tls_certificate` for `<crux/tls_certificate.h>` and `<crux/tls_certificate_start.h>`, the header that carries the key. | Module |
| `CRUX_FILE_SERVICE` | off | **Experimental**. Builds the file service core. Needs `CRUX_ACCESS`. **Selects** `CRUX_SYNC`. Defines the portable target `crux::file_service` (ADR-0004). | Module |
| `CRUX_REBOOT` | off | **Experimental**. Builds the reboot service, its sleep and its reset over `crux_system_reset()`. Needs `CRUX_ACCESS`, and the configuration refuses an image without `CRUX_SYSTEM`. **Selects** `CRUX_CONFIGURATION_CORE`, `CRUX_THREAD` and `CRUX_SYNC`. The policy is the application's. Defines the portable target `crux::reboot` (ADR-0004). | Module |
| `CRUX_WEB_SESSION` | off | **Experimental**. Builds login, sessions and request forgery protection, with the password verification port over PSA Crypto. Needs `CRUX_ACCESS` and `CRUX_WEB`. **Selects** `CRUX_THREAD` and `CRUX_SYNC`. The login and logout routes are the application's to name (`CRUX_WEB_SESSION_ROUTES`). Starts nothing. Defines the portable target `crux::web_session` for `<crux/web_session.h>` (ADR-0004): ordinary service API, not a composition interface. | Module |
| `CRUX_WEB_MANAGEMENT` | off | **Experimental**. Builds the JSON of the status and configuration routes and the save worker, and with `CRUX_NETWORK_SETTINGS` the JSON of the network routes. Needs `CRUX_WEB_SESSION`, `CRUX_CONFIG_SERVICE` and `CRUX_MGMT_STATUS`. **Selects** `CRUX_THREAD` and `CRUX_SYNC`. The routes are the application's to name (`CRUX_WEB_MANAGEMENT_*_ROUTES`). Starts nothing. Defines the portable target `crux::web_management` for `<crux/web_management.h>` (ADR-0004): ordinary service API, not a composition interface. | Module |
| `CRUX_CLI_CONSOLE` | off | **Experimental**. Needs `CRUX_CLI` and `CRUX_ACCESS`. Links the serial console with its login and first-account setup (`!setup`) and the provider of the command line's event port over the security events, and registers them with the Zephyr link. Defines the composition target `crux::cli_zephyr` for `<crux/cli_zephyr.h>`, which declares `crux_cli_serial_start()`; the target is rejected in a portable consumer. The console owns the UART of the devicetree alias `crux-serial0`. | Module |
| `CRUX_CLI_CONSOLE_BAUD_RATE` | 115200 | Baud rate of the console, 8N1. Read by `crux_cli_serial_start()` | Module |
| `CRUX_CLI_CONSOLE_PRIORITY` | 6 | Priority of the console thread (ADR-0002 P3). It also runs the password verification of a login | Module |
| `CRUX_CLI_CONSOLE_UART` | `CRUX_CLI_CONSOLE_UART_DEDICATED` | `CRUX_CLI_CONSOLE_UART_SHARED` puts the console and Crux Logging on one UART; it needs `CRUX_LOGGING` and `LOG_BACKEND_UART=n` ([shared mode](cli-contract.md#console-and-logging-on-one-uart)) | Module |
| `CRUX_LOGGING_CONSOLE_QUEUE_BYTES` | 2048 | Log text queued for the console in the shared mode (Logging's symbol, which the shared mode turns on); a message that does not fit is dropped and counted | Module |
| `CRUX_SSH` | off | The wolfSSH provider, the access adapter and the start of `<crux/ssh_zephyr.h>`, which a product reaches by linking `crux::ssh_zephyr` (Experimental). Needs wolfSSH, IPv4 and sockets, and **refuses Mbed TLS unless the image meets [ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)**. Its adapter also needs the security event core at link time: `CRUX_ACCESS` selects it, and `CRUX_SSH` does not. A dependency that is not met only warns in Zephyr, so the symbol silently becomes `n`: check it in your CMake. | Module |
| `CRUX_SSH_CLI` | on, with SSH | The real shell and `exec` entry points. Off: every shell and `exec` is refused with status 255. | Module |
| `CRUX_SSH_SFTP` | on, with SSH | The real SFTP entry points. Off: every SFTP request is refused. | Module |
| `CRUX_SSH_PORT` | 22 | Listening port, or 0 | `crux_ssh_start()` |
| `CRUX_SSH_BIND_ADDRESS` | empty | The one IPv4 address to listen on, empty for every address | `crux_ssh_start()` (NULL for empty: the provider refuses an empty text) |
| `CRUX_SSH_MAX_CONNECTIONS` | 4, range 1 to 4 | Connections at once, authenticated or not. Each has a worker thread and a static stack. | `crux_ssh_start()` |
| `CRUX_SSH_MAX_AUTH_ATTEMPTS` | 3 | Failed attempts on one connection | `crux_ssh_start()` |
| `CRUX_SSH_AUTH_TIMEOUT_MS` | 30000 | Time to log in, from accept | `crux_ssh_start()` |
| `CRUX_SSH_IO_TIMEOUT_MS` | 200 | Longest that one read or write of a session waits | `crux_ssh_start()` |
| `CRUX_SSH_WORKER_STACK_BYTES`, `_LISTENER_STACK_BYTES`, `_WINDOW_BYTES` | 16384, 4096, 16384 | Provider sizes. The worker stack is **not measured on a target**. | Module |

With `CRUX_ACCESS` set, `CRUX_SYNC_MUTEX_COUNT` defaults to 24 instead of 8 and `CRUX_THREAD_COUNT` to 8 instead of 4, the values of the `native_sim` services image: the management services take one or more mutexes and a worker thread each (the event drain, network settings, reboot, web session and web management are five of the eight threads, and the serial console thread of `CRUX_CLI_CONSOLE` is a sixth), and a product's configuration then need not name them (ADR-0004 C6). With `CRUX_WEB_SESSION` or `CRUX_CLI_CONSOLE` set, `CRUX_THREAD_STACK_BYTES` defaults to 8192 instead of 4096, because the login worker, and the console thread, which verifies a login with the same derivation, derive a password on their stacks and every in-repo image that runs it sets 8192; it is the stack of every Crux worker of that image. **8192 equals the tested images and is not a measured stack high-water mark: nobody has measured it on a target.** The Crux Thread API has no stack measurement, so a product should measure its own with Zephyr's (`CONFIG_THREAD_STACK_INFO` and `CONFIG_INIT_STACKS`) under its own load, including a login. `CRUX_SYNC_SEMAPHORE_COUNT` stays at 8, and all the services together use 7 of them. An image that leaves `CRUX_ACCESS` off keeps 8, 4 and 4096, as before.

Sizes of the Access table are compile-time constants, not Kconfig: `CRUX_ACCESS_SESSION_MAX` 8 and `CRUX_ACCESS_SESSIONS_PER_ACCOUNT` 3 in `components/access/src/access_port.h`.

## Limits at a glance

Every figure is a `native_sim` or source figure, unless the row says otherwise. None is a target figure.

| Limit | Value | Evidence |
| --- | --- | --- |
| Network session slots, **shared by HTTPS and SSH** | **7**: 8 slots, slot 0 reserved for serial. With four SSH connections, three are left for the web. A full table refuses the eighth session on either channel: web answers `503 busy`, SSH refuses the login. | Real on `native_sim`: [session limits](ssh-integrated-image.md#session-limits-when-both-listeners-are-busy) |
| Sessions per account | **3**, both channels. A fourth ends the oldest. | The same record |
| Abandoned web session | Holds its slot until the idle limit, 15 minutes in the reference policy. Absolute limit 8 hours. | [Web session](web-session.md#what-is-not-verified): Host only |
| HTTP clients served at once | 3 (`HTTP_SERVER_MAX_CLIENTS`). A fourth waits up to one inactivity period. | [Web contract](web-contract.md#bounds-and-measurements) |
| SSH connections | 4, `CRUX_SSH_MAX_CONNECTIONS` | [SSH Kconfig](ssh-integrated-image.md#selecting-ssh-the-kconfig-symbols) |
| One login verification at a time | A second `POST /api/v1/session` gets `503 busy` | [Web session](web-session.md#rules) |
| Response document | 4 KiB (`CRUX_WEB_RESPONSE_MAX`) | [Web contract](web-contract.md) |
| Configuration list | At most 27 parameters of 30-character names, 31 of 12 characters | [Management APIs](web-management-apis.md) |
| Request body | 512 B per route by default, up to the 1 KiB per-client buffer (`CRUX_WEB_BODY_BUFFER`) | [Web contract](web-contract.md) |
| Request headers | 7 captured, 512 B for any one value, `Cookie` up to 511 B. A longer one gets `400` for every route until the browser's cookies are cleared. | [Web contract](web-contract.md#header-capture) |
| Largest packaged asset | 98,304 B at the default 3,000 ms deadline and 32,768 B/s client rate. Preact: 4 files, 23,208 B served. Angular: 5 files, 97,952 B served, largest file 92,064 B. | [Web assets](web-assets.md), [end to end](web-e2e-native.md#packaging-both-examples) |
| Mbed TLS heap for three clients | 120,000 B, by a formula measured on `native_sim` | [HTTPS composition](https-composition.md) |
| Handshake stall | One silent client stops every client for up to 2 s, and can repeat it | [HTTPS composition](https-composition.md) |
| SSH clients that do not log in, on every slot | One makes room for a user at another address. From many addresses, or from the user's own, they can still delay the user, keep one out or end a login in progress. HTTPS is not affected. | [Room for a new client](ssh-wolf-provider.md#room-for-a-new-client) |
| TLS | TLS 1.3 only, `TLS_AES_128_GCM_SHA256`. Clients without TLS 1.3 cannot connect: Windows 10's SChannel, Java before 8u261, Android before 10 (by their published support, not tested). | [HTTPS composition](https-composition.md) |
| First connection on the Wolf profile | About 1 s late for a new connection in the first request, **unexplained**: [Issue #280](https://github.com/wonny-labs/crux/issues/280) | [HTTPS composition](https-composition.md) |

## Ties to Logging and System

These are limits of the current code that a product whose board has another UART or watchdog driver, or one that wants another log or watchdog arrangement, meets before anything else. Plan around the limits below.

- **Access needs Crux Logging.** `CONFIG_CRUX_ACCESS` refuses an image without `CONFIG_CRUX_LOGGING` (`zephyr/CMakeLists.txt:265-266`), because the security events write their records through it.
- **Logging has two shapes.** The second one shares the console's UART ([shared mode](cli-contract.md#console-and-logging-on-one-uart)). The default requires deferred mode with the UART backend, autostart and text output (`components/logging/ports/zephyr/CMakeLists.txt:8-13`) and refuses the other log backends, including RTT, network, file and semihost, and several other options (`CMakeLists.txt:15-25`). The binding accepts only the `native_sim` UART emulator or an enabled `nxp,lpuart` node, on any board, at 115200 baud, 8N1, no flow control (`components/logging/ports/zephyr/logging_binding.c`).
  Another UART driver stops the build with a failed assertion.
- **System needs one watchdog driver.** `native_sim`, or any board whose `crux-watchdog0` alias selects an enabled `nxp,imx-wdog` node; a node of another driver stops with `Crux System unsupported watchdog driver` (`components/system/ports/zephyr/system_binding.c`).
- **Status and Reboot need System.** `CONFIG_CRUX_MGMT_STATUS` and `CONFIG_CRUX_REBOOT` both state in their Kconfig help that they need Crux System (`zephyr/Kconfig`, `config CRUX_MGMT_STATUS` and `config CRUX_REBOOT`), and the configuration refuses an image without it (`zephyr/CMakeLists.txt`, the `CONFIG_CRUX_MGMT_STATUS` and `CONFIG_CRUX_REBOOT` blocks), so they inherit the System limits above.

## Routes

[`web/api/openapi.yaml`](../web/api/openapi.yaml) is the authority for paths, schemas and status codes. The table lists what Crux itself defines. Access classes: **public** needs no session, **session** needs a session and the service decides what it sees, and any other class is a permission string compared exactly by Access.

| Method and path | Access class | Source variable | Served by an image |
| --- | --- | --- | --- |
| `POST /api/v1/session` | public | `CRUX_WEB_SESSION_ROUTES` | Services image |
| `GET /api/v1/session/attempt/{id}` | public, needs `X-Crux-Request: 1` | `CRUX_WEB_SESSION_ROUTES` | Services image |
| `DELETE /api/v1/session` | session | `CRUX_WEB_SESSION_ROUTES` | Services image |
| `GET /api/v1/session/me` | session | `CRUX_WEB_SESSION_ROUTES` | Services image |
| `POST /api/v1/session/me/password` | session | `CRUX_WEB_SESSION_ROUTES` | Services image |
| `GET /api/v1/status` | session, filtered per item | `CRUX_WEB_MANAGEMENT_ROUTES` | Services image |
| `GET /api/v1/config`, `GET` and `PUT /api/v1/config/{name}` | session, per parameter | `CRUX_WEB_MANAGEMENT_ROUTES` | Services image |
| `POST /api/v1/config/save` | permission `config.save` | `CRUX_WEB_MANAGEMENT_ROUTES` | Services image. No save provider: it answers `202`, and the list then shows `"save":{"state":"failed","code":"not_supported"}`. |
| `GET` and `PUT /api/v1/network` | permissions `network.read`, `network.write` | `CRUX_WEB_MANAGEMENT_NETWORK_ROUTES` | Services image. A change answers `501`. |
| `GET` and `POST /api/v1/system/reboot` | permission `system.reboot` | `CRUX_WEB_MANAGEMENT_REBOOT_ROUTES` | **Only the RT1060 Mbed image**, not run |
| `GET /api/v1/events` | permission `events.read` | `CRUX_WEB_MANAGEMENT_EVENTS_ROUTES` | **Only the RT1060 Mbed image**, not run; Host tests in `tests/web/events` |
| One `GET` per packaged file, and `/` | public | `crux_web_assets` | Services image |

No route exists for the TLS certificate, file upload or download. The services image holds exactly the 12 component routes above plus the packaged folder: [services image](native-management-services.md#boot-order). The reviewed list is [`components/web/reviewed-routes.txt`](../components/web/reviewed-routes.txt).

**What a custom frontend must send.** A route that a product defines with `CRUX_WEB_ROUTE()` and a session class gets the session lookup on every method, and the `Origin` check, the CSRF token check and the idle refresh on every method but `GET`, from `crux_web_session_authenticate` of the session module. The frontend must:

| Send | Value | Why |
| --- | --- | --- |
| Cookies | `crux_session` (HttpOnly) and `XSRF-TOKEN`, both `Secure; SameSite=Strict`, set by the login | [Web session](web-session.md#rules) |
| Header `X-XSRF-TOKEN` | The `XSRF-TOKEN` cookie's value, unchanged: base64url with no `%` and no quotes | Angular's `HttpClient` decodes percent escapes, which the token rules make harmless |
| Header `Origin` | Added by the browser. Must equal the request's scheme, `://` and own `Host` exactly, unless the composition gives an exact list. | [Web session](web-session.md#rules) |
| Header `X-Crux-Request: 1` | On the login attempt poll | Rejected with `403 csrf_rejected` otherwise |
| Hash routing, no secrets in the bundle | The server has no deep-link fallback, and the bundle loads before login | [Web guide](../web/README.md#how-a-product-builds-its-own-interface-or-starts-from-an-example) |

## Errors and events

**Status and code.** The authority is the common forms table of the specification. `Retry-After` is `1` on every `503` that the core builds (`components/web/src/web_response.c`).

| Situation | Answer | Retry | Source |
| --- | --- | --- | --- |
| Malformed request, header dropped by the capture, `Transfer-Encoding: chunked`, a body on `GET` | `400 bad_request`, connection closed | No | [Web contract](web-contract.md#answering-early) |
| Field errors on an update | `400 invalid_field` with a field and a reason | No | [Management APIs](web-management-apis.md) |
| No valid session | `401 unauthorized` | Log in | [Web session](web-session.md) |
| No permission, a rejected CSRF token or `Origin`, a poll without `X-Crux-Request` | `403 permission_denied`, `csrf_rejected` or `origin_rejected` | No. A refused token or `Origin` with a session, or a login with a refused `Origin`, leaves a rate-limited `web.csrf_rejected` or `web.origin_rejected` event. | [Web session](web-session.md) |
| Unknown or hidden item | `404 not_found` | No | [Web contract](web-contract.md) |
| Body over the route's limit | `413 payload_too_large`, closed | No | [Web contract](web-contract.md#answering-early) |
| Login attempt inside a delay window | `429 retry_later` on the poll, with `Retry-After` | After `Retry-After`, with a new attempt | [Web session](web-session.md) |
| No provider for a network change | `501 not_supported` | No | [Network settings](network-settings-service.md) |
| No provider for a configuration save | `202` with `"state":"pending"`, then `GET /api/v1/config` shows `"save":{"state":"failed","code":"not_supported"}` | No | [Management APIs](web-management-apis.md) |
| Reboot refused by the application | `423 reboot_refused` | No | Specification |
| Busy, or not ready | `503 busy` or `not_ready`, with `Retry-After` | Yes | [Web contract](web-contract.md) |
| **Server-generated, before any Crux code**: no resource, wrong method, another client holds the path, malformed request, `Upgrade` | Plain `404`, `405`, `409` (no body, connection closed), `500`, `426`. No JSON and no security header. | `409`: on a new connection | [Web contract](web-contract.md#responses-from-the-server-declared) |
| A client that sends under 24 bytes | No answer until the inactivity timer | | [Web contract](web-contract.md#responses-from-the-server-declared) |
| SSH: no provider, no channel, a NULL command | Exit status 255, nothing read or written | | [Command line over SSH](cli-over-ssh.md) |
| SSH: a command the account may not see, or that is unknown | `unknown command`, exit status 127. A failed or denied command exits 1, and a usage or length error 2. | | [Command line over SSH](cli-over-ssh.md) |

**Events.** `C` is a change record, which is admitted while routine records are dropped. `R` is routine. Records have a stable identifier and counted loss, and nothing persists across a reset unless the image has the [file store](security-event-contract.md#file-store). The table lists the families that an image emits and the ones that are **missing**.

| Family | Identifiers | Emitted by | State |
| --- | --- | --- | --- |
| `access.*` | login success and failures, `delayed`, `login_busy`, `permission_denied`, `session_invalid`, `logout`, `session_expired`, account and key changes | Access | Real on `native_sim` |
| `credential.*` | state, slot, save, key generated and replaced, erased | Credential store | Real on `native_sim` |
| `config.*`, `network.*` | updated, rejected, saved, save failed; network changed, save failed, saved ignored | Services | Real on `native_sim` |
| `file.*`, `cli.*` | file created, removed, renamed, refused; `cli.line_rejected`, `cli.console_error` | File service, command line | Real on `native_sim` |
| `web.certificate_*` | replaced, rejected, unusable | TLS certificate model | Real on `native_sim` |
| `system.reboot_*` | requested, refused, failed | Reboot service | **Host, and a `native_sim` fixture that starts it and makes no request** |
| `web.csrf_rejected`, `web.origin_rejected` | A request with a session, refused for its CSRF token or its `Origin`, and a login refused for its `Origin` | Web session module, at most 3 of each kind in 60 s ([Issue #319](https://github.com/wonny-labs/crux/issues/319), [Web session](web-session.md#security-events-for-a-refused-csrf-token-or-origin)). A request with no session (`401`) and a poll without `X-Crux-Request` leave no event. | **Tested on the Host only**. An image links `web_session_security_events.c` with the session sources. |
| **`web.tls_failed`** | Defined | **Nothing emits it.** | Missing |
| `ssh.auth_limit`, `ssh.host_key_missing` | A connection ended at `max_auth_attempts`; the credential store could not supply the host key | SSH access adapter ([Issue #317](https://github.com/wonny-labs/crux/issues/317), [contract](security-event-contract.md#from-the-ssh-adapter-port)) | **Tested on the Host**. An image that selects `CONFIG_CRUX_SSH` compiles and links the same provider. `ssh.auth_limit` was also seen in the [template board run](component-readiness.md#template-board-run); no image run shows `ssh.host_key_missing`. A refusal before a callback is **reserved**: it leaves no event. |
| `update.*` | `requested`, `refused`, `failed`, `cancelled`, `confirmed`, `acknowledged`, `recovery_request`, `outcome`, `counter_corrupt`, `counter_io_error` and `boot_protection` | The [update commands](security-event-contract.md#from-the-update-commands); `counter_corrupt`, `counter_io_error` and, with `CONFIG_CRUX_UPDATE_AGENT_BOOT_PROTECTION`, `boot_protection` from the [update agent](security-event-contract.md#from-the-update-agent-port); with `CONFIG_CRUX_FRAMEWORK_UPDATE`, `outcome` from the framework at a start; `confirmed` and `failed` also from its [health check of a new image](framework/capabilities.md#health-check-of-a-new-image), with no user | Tested on the Host. The `native_sim` scenario `tests/framework/update` also checks `outcome`, `acknowledged` and `confirmed` in a framework image |
| File operations refused with no identifier | | | [Issue #270](https://github.com/wonny-labs/crux/issues/270) |

The authority is the [identifier table](security-event-contract.md#what-exists).

## SSH

**Algorithms offered**, from `components/ssh/ports/zephyr/crux_ssh_wolf_provider.c` and confirmed by the OpenSSH cases of the [provider record](ssh-wolf-provider.md#results):

| Kind | Offered | Refused, and shown to be refused |
| --- | --- | --- |
| Key exchange | `curve25519-sha256`, `ecdh-sha2-nistp256`. `mlkem768x25519-sha256` only if built with `CRUX_SSH_WOLF_OFFER_MLKEM`, **off by default**. Strict key exchange is on. | `diffie-hellman` groups |
| Ciphers | `aes128-gcm@openssh.com`, `aes256-gcm@openssh.com`, `aes128-ctr`. No `chacha20-poly1305`. | `aes128-cbc`, `aes256-cbc`, `3des-cbc` |
| MAC | `hmac-sha2-256` | `hmac-sha1` |
| User keys | `ssh-ed25519`, `ecdsa-sha2-nistp256` (P-256 only). **No RSA**, by decision. | `ssh-rsa` and `rsa-sha2-256` (refused by OpenSSH in the cases), P-384 and P-521 (refused by the Host wire checks). Access accepts the same two types and refuses a P-384 or P-521 key as `INVALID_ARGUMENT` ([Issue #316](https://github.com/wonny-labs/crux/issues/316), [Access contract](access-contract.md#user-key-types-issue-316)). |
| Host key | Ed25519 or ECDSA P-256 | |

The SSH clients and the browsers that ran against these images are in [clients that ran](secure-management-review.md#clients-that-ran) and [browsers](secure-management-review.md#browsers).

**Licence.** wolfSSL and wolfSSH are offered under GPL-3.0-or-later or a commercial licence. Check their terms before enabling the optional group: [product composition](product-composition.md). The Mbed profile without SSH avoids wolfSSL. SSH always needs it.

### Registering a user key

**An administrator can register SSH user keys with `account key add` and `account key remove` on the command line** ([contract](cli-contract.md#account-commands), [Issue #318](https://github.com/wonny-labs/crux/issues/318)). No web route registers keys. A product that registers keys itself, for example at manufacture or first boot, calls `crux_access_account_add_key` directly, and this section says how. Apart from the `account key add` command, only test code calls it today. The test composition's call is the example below.

| Question | Answer, from `components/access/include/crux/access.h`, `components/access/src/access_accounts.c` and the test composition |
| --- | --- |
| What does the product call? | `crux_access_account_add_key(session, user, key, key_length)`, and `crux_access_account_remove_key` to take a key away |
| With which session? | One that holds `access.manage` for another account's key. An account's own keys need `access.self` only, which every role holds, but a session under a forced password change is denied even that: it may only change the password and log out, so add a first account's key after that change or with an administrator session. The test composition adds keys for two accounts with an administrator session |
| What is the key? | An SSH public key blob, compared byte for byte, of type `ssh-ed25519` or `ecdsa-sha2-nistp256`: the wire-format blob that the base64 field of an OpenSSH public key line holds, not the text line. Access accepts only those two types ([Issue #316](https://github.com/wonny-labs/crux/issues/316)): a P-384 or P-521 blob is `INVALID_ARGUMENT`, because SSH never offers those curves. A stored key of such a type is [skipped and reported](access-contract.md#stored-keys-of-an-unsupported-type). The key is only checked for its form: SSH verifies the signature, so a key registered on an image without SSH is stored and unused. Any other type or form is also `INVALID_ARGUMENT`, and `CRUX_ACCESS_KEY_SIZE_MAX` (192 bytes by default, [Access contract](access-contract.md)) bounds the blob |
| What can come back? | `NOT_FOUND` (no such account), `ALREADY_EXISTS` (the account already lists this key), `NO_RESOURCES` (its key table is full), `INVALID_ARGUMENT`, and also `DENIED` (the session lacks the permission), `SESSION_INVALID`, `NOT_READY` (Access is not ready) and `STORE` (the save failed and the account is unchanged in RAM). A product handles `STORE` and `DENIED` in particular; the result enum in `access.h` is the full list. The test composition treats `ALREADY_EXISTS` as success, because a later boot on the same disk finds the key that the first boot added |
| What happens to sessions? | Adding a key leaves the account's sessions as they are. Removing a key ends the account's sessions |
| When? | After Access is ready and the account exists, before the SSH listener starts, in the composition's own code: [boot order](#boot-order) |

The product decides where its keys come from (a manufacturing step, a setup step, a file it reads) and how it holds them. Crux does not store them for the product: the keys live in the account store, which persists as that store does. On the RT1060-EVKB bench image the store is on a RAM disk, so keys do not survive a restart there.

The example is the function `crux_native_management_ssh_add_keys` in [`tests/native/management_composition/composition/crux_native_management_ssh.c`](../tests/native/management_composition/composition/crux_native_management_ssh.c): it decodes one key, given as hex in the test arguments (`-testargs key=...`), and adds it to each listed account with an administrator session. A product takes its key from its own source and passes the decoded blob. Treat it as a shape to follow, not as code to ship: it is test-only and refuses to build outside a declared `native_sim` test image.

## Factory reset

A factory reset returns a device to first-account setup, for example after a lost administrator password.
Crux gives the erase, and the product gives the trigger and the code that uses it.
A product on the framework needs no code of its own for the erase: it uses the command or the [reset input](framework/capabilities.md#factory-reset-by-a-physical-input) of the framework.

**Before you start:** the image has `CONFIG_CRUX_ACCESS` and `CONFIG_REBOOT`, and the composition code links `crux::credential_store_zephyr`.

1. Choose a trigger that proves physical access or an authenticated administrator:
   - a button held while the device starts, read before any network service or console starts; or
   - a command in the product's table with `CRUX_CLI_PERMISSION(CRUX_ACCESS_PERMISSION_MANAGE)`, so that only a session that holds `access.manage` sees and runs it.

   Never wire the reset to anything that needs no login on a serial line or the network.
2. Put the reset in the composition code:

   ```c
   #include <crux/credential_store_zephyr.h>
   #include <errno.h>
   #include <zephyr/fs/fs.h>
   #include <zephyr/sys/reboot.h>

   static bool removed(const char *path)
   {
       int result = fs_unlink(path);
       return result == 0 || result == -ENOENT;
   }

   bool product_factory_reset(void)
   {
       /* The temporary first: a reset in between leaves the settings file, never a temporary alone. */
       if (!removed(CONFIG_SETTINGS_FILE_PATH ".cmp") || !removed(CONFIG_SETTINGS_FILE_PATH) ||
           crux_credential_erase() != CRUX_CREDENTIAL_OK) {
           return false;
       }
       sys_reboot(SYS_REBOOT_COLD);
       return true;
   }
   ```

   The two removals are for a [Settings File](emmc-reliance-composition.md#selection) provider of Configuration; leave them out without one.
   Add the product's own data, such as files of the file service, according to the product's policy.
   Never erase the update agent's security counter store: it must survive a factory reset ([update agent contract](update-agent-contract.md#security-counter-check-g8)).
3. Call it at the right point:
   - **Button:** after `crux_security_event_init()`, the mount, the File bindings and `crux_credential_start()`, and before the settings are initialised (`crux_config_zephyr_init()` in `<crux/configuration_zephyr.h>`) and `crux_access_init()` ([boot order](#boot-order)).
   - **Command:** from the handler. Stop whatever saves settings first, because a save that runs after the removal writes the file again.
4. If it returns `false`, report the failure and repeat the reset. A power cut during the erase can leave a valid slot, so the old accounts come back until an erase returns `CRUX_CREDENTIAL_OK`.

**Result:** the device restarts with an empty store. First-account setup is open again, and the device has a new TLS key and certificate and a new SSH host key, so clients see a changed identity.
The erase does not prove that the medium forgot the old data ([credential store limits](credential-store.md#limits)).

`tests/native/management_module` runs the erase and the restart, and `tests/native/file_littlefs_blk` the removal of the settings files.
No Crux suite runs a button or a command trigger: test the one you wire.

### Account-only reset

The account-only reset recovers a device for **the same owner**, for example after every administrator password is lost, without changing what clients trust.
`crux_credential_erase_accounts()` removes every account, password hash, role and SSH user key, and keeps the TLS key, the TLS certificate, whether self-signed or installed, and the SSH host key.

Use the full reset above, never this one, when the device changes owner, is resold or is decommissioned: the kept private keys are as readable as the rest of the store to anyone who can read the medium and the chip ID ([credential store](credential-store.md)), so a previous owner who copied the medium could impersonate the device.
After the full reset, prepare the device again.

The steps are those of the factory reset, with `crux_credential_erase_accounts()` in place of `crux_credential_erase()`, and the same rule for the trigger. Keep or remove the settings and files according to the product's policy.

| Result | What to do |
| --- | --- |
| `CRUX_CREDENTIAL_OK` | Restart. The store is valid with no accounts, first-account setup is open, and the TLS and SSH fingerprints are unchanged. |
| `CRUX_CREDENTIAL_ERR_STORE` or `_ERR_ENTROPY` | Restart, then repeat. If the accounts still load after the restart, the erase did not happen. |
| `CRUX_CREDENTIAL_ERR_READ` or `_ERR_UNUSABLE` | The identity cannot be read to be kept. Use the full reset. |

`tests/native/management_module` runs the account-only reset and the restart on a disk of its own, and the restart checks the certificate fingerprint.

## Before you ship

<a id="security-assumptions"></a>
<a id="what-ci-covers"></a>
<a id="browsers"></a>
<a id="decided-and-open"></a>

1. Check each row of the [security assumptions](secure-management-review.md#security-assumptions-of-a-product-composition) against your image.
   The test certificate is one of them: see [Releasing a product, Before you ship](product-release.md#before-you-ship), item 2.
2. Read the [open items](secure-management-review.md#open-items) and the [threats with their residual risks](secure-management-review.md#threat-model-summary): each row can be a limit or a task for your product.
3. Check [what CI covers](secure-management-review.md#what-ci-covers) and test the rest on your own image and board.

## Where the evidence is

| Question | Document |
| --- | --- |
| The security model, the evidence for each part, the clients and browsers that ran, what CI covers and the open decisions, for a review | [Secure management review guide](secure-management-review.md) |
| What ran, and how | [Services image](native-management-services.md), [integrated image](ssh-integrated-image.md), [end to end](web-e2e-native.md) |
| What each component promises | The contracts linked in the first table |
| The API | [`web/api/openapi.yaml`](../web/api/openapi.yaml) |
| The capability inventory | [Architecture](architecture.md#current-capability-integration) |
