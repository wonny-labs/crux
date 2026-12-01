# Changelog

This file follows the idea of [Keep a Changelog](https://keepachangelog.com/). There is no release
yet and no tag, so everything below is unreleased: it is what the `main` branch contains. No image built
from `main` has been shown on a board beyond boot log lines of `base` across resets (see
`docs/findings/base-reset-buttons.md`); the other board record is of the `net` image, which `main` does not build
(`docs/findings/s2-first-board-run.md`). Entries below the first section name the build configurations by their
earlier step ids, S0 to S6.

## Unreleased

### Board reset buttons

- [Board bring-up](docs/board-bring-up.md#reset-buttons) says which reset button of the RT1060-EVKB keeps the retained
  boot record (issue 138).
- A [finding](docs/findings/base-reset-buttons.md) records what one board showed (issue 137), and the pages that said
  that no `base` image had run on a board now say what that record covers.
- Documents and the tests that pin their text only; no compatibility effect.

### Public names

- Breaking: the framework's public names move to the tag `fwk` inside the Crux namespace (issue 140), with no
  compatibility alias. A product changes its sources, Kconfig fragments, overlays and CMake file as the table says,
  then moves its framework pin. The repository, the Zephyr module and `CONFIG_ZEPHYR_CRUX_CONTROLLER_MODULE`, the
  TLS certificate common name `crux-controller`, the REST paths, the command line commands and the web page title
  keep their names. `crux::fwk` is a CMake alias target, not a C++ namespace.

  | Kind | Old | New |
  |---|---|---|
  | Headers | `<controller/framework.h>`, `<controller/framework_management.h>`, `<controller/framework_test.h>`, `<controller/version.h>` | `<crux/fwk/framework.h>`, `<crux/fwk/framework_management.h>`, `<crux/fwk/framework_test.h>`, `<crux/fwk/version.h>` |
  | CMake | `controller::framework`, `controller_framework_image()`, `controller_framework_api`, library `controller_framework` | `crux::fwk`, `crux_fwk_image()`, `crux_fwk_api`, library `crux_fwk` |
  | Start function | `controller_framework_start()`, `controller_framework_status_t`, `CONTROLLER_FRAMEWORK_OK`, `CONTROLLER_FRAMEWORK_ERR_*` | `crux_fwk_start()`, `crux_fwk_status_t`, `CRUX_FWK_OK`, `CRUX_FWK_ERR_*` |
  | Application interface | `controller_app_t`, `controller_app_*()`, `controller_app_*_t`, `CONTROLLER_APP_*` | `crux_fwk_app_t`, `crux_fwk_app_*()`, `crux_fwk_app_*_t`, `CRUX_FWK_APP_*` |
  | Read-only views | `controller_framework_state_t`, `controller_framework_service_t`, `controller_framework_health_t`, `CONTROLLER_FRAMEWORK_STATE_*`, `CONTROLLER_FRAMEWORK_SERVICE_*`, `CONTROLLER_FRAMEWORK_HEALTH_*` | `crux_fwk_state_t`, `crux_fwk_service_t`, `crux_fwk_health_t`, `CRUX_FWK_STATE_*`, `CRUX_FWK_SERVICE_*`, `CRUX_FWK_HEALTH_*` |
  | Fault injection (`native_sim`) | `controller_framework_inject()`, `controller_framework_fault_t`, `CONTROLLER_FRAMEWORK_FAULT_*` | `crux_fwk_inject()`, `crux_fwk_fault_t`, `CRUX_FWK_FAULT_*` |
  | Version macros | `CONTROLLER_VERSION_*` | `CRUX_FWK_VERSION_*` |
  | Kconfig | `CONFIG_CRUX_CONTROLLER_FRAMEWORK`, `CONFIG_CRUX_CONTROLLER_FRAMEWORK_*`, `CONFIG_CRUX_CONTROLLER_*` (not Crux's own `CONFIG_CRUX_CONTROLLER_M3`) | `CONFIG_CRUX_FWK`, `CONFIG_CRUX_FWK_*`, `CONFIG_CRUX_FWK_*` |
  | Devicetree | `controller_storage: controller-storage`, `controller_retained`, `controller_retained_ram` | `crux_fwk_storage: crux-fwk-storage`, `crux_fwk_retained`, `crux_fwk_retained_ram` |
  | Status items | `controller.state`, `controller.application`, `controller.safe_mode`, `controller.boot_counter`, `controller.boot`, `controller.watchdog`, `controller.last_fault`, `controller.stack_min`, `controller.health.*`, `controller.certificate` | `device.state`, `device.application`, `device.safe_mode`, `device.boot_counter`, `device.boot`, `device.watchdog`, `device.last_fault`, `device.stack_min`, `device.health.*`, `device.certificate` |
  | Security events | `controller.factory_reset`, `controller.safe_mode`, `controller.time_step` | `device.factory_reset`, `device.safe_mode`, `device.time_step` |
  | Twister ids and tag of `tests/framework` | `controller.framework.native_sim.*`, tag `controller` | `crux_fwk.native_sim.*`, tag `crux_fwk` |

  The framework's internal functions with external linkage also start with `crux_fwk_` (for example
  `crux_fwk_recovery_boot()` and `crux_fwk_time_sync_start()`). Six internal families use a shorter module word
  (`crux_fwk_contract_`, `crux_fwk_control_app_`, `crux_fwk_mgmt_`, `crux_fwk_progress_`, `crux_fwk_supv_port_`,
  `crux_fwk_supv_compose_`), so that every external name is distinct in its first 31 characters and at most 40
  characters long. The names follow the tag `fwk` of the Crux naming registry. No data stored on a device changes: certificates
  already made keep their common name, the retained region holds a format byte, the image identity and startup step or channel names, none of which
  this change renames, and security events are not stored yet.
  The image identity of health supervision hashes the resolved configuration, so the new Kconfig names alone give a
  new identity, and the first boot of an updated image counts as a new image, as after any update.
  `tests/tooling/test_framework_names.py` fails when an old name returns outside this file and the records.

### Documentation

- The README, the architecture, controller framework and glossary pages, CONTRIBUTING and the help and header comments of the framework say "device" where they said "networked controller".
  The identity sentence calls the repository a controller framework; the template folder is unchanged.
  Wording only, with no compatibility effect.
- SECURITY.md: a vulnerability with no fix on day 90 is published on day 90 with its mitigations. Where GitHub
  private vulnerability reporting is not used, the private channel is a Jira issue with a restricted security level.
  A reporter without Jira access who does not see the GitHub option tells the repository owner, with no technical detail, and sends technical details only after the maintainers confirm how to share them.
  In the Jira channel, the advisory is published with the release notes, or on day 90 on its own when no release is published, where releases are published.
  The advisory template has a timeline field for each case.
- SECURITY.md and the native setup page name their sources: the GitHub Actions workflows build the framework and no Jenkins run is recorded, and `west update` fetches Crux from the `crux` remote of `west.yml`.
- Troubleshooting and the Dev Container reference say that the organisation CA can be PEM or DER where it goes into `.devcontainer/certs/`.
- README, roadmap and RELEASE say that no Jenkins run is recorded and that the GitHub workflows are the CI that runs.
- CONTRIBUTING: the draft pull request tier rule applies on GitHub; every Jenkins change request runs `full`.
- Jenkinsfile.example: the dockerfile agents build the image with `CRUX_JLINK=0`.
- The certificate wording in Getting started, the Tutorial and Board bring-up says PEM or DER.
- Twister: the folder that a `-T` path is relative to is named in the Tutorial and in Troubleshooting.

### Controller framework

- The `base build` job reports the line coverage of the `native_sim` scenarios of `tests/framework` in its job
  summary (check `native-sim-coverage`): a second Twister run with `--coverage` and gcovr 8.3, in the full and
  nightly tiers, report only and without a threshold. The run of `base-native-sim` stays without instrumentation.
  Compatibility: no change to a product; the `base build` job takes longer.
- A host test, `tests/host/test_recovery.c`, runs `framework/src/recovery.c` against a fake retained port, so the
  host tests, the host coverage gate and the host clang-tidy analysis now include it. `tests/host/fakes/crux/system.h`
  gives the six reset cause flags of Crux's `<crux/system.h>` that `recovery.c` checks. Compatibility: no change
  to a product.
- Criterion 34: the application scenario shows that a read-only session's update of a parameter it may read and
  not write (`PUT /api/v1/config/fixture.period`) answers 403 `permission_denied` and leaves the value unchanged.
  The criterion now names this case: a permission that a session-class route checks in its handler.
- The repository builds the base image and `minimal` only (specification 8.1, decision D8). The build
  configurations `workload`, `net`, `file`, `system`, `sntp` and `management` are removed, with their sources
  (`workload/`, `app/os/`, the sources of `app/src` other than `main.c` and `composition.c`), fragments, the
  overlays `file` and `system`, `framework/configurations.cmake`, the options of `app/Kconfig`, the scenarios of
  `tests/native_sim` and `tests/native_sim_mbed`, the host tests of the workload, the TCP exchange and the system
  policy, their CI jobs, Jenkins stages, `Budget` rows and limits, and their tooling tests. Their framework cases
  run in `tests/framework`; the board files `net.overlay`, `management.overlay` and `retained.overlay` stay for
  the base image. The release dry run, the rebuild comparison, the nightly build against Crux `main`, the pin
  evidence and the Dev container job build the base image, each switching the Mbed TLS group on after the project
  list check. The boundary rule of `app/src` narrows to ISO C, public Crux headers and the interface headers (no
  Sockets profile, no header of `framework/src`, no composition interface), and the rules of `workload/`,
  `app/compose` and `app/os` go. `scripts/build-board.sh` and the VS Code task offer `base` (the default) and
  `minimal`. The coverage gate over the host-built sources, which no longer include the workload and the removed
  `app/src` sources, was measured again (decision M4): 96.9 percent (973 of 1004 lines) at `ff68a3d`, so it
  stays at 96 percent, the total rounded down. The image identity of health supervision hashes the
  configuration without its comment lines and with the west workspace directory written as `WEST_TOPDIR` in its
  values (`budgets/collect.py`), so the base image is the same when built at another path. The `firmware_identity`
  of the release manifest, the rebuild comparison and the `Budget` measurement is `crux-firmware-identity-v2`
  (RELEASE.md, "Firmware identity"): Crux's v1 with that configuration hash, so it is also the same at another
  path, and each record names it in `firmware_identity_algorithm`. The release triage
  covers a match of a package that has no purl, CPE or version through its exact SPDX package name
  (`release/check_triage.py`, RELEASE.md), and records the npm advisory GHSA-wxfj-84xf-7gxv against the
  TF-PSA-Crypto target `utilities` as not affected. Compatibility:
  breaking for anyone who built a removed configuration. A release manifest without
  `firmware_identity_algorithm` (v1) no longer passes `release/check_bundle.py` or `release/rebuild_compare.py`,
  and its identity differs from the v2 value of the same build. The 32-bit image identifier with which the boot record
  detects a new image changes, so the first boot over a region an earlier image wrote counts as a new image once;
  the framework's public interface does not change. No image built from `main` has run on a board.
- Three `native_sim` scenarios in `tests/framework` that build the framework from the module and reach it
  through its start function, so that the framework tests of the `sntp`, `file` and `management`
  configurations also exist for the base composition: `time_sync` (the framework's own thread against a UDP
  responder on loopback: a kiss-o'-death, a late answer and answers outside the range set nothing, then the
  first answer, an answer within the threshold, a correction, a refused large step, the re-synchronisation
  and a clock that goes stale, in one image), `storage_port` (two images: a blank volume without the
  formatting service stays unformatted, and a regular file where a store directory goes keeps its bytes while
  the framework adds only the directory `secure-b`; each fails the storage step, leaves File not ready, and the
  start goes on without web management) and
  `management_listener` (the registered certificate is the one the listener presents to a verifying client
  over the TLS 1.3 suite, a client with only a TLS 1.2 suite is refused, plain HTTP gets no HTTP answer, the page files carry their type and content policy, and an attempt poll
  without the request header answers 403 `csrf_rejected`). Compatibility: tests only; no public interface,
  build option, check or behaviour changes.
- Checks for criteria 30, 39 and 41 (specification section 8.4):
  - `board-name-check` (Boundary job, `scripts/check_board_names.py`) fails when a C source or header of the
    framework module (`framework/`, `zephyr/`), the application interface (`include/`) or the base image names a
    board or an SoC. The base image's files are the sources that `app/CMakeLists.txt` adds outside every block
    or in the branch of `if(CONFIG_CRUX_CONTROLLER_FRAMEWORK)`, and the local headers they include
    unconditionally. Board files, Kconfig, CMake and the application template are outside. The check is
    lexical, over a list of board and SoC names, and treats `native_sim` as the simulation target, not as a
    board.
  - `base-tls-policy` (base build job, `scripts/check_tls_policy.py`) reads the resolved `.config` of the base
    image's board build. It fails on a protocol other than TLS 1.2, TLS 1.3 or DTLS 1.2, on a TLS 1.2 key
    exchange other than ECDHE (with ECDSA, RSA or a pre-shared key), on CBC with TLS 1.2, on a cipher suite
    symbol other than an ECDHE suite with authenticated encryption or a TLS 1.3 suite, on the TLS 1.3 key
    exchange mode with a pre-shared key alone (no ephemeral key exchange), on an unknown symbol of these
    families, and on a configuration file that Kconfig does not describe. The TLS 1.3 modes ephemeral and
    pre-shared key with ephemeral pass. `app/conf/base.conf` states the key type of the device identity,
    ECDSA P-256, and the check requires the PSA options that the type needs.
  - `host-coverage` now fails below 96 percent total line coverage of the host tests: the total on `main` at
    `d882f7ad` (96.6 percent), rounded down.
- Base scenario (`tests/framework/base`), specification criteria 26, 29 and 34: the first account logs in
  over HTTPS through web management; every registered serial command is typed at the login prompt before and
  after the first account exists, each is refused, and the volume (device identity and accounts) is unchanged;
  the administrator's help must list exactly the commands that the scenario types. An account of the read-only
  role, made through Crux Access as the application and storage scenarios make theirs, sees only the commands
  its role permits, every other registered command is refused as unknown with the volume unchanged, and
  `POST /api/v1/config/save`, the one route of the image whose access class names a permission, answers 403.
  The scenario has 17 cases, and the CI report check counts 17. Tooling tests keep the typed lists equal to the
  framework's command tables, Crux's built-in commands and the two roles. Compatibility: tests and one CI check
  only; no public interface, build option or behaviour changes.
- Design pages: neutral identifiers and names, with unchanged requirements and criteria. Product Ready
  criteria are RDY1 to RDY9, security requirements SEC1 to SEC9, portability requirements PORT1 to PORT3 and
  data minimisation MIN1; delivery stages are named, not numbered; section 8.3 is "Readiness levels"; Crux
  references are to the pin, without other commit ids or issue numbers. Crux line references and the path of
  the system health design document are moved to the pin. Facts of gaps C6 and C12 are corrected for the
  shared console mode and the `native_sim` PTY log UART. The comments in `app/conf/base.conf` and in the
  template's RT1060-EVKB board configuration name requirement SEC6.
- Delivery stage 4, framework completion (specification sections 4.1, 4.3, 5.3, 5.4 and 5.5):
  - The TLS certificate module starts in startup step 4, right after Access and before the application's
    `init`; a refusal still turns only web management off. The new status item `controller.certificate` says
    whether the certificate was stored, made at boot, refused or not started. **Breaking:**
    `CONFIG_CRUX_CONTROLLER_APP_STATUS_ITEMS` now allows at most 15 items, because the framework uses 17 of the 32
    that Crux holds.
  - Each Crux service thread that the framework starts (the security event drain, the two web workers and the
    console) has its own task watchdog channel, fed from Crux's progress function; a thread that stops passing
    through its loop resets the device. New option `CONFIG_CRUX_CONTROLLER_SERVICE_RELOAD_MS` (default 20000).
    The framework reserves these channels, the supervisor holds 16, `CONFIG_TASK_WDT_CHANNELS` defaults to 12
    with the framework, and a smaller value fails the build.
  - The application data root has a byte limit that Crux File enforces, `CONFIG_CRUX_CONTROLLER_APP_ROOT_MAX_BYTES`
    (default 1 MiB, not measured), and a storage worker reports storage degraded while the root is full.
  - The serial command `factory reset` (permission `access.manage`) removes the files of the data root and the
    settings file, erases the accounts, keeps the device identity and restarts; a power cut before the erase
    leaves the accounts, and the operator repeats it.
  - The composition zone may include `<crux/service_priority_zephyr.h>` and `<crux/credential_store_zephyr.h>`,
    two boundary changes accepted inside delivery stage 4 and reviewed with it.
  - The scenario `storage` runs on LittleFS over the flash simulator, which keeps the volume across restarts: the size limit, the factory reset with a
    power cut and failed logins on both interfaces. The scenario `recovery` adds an expiry of the web session
    worker's channel.
  - The portable core has the health verdict and the trial deadline of a test image (`framework/src/image_trial.c`,
    host tests of criterion 25); no image calls it until Crux has an image state provider (gap C10). Host fuzz
    targets for the retained-record decode and the management text parsers run in the nightly tier (check
    `host-fuzz`).
  - Not done: configuration saving and removing an application parameter, whose Crux changes are at the pin but
    not yet adopted by the framework (gaps C22 and C20); security event persistence, which waits for a Crux
    change (gap C17). Framework Complete is not declared while any of them is open.
  - Design pages: delivery stage 4 ends the interim states of gaps C5, C8 and C15 and the two factory reset
    states of C9; criterion 35 keeps the SBOM outside GitHub, tied to the release by `spdx_hashes`; criterion 41
    fuzzes the retained-record decode and the management text parsers (the parameter table is C data that Crux's
    configuration service validates at start; Crux fuzzes the configuration update body and the routes that check
    values against it, and the table validation has no fuzz target of its own);
    criterion 42 checks that the stored certificate and the device identity are kept. Criterion 46 and the
    session expiry and wall-time step events of criterion 44 are follow-ups. The factory reset race that fails
    safe is accepted, and formatting a blank volume is a deviation from D11 until device preparation exists.
- The application template (delivery stage 4, specification section 7.5): `template/` is the folder that a
  product team copies once to start a product repository. Its `west.yml` imports the framework, and with it
  Crux, at the full commit that `scripts/pin_framework.py` writes, and records that commit as
  `template-revision`; later template changes never reach a copy. `app/` has `main()` with a descriptor of the
  four entries, a development `prj.conf`, board files for `native_sim` and the RT1060-EVKB, and a Twister test.
  The boundary check covers the folder, and `scripts/check_template.py` checks its build files and paths for
  every change. A nightly job builds, runs and tests a copy on `native_sim` and runs the README joining steps
  against local repositories; the nightly part of the base job builds the copy for the RT1060-EVKB.
- The application interface (delivery stage 3, specification sections 3 and 4). **Breaking:**
  `controller_framework_start()` takes the product's descriptor, `const controller_app_t *`, or `NULL` for no
  application (the base image passes `NULL`). The descriptor has four mandatory entries (`init`, `start`,
  `stop`, `safe_state`); one framework thread calls them, and the supervisor calls `safe_state` before a
  reset. The context registers task watchdog channels, status items and a parameter table
  (`<controller/framework_management.h>`, with the Crux types), and gives the data root (File root 3), the
  controller state, each service's health and the fault report. The management start is split around `init`,
  so the base image logs seven phases. New options: start prerequisites and runtime dependencies per service
  (none by default; one on a service that the build leaves out fails the build), the deadlines of `init` and
  `stop`, the application thread's stack and the most status items. New serial commands: `application stop`
  and `application start` (permission `system.reboot`). The status service shows each service's health. The
  newest operator stop or start replaces an older one that has not run yet. A planned reset through Crux
  Reboot stops a running application first and refuses later operator requests; while the startup steps of
  an image with an application run, Crux Reboot refuses a restart with the reason "Application startup has
  not ended". The interface is at the lowest stability tier.
- A refused TLS certificate start, such as `CRUX_TLS_CERTIFICATE_ERR_KEY_MISMATCH`, turns only web management
  off. The configuration and status services, the serial command line, the reboot thread and the start
  prerequisites behave as after a successful start (specification section 4.1). Boot 11 of the scenario
  `application` shows it on `native_sim`.
- A fixture application (`tests/framework/fixture`) and the scenarios `application` and `application_held` show
  the contract on `native_sim`; the boundary check covers the fixture tree, and clang-tidy also analyses the
  sources of the application scenario's `native_sim` compile database (`scripts/analyze_zephyr.py`).
- The repository is a controller framework for products built on Crux: a Zephyr module (`zephyr/module.yml`)
  that one Kconfig symbol, `CRUX_CONTROLLER_FRAMEWORK`, turns on, with a base image. The role section of
  `CONTRIBUTING.md` and the glossary entry "Product" say so; "product" now means a firmware repository outside
  this one, in Crux's sense.
- The framework's start function, `controller_framework_start()` in `<controller/framework.h>`, runs a table
  of phases with the portable startup sequence of `framework/src/startup.c` (host tests in
  `tests/host/test_startup.c`): the clock, web management and time synchronisation, each logged with its result.
- The sources of time synchronisation, of the management policy and port, and of the composition zone move from
  `app/` to the module's trees `framework/src`, `framework/os` and `framework/compose`, and the web route files
  from `app/management/` to `framework/management/`. The configurations `sntp`, `file` and `management` build
  them from there (`framework/configurations.cmake` adds the sources, and `app/CMakeLists.txt` adds the
  composition zone `framework/compose`) and are otherwise unchanged.
- The build configuration `base` is the base image (`app/conf/base.conf`): the framework with web management
  and time synchronisation, on a RAM disk, with no application. The configuration of `app/prj.conf` alone is
  renamed `minimal`, with its CI job and `Budget` row. The `base build` job runs the scenario
  `tests/framework/base`, which builds the framework from the module on `native_sim`, then builds the image for
  the RT1060-EVKB; `budgets/limits.json` has a row for it with the placeholder margin.
- The boundary check covers the trees of the module (`include`, `framework/src`, `framework/compose`,
  `framework/os`), and a C source under `app/`, `framework/` or `include/` outside every checked tree fails.
- The base image starts the serial command line: the Crux serial console, with its login and its first-account
  setup, on LPUART3 of the RT1060-EVKB (alias `crux-serial0` in the board file), after web management. The
  service symbol is `CRUX_CONTROLLER_FRAMEWORK_CLI_SERIAL`, and `<crux/cli_zephyr.h>` joins the composition
  zone's allow-list. The `native_sim` scenario types the setup and a login into an emulated UART.
- The nightly job `product-integration` builds a fixture product (`tests/product_integration`) in a west workspace
  of its own, which imports this repository at the commit under test, and runs it on `native_sim`
  (`tests/product_integration/run.sh`, a job of `scheduled-main.yml` and a Jenkins stage).
- `bash scripts/run-native-sim.sh` builds and runs the base image on `native_sim` for use by hand, for
  development only: web management on the host's `127.0.0.1` port 8443, the serial command line on a
  pseudo-terminal, and the store in a host file (`docs/native-sim-interactive.md`). The `base` job runs the same
  configuration as the Twister scenario `controller.framework.native_sim.interactive`. Its build carries an interim copy of
  native_sim's offload driver (`tests/framework/interactive/nsos_rdhup.cmake`, a project-specific workaround) so
  that a client closing TLS without `close_notify` does not stop the image; no product build uses it.
- The framework has a version, `0.1.0-dev`: the next planned release with `-dev`, as Crux's `main` carries.
  `<controller/version.h>` is the only place it is kept, with Semantic Versioning macros
  (`CONTROLLER_VERSION_MAJOR` to `CONTROLLER_VERSION_STRING`), and `tests/tooling/test_version.py` fails when
  the parts and the string disagree. It is not an image version; no tag exists.
- The versioning and release rules are in [CONTRIBUTING.md](CONTRIBUTING.md#versions-releases-and-tags) and
  [RELEASE.md](RELEASE.md#versions). No compatibility effect.
- Health supervision (delivery stage 2): a boot record in a retained region of the base image, the reset cause
  read once, a supervisor thread that feeds the Crux watchdog only while each step meets its deadline, a fault
  record for a hang or fatal error, and a safe-mode boot after repeated faults. The serial commands `status`,
  `reboot`, `recovery clear` and `recovery exit` join the base image; the last three need the permission
  `system.reboot` and exist only in an image with Crux Reboot. Compatibility: additive; the administrator role
  gains `system.reboot`; no existing command, public interface or stored format changes. Verified on `native_sim` and by host tests only; nothing ran on a
  board, and the board check of the retained region is open.

### Capability names

- The step ids S0 to S6 are replaced by capability names: S0 `base`, S1 `workload`, S2 `net`, S3 `file`,
  S4 `system`, S5 `sntp` and S6 `management`. The fragments and overlays (`app/conf/<name>.conf`,
  `app/boards/<name>.overlay`), the product's Kconfig options (`CRUX_CONTROLLER_WORKLOAD` to
  `CRUX_CONTROLLER_MANAGEMENT`), the CI jobs (`net build` and so on), the `Budget` rows and jobs, the build
  directories, the `native_sim` scenario directories and Twister names (`controller.<name>.native_sim...`), the
  case variables (`FILE_CASE`, `SYSTEM_CASE`, `SNTP_CASE`), the tooling tests (`test_<name>.py`), the budget tool
  option (`--config`) and `docs/adding-a-capability.md` carry the new names. `docs/findings/README.md` maps each
  old id to its name, and the notes in `docs/findings/` and `docs/history/` keep the ids they were written with.
  No limit changes and no assertion is weakened. The `management` image reports the project version
  `crux-controller-management` instead of `crux-controller-s6`, and the firmware identity of each image changes
  with its Kconfig names.
- The documents are reworked by page type: the README is an entry page (capabilities, quick start, where to read
  next, one status line), and the board-run status, sizes and evidence links are on the roadmap and in the
  findings index.

### Dev Container and onboarding

- With `CRUX_JLINK=auto`, the image build downloads the J-Link version pinned in `.devcontainer/Dockerfile`
  (`CRUX_JLINK_SEGGER_VERSION`, `CRUX_JLINK_SEGGER_SHA256`) from SEGGER when no package is placed and no
  `CRUX_JLINK_URL` is set, as Crux's Dev Container does. A failed download or a SHA-256 mismatch installs nothing
  and builds without it, with a warning; `CRUX_JLINK=1` makes either an error. The `devcontainer` CI job sets
  `CRUX_JLINK=0`, so CI does not download the software or accept SEGGER's terms of use.
- One Dev Container instead of two: it mounts the USB bus of the host with a device cgroup rule, installs the
  SEGGER J-Link software from `.devcontainer/jlink/packages/` or from a hosted copy (`CRUX_JLINK_URL` with
  `CRUX_JLINK_DEB_SHA256`), and builds without it, with a warning, when neither is given. The optional board
  container (`.devcontainer/board/`) and `scripts/board-shell.sh` are removed; `scripts/dev-shell.sh` passes the USB
  bus itself.
- `scripts/bootstrap.sh` is the one entry that prepares a clone (`CRUX_BOOTSTRAP=host|zephyr|all`, `status`,
  `board-host`, `--keep-going`); the Dev Container runs it after it is created, as Crux's Dev Container does.
  `.devcontainer/setup.sh` and `.devcontainer/check-host.sh` keep their logic.
- `.vscode/` has the two Cortex-Debug profiles for the board, "Board: Flash and run to main" and "Board: Attach (no
  reset)", with the J-Link speed `auto`, and the tasks "Build firmware" and "Board: Build and flash". None has run
  on hardware.

### Build and manifest

- The west manifest imports `crux` at a pinned commit (`bf9a0bb1`, which contains the File
  composition interface `<crux/file_zephyr.h>`) and adds `picolibc` as a test-only project. A CI job
  checks the pins with `west crux-pins` and has a negative control that must fail.
- The `crux-pilot` pin moved from `37c92b18` to `dfd3ad7d`, which adds the public management headers
  and the simulated `native_sim` System watchdog. That commit did not contain the move of the crypto
  modules to the Zephyr v4.4-branch revisions; the next entry covers it. The Zephyr revision (v4.4.2) and
  the verified baseline are unchanged. The new Crux manifest adds one optional group, `crux-boot` (MCUboot), which stays off. No
  controller code adopts the new headers yet. The S2 firmware hash and the budget tables are in the
  pull request, because they come from CI.
- The `crux-pilot` pin moved from `dfd3ad7d` to `8e3737d2`, the squash commit of wonny-labs/crux-pilot#485,
  approved by the project owner on 16 November 2026. The range contains the move of the crypto modules
  (wonny-labs/crux-pilot#416): `mbedtls` is now Mbed TLS 4.1.1 plus 8 commits and `tf-psa-crypto` is
  TF-PSA-Crypto 1.1.1 plus 24 commits (as the dependency review of `crux-pilot` counts them), the revisions
  of Zephyr's v4.4-branch after v4.4.2. Both are in the optional group
  `crux-secure-management`, which stays off, so this repository does not fetch them; the Crux manifest
  differs from the previous pin only in those two revisions and the comment above them. The Zephyr revision (v4.4.2) and the verified
  baseline are unchanged. The pin now also holds `CONFIG_CRUX_PSA_THREADING` (Experimental, off by
  default), `<crux/cli_zephyr.h>` and an RT1060 management sample on the Mbed TLS profile. No controller
  code uses them yet. The S2 firmware hash and the budget tables are in the pull request, because they
  come from CI.
- The `crux-pilot` pin moved from `8e3737d2` to `cd66b9e5`, the squash commit of wonny-labs/crux-pilot#530.
  The Crux manifest is unchanged in this range, so the Zephyr revision (v4.4.2), the module revisions and
  the optional groups stay as they were. The range adds `CONFIG_CRUX_WEB_HEADER_DEADLINE_MS` (default
  10000, which step S6 keeps), makes `crux_web_start()` refuse a second start and a bind text that is no
  address, and adds `CONFIG_CRUX_FILE_POOL_SIZE` (default 4) and `CONFIG_CRUX_FILE_DIR_POOL_SIZE`
  (default 2). `app/conf/s6.conf` and the S3 and S6 `native_sim` fragments set
  `CONFIG_FS_FATFS_NUM_FILES=6`; the S3 board image keeps Zephyr's default of 4, which equals the pool of
  4. Zephyr's default `CONFIG_FS_FATFS_NUM_DIRS` of 4 covers the listing pool of 2, which the Crux build
  checks. For the header deadline the Crux web adapter compiles a copy of Zephyr's
  `http_server_core.c` patched at configure time in place of the original, so the S6 image links a
  patched server core and the configure step fails if the Zephyr source differs from the one the patch
  expects. wonny-labs/crux-pilot#530 removes Crux Queue (`<crux/queue.h>`, `CONFIG_CRUX_QUEUE`); this
  repository never used it, and the boundary check and the CI option checks still refuse both. No
  controller code changes. The S2 firmware hash and the budget tables are in the pull
  request, because they come from CI.
- The `crux-pilot` pin moved from `cd66b9e5` to `5fa99839`, the squash commit of wonny-labs/crux-pilot#532.
  The Crux manifest is unchanged in this range. #532 renames the Kconfig switch of the Crux module from
  `CONFIG_CRUX_PILOT_MODULE` to `CONFIG_CRUX_MODULE`, still on by default and without an alias, so the old
  name is an unknown symbol now. No file of this repository sets either name; the comment in
  `app/conf/s3.conf` and the tests that guard the switch name the new one. `ZEPHYR_CRUX_PILOT_MODULE_DIR`,
  which `app/management/*.cmake` read, is made by Zephyr from the module folder name and is not part of
  the rename. The range also holds a documentation change (#531). No controller code changes. The S2
  firmware hash and the budget tables are in the pull request, because they come from CI.
- The `crux-pilot` pin moved from `5fa99839` to `2c017f68`, the squash commit of wonny-labs/crux-pilot#536.
  The Crux manifest is unchanged in this range, and so are the public headers, the Kconfig files and the
  CMake helpers that this repository uses. wonny-labs/crux-pilot#534 sets `name: crux` in Crux's
  `zephyr/module.yml`, so Zephyr now makes `ZEPHYR_CRUX_MODULE_DIR` and `CONFIG_ZEPHYR_CRUX_MODULE`
  whatever the checkout folder is called, and no longer sets `ZEPHYR_CRUX_PILOT_MODULE_DIR`.
  `app/management/management.cmake` (the variable and its error text) and `app/management/entropy.cmake`
  read the new name, with no fallback to the old one. The west project and its folder keep the name
  `crux-pilot`. The range also renames the Crux CMake project (#533) and adds Zephyr-style samples, host
  samples in CTest and a first-hour guide (#536). The S2 firmware hash and the budget tables are in the
  pull request, because they come from CI.
- The `crux-pilot` pin moved from `2c017f68` to `1c4cf284`, the head of Crux `main` after its onboarding
  change (one board-ready Dev Container with `scripts/bootstrap.sh`, samples sorted by purpose, the controller
  sample removed from Crux, the Settings File selection that does not depend on Reliance Edge, the pin bot). The
  Crux manifest, the public headers and the module name are as before. No controller code changes; four comments in
  `app/conf/` and `app/boards/` name the moved Crux files and sample folders. The S2 firmware hash and the budget tables
  are in the pull request, because they come from CI.
- The `crux-pilot` pin moved from `1c4cf284` to `c5439c51`, the head of Crux `main` after two changes: the
  samples `time/clock_shell` and `file/write_read` are renamed `time/shell` and `file/basic`, and the Dev Container
  image build downloads the pinned J-Link package when none is given (CI and automated image builds pass
  `CRUX_JLINK=0`). The Crux manifest, the public headers and the module name are as before. No controller file named
  the renamed samples, and the J-Link installer and its pinned version already match Crux. The S2 firmware hash and
  the budget tables are in the pull request, because they come from CI.
- The `crux-pilot` pin moved from `c5439c51` to `ea16f99f`, the head of Crux `main` after changes to its documentation,
  Dev Container, VS Code files, `scripts/bootstrap.sh` and time shell sample, and the removal of the CMake status line
  `Crux Time realtime provider` from Crux's host Time build. The Crux manifest, the public headers and the module name
  are as before. No controller code changes.
- The `crux-pilot` pin moved from `ea16f99f` to `ce2eb313`, the head of Crux `main` after wonny-labs/crux-pilot#590,
  which changes Crux's `.clangd`, VS Code files, `CMakePresets.json` display names, two documentation pages,
  `scripts/bootstrap.sh`, `scripts/bootstrap-zephyr.sh` and their tests. The Crux manifest, the public headers, the
  component code and the module name are as before. No controller code changes.
- The `crux-pilot` pin moved from `ce2eb313` to `13c950bb`, the head of Crux `main` after its sample layout and version
  batch: the release version header `<crux/version.h>`, `zephyr/`, `linux/` and `common/` folders for each Crux
  sample, renamed sections of Crux's coding guidelines, shorter bootstrap and Dev Container guidance, and
  documentation, CI and test changes. The Crux manifest, the existing public headers, the Zephyr module, the board
  samples and the product template are as before. No controller code changes.
- The `crux-pilot` pin moved from `13c950bb` to `bd9efbc7`, the head of Crux `main` after its onboarding follow-ups:
  the first CMake configure in VS Code before the preset selection, the Windows step that turns off the Dev Containers
  Wayland socket mount, one-line bootstrap failure messages with a documentation pointer, and their tests. The Crux
  manifest, the public headers, the Zephyr module, the board samples and the product template are as before. No
  controller code changes.
- The `crux-pilot` pin moved from `bd9efbc7` to `62ed69f1`, the head of Crux `main` after its board-neutral Zephyr
  selection (wonny-labs/crux-pilot#601) and tiered CI (wonny-labs/crux-pilot#602). The File symbols
  `CRUX_FILE_FATFS_SDMMC`, `CRUX_FILE_FATFS_RAM_DISK` and `CRUX_FILE_FATFS_SDMMC_COMPILE_CHECK` replace the RT1060
  names, which stay as deprecated aliases, so `app/conf/file.conf` and `app/conf/management.conf` keep the old names
  and Zephyr's Kconfig prints a deprecation warning for them. Logging, Serial and System select their hardware by
  devicetree instead of by board or SoC name. The Crux manifest, the Zephyr revision, the public headers and the
  module name are as before. No controller code changes.
- The `crux-pilot` pin moved from `62ed69f1` to `05a50475`, the head of Crux `main` after its move to Zephyr v4.5.0
  (wonny-labs/crux-pilot#603), its CI sharding (#604), the fail-closed TCP initial sequence number (#605), LittleFS
  storage for products (#607) and the service-thread progress hook and shared console (#606). Zephyr's manifest moves
  `hal_nxp`, `cmsis_6`, `littlefs` and `fatfs`; `picolibc` keeps its revision. The `management` and `base` images,
  which have Zephyr's TCP with the RFC 6528 sequence number, now build Crux's copy of `tcp.c` that refuses a
  connection when the key or the hash fails. The new Crux features stay off here. The comment of
  `framework/os/time_sync_zephyr.c` now says what changed in Zephyr's SNTP library up to v4.5.0. Zephyr v4.5.0
  deprecates `CONFIG_MBEDTLS_SSL_MAX_CONTENT_LEN`, and the Twister build of the `management` scenario stops on that
  warning, so `app/conf/management.conf`, `app/conf/base.conf`, the `management` and `tests/framework/base`
  scenarios and the product-integration fixture set `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN` and
  `CONFIG_MBEDTLS_SSL_OUT_CONTENT_LEN` to the same 16384 instead. The `West pins` negative control pinned `littlefs` at a newer commit that is now the contract, so it
  pins the parent of the contract commit instead. No controller code or overlay changes.
- Crux's repository was renamed from `wonny-labs/crux-pilot` to `wonny-labs/crux`, and the west project is now
  `crux`, so west checks Crux out in `crux/`. The pinned commit and the Zephyr module name (`crux`) are as before.
  Scripts, CI, tests and documents use the new name; the local include check still accepts a Crux checkout folder named
  `crux-pilot` beside the repository. Earlier entries and findings keep the old name. An existing workspace needs
  `west update` once, then a pristine build (`-p always`); its `crux-pilot/` folder is no longer used. No controller
  code changes.
- The Crux pin moved from `05a50475` to `13301954`, the head of Crux `main` after the native PTY UART for
  Logging on `native_sim` (wonny-labs/crux#608), a documentation clean-up (#609), the byte limit of a File root
  (#610), a direct CI manifest for hardware modules (#611), the CI package sources (#612) and the account-only erase
  of the credential store with the `require_existing_identity` option of TLS certificate start (#613). The Crux
  manifest, the Zephyr revision and every module revision are as before. The new option is the last member of
  `crux_tls_certificate_options_t`, and false keeps the earlier behaviour; `framework/compose/management_start.c`
  sets the options with designated initialisers, so the option is false there. The other additions are new
  functions and accepted devicetree nodes that this repository does not use. No controller code, configuration or
  overlay changes.
- The Crux pin moved from `13301954` to `a70e20ea`, the head of Crux `main` after a description of a final check
  before a reboot reset (wonny-labs/crux#614), a reboot request that finds a pending job and now joins it inside the
  lock (#616), one `ci-gate` check for Crux's merge rule (#615), the rename inside Crux (#617, #618), a HAB signing
  test (#494), the update agent core (#620), the start of the Configuration provider as the composition interface
  `<crux/configuration_zephyr.h>` with `crux_config_service_disable()` (#619) and a planning document (#491). The
  Crux manifest changes only the folder of Crux itself; the Zephyr revision and every module revision are as
  before, and the update agent is not built here. The framework does not adopt the new interfaces yet: the interim
  states of gaps C20 and C22 stay in force, and Framework Complete is still not declared. The platform gaps page
  records both Crux changes as Resolved and moves its reboot line references to the new pin. No controller code,
  configuration or overlay changes.
- The Crux pin moved from `7bdd6e2b` to `bf9a0bb1`, a commit of Crux `main`, the merge of its family naming
  registry (wonny-labs/crux#646), which registers `fwk` as the tag of this repository. The range (#628 to #646)
  changes no Crux component, Zephyr module file, manifest or product template. Crux's
  `scripts/record-build-provenance.py` records `crux-firmware-identity-v2` (#633), the definition of RELEASE.md,
  and refuses a build whose `build_info.yml` names no west `topdir` or another workspace; `budgets/collect.py`
  gives the same values for the six shared vectors of Crux. The rest is Crux's own CI, tests and documents, and a
  check in its kit module template, which this repository does not use. The Zephyr revision and every module
  revision are as before. `scripts/crux-pin-hook` leaves the naming registry link of CONTRIBUTING.md alone, because
  it names the commit the registry was read at; the adapted `nsos_rdhup.cmake` and the Crux CI page link name the
  new pin after a comparison with it. Compatibility: the `provenance.json` of the release dry run holds v2, so its
  identity differs from one written at an earlier pin; the `firmware_identity` of the release manifest and of the
  `Budget` measurement keeps its definition. No controller code, configuration or overlay changes.
- The Crux pin moved from `cb0c0847` to `7bdd6e2b`, a commit of Crux `main`. The range adds SEGGER RTT for
  development images only: a fourth optional group, `crux-rtt` (project `segger`), which the Crux manifest filters
  out and which stays off here, and a Crux build rule that refuses RTT in an image without
  `CONFIG_CRUX_DEVELOPMENT_IMAGE`; no image here uses RTT. The rest is Crux's own CI, an SPDX 3.0 SBOM in its
  product template and its Dev Container CA install. The Zephyr revision and every other module revision are as
  before. The static check of `scripts/check_mbed_only.py` now fails a `west.yml` that switches on any of the
  four groups, and `docs/dependencies.md` lists `crux-rtt`. No controller code, configuration or overlay changes.
- The Crux pin moved from `a70e20ea` to `cb0c0847`, the head of Crux `main` after the Crux Dev Container
  installs `gcc-multilib` on amd64 for 32-bit `native_sim` and refuses partial DER certificates (wonny-labs/crux#621),
  and the Crux page and container scans skip ignored local files (#622). The seven commits change only the Crux
  Dev Container, its documents and its tests; the Crux manifest, the Zephyr revision and every module revision
  are as before. No controller code, configuration or overlay changes.
- The `crux-pilot` import blocks wolfSSL, wolfSSH and wolfPSA by name, so enabling the Mbed TLS group
  would activate Mbed TLS and TF-PSA-Crypto and no GPL stack (checked on the project list; no job
  enables the group or fetches with it on, and it stays off in every job).
  `scripts/check_mbed_only.py` checks the resolved project list, and the `West pins` job runs it with a
  negative control that must fail.
- A daily build against `crux-pilot` main (`.github/workflows/scheduled-main.yml`) reports pin
  mismatches and build failures in its job summary. It is information only: the pinned build stays
  the gate for pull requests, and the workflow publishes nothing.
- CI builds step S0 (the skeleton), S1 (Zephyr threads and a message queue in the `app/os` adapter zone, with Crux Time and Logging, on a
  synthetic workload),
  S2 (a TCP exchange over the Crux Sockets profile) and S3 (a configuration record in a file through
  Crux File, mounted by the composition zone, on a FatFs provider for microSD) for the NXP RT1060-EVKB Rev B with the Zephyr
  baseline gate required. S3 is built and never run on a board; S2 ran twice on a board.
- CI also builds step S4 (the reset cause and a single-owner watchdog through Crux System, with the
  workload's producer thread feeding it once for each pass that has cycles due) on the S1 base, and the Budget job has an S4 row
  against limits declared first. The product composes System with public means only: `<crux/system.h>`,
  the target `crux::system`, a Kconfig fragment and a devicetree alias, with no new zone and no change to
  the boundary lists. Its conservative defaults are in `docs/findings/s4-system-composition.md`. S4 is built
  and never run on a board.
- CI also builds step S5 (the Crux Time realtime clock set from an SNTP server, on the S2 network) and the Budget
  job has an S5 row against limits declared first. A low-priority thread queries one IPv4 server through the
  Zephyr SNTP library (called only in the adapter zone `app/os`, with `sntp_simple()`), and the product's
  policy (`app/src/time_sync_policy.c`, plain C) decides what an answer may do: it never sets for a failed,
  kiss-o'-death or out-of-range answer or when the clock snapshot cannot be read, sets any in-range answer while
  the clock is not synchronised, corrects a synchronised clock from the threshold up to the maximum step, and
  refuses a larger step once and marks synchronisation lost. A synchronised clock is marked not synchronised when
  its last confirming answer is older than the stale age (strictly), judged on a failed round. The glue
  `app/src/time_sync.c` is the only caller of the Crux Time authority. SNTP here is unauthenticated, the clock
  is stepped and not slewed, nothing persists time, and S5 is built and never run on a board. Defaults and
  limits are in `docs/findings/s5-time-synchronisation.md`.
- CI also builds step S6 (management over HTTPS on the S2 network) and the Budget job has an S6 row against limits
  declared first. The composition zone starts Crux Access, the credential store, the security events, the status and
  configuration services, the TLS certificate (made on the device at its first start and registered with Zephyr's
  TLS credentials) and the web server on Zephyr's HTTP server with Mbed TLS, in the order of
  `app/src/management_port.h`. The route sources of the session and management services are Crux's own, named by
  `app/management/management.cmake` and handed their private include directories by Crux's route function, so no
  build file here adds an include path. The packaged page, the reviewed route list, a RAM disk, the entropy rules of
  the board image and a `native_sim` scenario of ten cases in `tests/native_sim_mbed` come with it. The image has no
  account, so nobody can log in until a first-account console exists, and nothing persists across a reset. The Mbed
  TLS group `crux-secure-management` is switched on in the runners of the S6 job and the S6 Budget row only, after
  `scripts/check_mbed_only.py` has checked the project list, and stays off in `west.yml`. S6 is built and never run on
  a board, and the first CI run is the first build of this chain from outside `crux-pilot`: see
  `docs/findings/s6-https-management.md` for what is open. No firmware image of S0 to S5 changes.
- A `native_sim` scenario runs S1, one for S2 uses the test-only `picolibc`, and one for S3 runs the
  file through the simulator provider on a RAM disk. Host tests with and
  without sanitizers cover the portable workload core.
- The product integration fixture now sets `CONFIG_BUILD_OUTPUT_META`, and its build step checks for
  the option and `zephyr.meta`, so the nightly SBOM check passes. Compatibility: none.

### Boundary and budgets

- A boundary check (`scripts/check_boundary.py`) limits what `app/src` and `workload` include, and a
  composition zone, `app/compose`, is the one place that may include `<crux/file_zephyr.h>`. See
  `docs/composition-zone.md`.
- The workload runs its two threads and its queue through Zephyr calls in a second zone, `app/os`,
  behind a product-owned port header of `app/src`. The boundary check fails `app/src` and `app/os`
  on `<crux/thread.h>`, `<crux/sync.h>`, `<crux/queue.h>` and `<crux/serial.h>`. Not run on a board:
  the S2 comparison with the earlier runs is still to do.
- The adapter zone `app/os` may now include `<zephyr/net/sntp.h>`, the Zephyr SNTP library header,
  besides `<zephyr/kernel.h>`. Sockets stay off for the zone, and every other Zephyr header, the Zephyr
  and Crux Sockets profile socket headers included, still fails there. This allows the include only:
  the first SNTP code is step S5 below. See `docs/composition-zone.md`.
- The workload's build switch is the product's own Kconfig option `CRUX_CONTROLLER_S1`, not the Crux
  Thread provider. `app/Kconfig`, `app/CMakeLists.txt` and `app/src/composition.c` key on it, and no
  conf of the product or of the S1 scenario selects Crux Thread or Crux Queue any more. The worker
  stack size of each step is unchanged: 4096 bytes in S1 and S3, 8192 in S2. The S2 conf no longer sets
  `CONFIG_CRUX_THREAD_STACK_BYTES`, which no step defines now. Tooling tests pin the new wiring; the
  Zephyr builds and the budget jobs run in CI.
- Static resource use is collected and checked against declared limits (`budgets/`), with a
  step summary per step.
- Groundwork for a later step S6 (HTTPS management), which is not a step yet: the limits file declares a
  row `S6` equal to the `S5` row (the placeholder of 25 percent free in every region), before anything is
  measured and before any workflow uses it. `app/src/management_policy.[ch]` hold a strict IPv4 text check,
  the administrator and read-only role data, the session limits and a version text check, and
  `app/src/management_port.h` declares the product-owned port. They are built and tested on the host only:
  no firmware image changes, because no build file, option or configuration names them. The finding
  `docs/findings/s6-https-management-gaps.md` records the gaps found by reading, with what is not verified.
- The boundary check fails, with status 2 and a message, when none of its four trees exists under `--repo`
  (for example when it runs from the workspace directory). One absent tree is still skipped.
- Crux Queue left the boundary check and the CI option checks. The pinned Crux no longer publishes
  `<crux/queue.h>` or `CONFIG_CRUX_QUEUE`, so `FROZEN_CRUX_HEADERS` now holds `<crux/thread.h>`,
  `<crux/sync.h>` and `<crux/serial.h>`, and the S1, S4, S5, S6 and Dev container jobs no longer look for the
  symbol. An include of `<crux/queue.h>` still fails: with `--crux-root`, which CI passes, the boundary check
  refuses a name that Crux does not publish, and the product include check refuses it in every source. The
  pin entry under "Build and manifest" that says both checks "still refuse both" was true when written. No
  firmware image changes.

### Release tooling

- A release bundle of hashes and identities, its schema and a bundle check, a release dry run that
  publishes nothing and a rebuild comparison at another path (`release/`).
- The release dry run parses the SPDX files that `west spdx` writes (`release/parse_spdx.py`) and
  prints the package count of each document.
- The release manifest records the SHA-256 of each SPDX file (`spdx_hashes`, now required), and the
  bundle check recomputes the hashes with `--spdx-dir`. `release/assemble_bundle.py` now needs
  `--spdx-dir`.
- The release dry run fails on a known vulnerability of the release SBOM that has no triage record in
  `release/triage.openvex.json` (OpenVEX), or whose record has the status `affected` or
  `under_investigation` (`release/check_triage.py`, check `release-vulnerabilities`).
  `scripts/ci/match-vulnerabilities.sh --json` writes the Grype reports it reads.
- `release/triage.openvex.json` version 2 records the five FatFs matches of the pinned tree: CVE-2026-6682,
  -6683, -6686 and -6687 as `fixed`, and CVE-2026-6688 as `not_affected`
  (`vulnerable_code_not_present`).

### Documents

- The README introduces Crux Controller as a controller framework and application template, and summarises what it
  provides and its status.
  The table of build configurations and code to read moved to `docs/capabilities.md`, the statement of how Crux is
  consumed is in `docs/architecture.md` and the downstream check of Crux is in `CONTRIBUTING.md`.
  Compatibility: documents and their tests only; the README section "Capabilities" is now "What it provides", so a
  link to `#capabilities` of the README does not resolve.
- The board route checks the J-Link software before `lsusb`, which comes with it, and puts the root CA step before
  the first build of the Dev Container image; troubleshooting has a row for `lsusb: command not found`. A new
  section, "Time server on the bench", gives the host address, a chrony configuration and the steps that use the
  Windows Time service as the NTP server on Windows.
  Step 3 of the pin procedure names `firmware_identity_algorithm`.
- Status pages match the code at the current pin: the README states that the application interface is in the framework and links the application template; the roadmap describes the services that the base image composes, the five composition interfaces that the boundary check allows, and static sizes with a `base` row (it also names the operator commands and the four named `native_sim` scenarios); the dependencies page names the jobs that switch the Mbed TLS group on; the capabilities page has a `base` section; the documentation map lists the template; the glossary describes `base` and why `management` has no account; the controller framework page gives the current state of each capability and the commands that are available now.
- The documents follow the documentation guidelines of Crux: one type per page, current state only, one home for each fact, and the Crux page names and terms.
  `docs/first-hour.md` is renamed `docs/tutorial.md` and takes over the run steps of the Getting started quick start, so there is one path from a clone to the first build and run.
  `docs/try-on-native-sim.md` becomes the Getting started page: its "Quick start" is "Set up the Dev Container" with the host steps only, its term paragraph points at the glossary, and its dated "What has been checked" record moves to `docs/history/setup-checks.md`; "Why the evidence comes from CI" moves to `docs/architecture.md` and "What `native_sim` is" into the glossary entry for `native_sim`.
  Getting started then holds only the environment and the first command: the Dev Container details move to `docs/dev-container.md` (reference) and the route without the Dev Container to `docs/native-setup.md` (how-to), with a short section and the same check left on Getting started.
  The tutorial runs from a working Dev Container in three parts: host tests, the `native_sim` scenarios, and the board image with a board table.
  The README has the shape of the Crux README (what it is and for whom, what it provides, quick start, where to read next, status and limits, contributing, licence), `docs/README.md` is the documentation map with the type of each page, and the glossary defines workspace, Dev Container and host tests.
  "Dev Container" is written as Crux writes it.
  `docs/try-on-native-sim.md` is renamed `docs/getting-started.md`, with the paths in `CONTRIBUTING.md`, `scripts/` and `.devcontainer/`.
  No firmware image changes.
- The README is an entry point: the quick start points at `docs/first-hour.md`, a step table shows which code
  and which finding teach each Crux capability, the Crux guides at the pin are linked as the canonical place
  for building a product, and a task table replaces the timed reading path. `docs/README.md`,
  `docs/try-on-native-sim.md`, `docs/roadmap.md` and `docs/architecture.md` lose duplicated text; the failure list
  of the dev container lives only in `docs/troubleshooting.md`. Stale statements are corrected in
  `docs/adding-a-step.md` (the S4 job checks Crux Thread and Sync, not Queue), `docs/dependencies.md` and
  `docs/roadmap.md`. `docs/history/README.md` lists what was removed. No firmware image changes.
- `docs/first-hour.md`, linked at the top of the README and of `docs/README.md`: the short path for a new team
  member on Linux or WSL2, from a clone to one build, one `native_sim` run and the local checks in the dev
  container, with the times of the CI job. `docs/board-bring-up.md` is now a board route: the probe on WSL2 with
  usbipd, an optional board container (`.devcontainer/board/`, `scripts/board-shell.sh`) with the J-Link package
  from a file that you download yourself, a read-only compare of the flash, `west flash` and `west debug` with
  the J-Link runner, and a run record template. The route and the board container are untested on hardware,
  and the default dev container does not change.
- The section "A public repository" of `CONTRIBUTING.md` is now "Content rules", with the same rules, and
  `docs/reviewing.md` points at it. The maintained documents and the comments of `west.yml` state their facts
  without the pull request or issue number that brought them, `docs/first-change.md` clones from
  `<repository-url>`, and prose that is not about the hosting service says "the CI". The stale comment in
  `ci.yml` that said the pinned `crux-pilot` predates the product include check now says that the pin contains
  the same script with the same hash.
- Navigation and role pages: an index of every document with a path for each task and a reading time
  (`docs/README.md`), a tutorial from branch to pull request with a small host-test change
  (`docs/first-change.md`), a reviewer checklist (`docs/reviewing.md`) and a note for teams that keep a copy of the
  repository (`docs/team-copy.md`). The README says about 80 minutes for its five-page reading path and defines
  EVKB, SNTP, MDIO, SBOM, ztest, Twister and the review results where it first uses them. The glossary defines
  product, platform, composition, the product include check, `PASS`, `REVISE` and `ESCALATE`, and the files that
  need a reviewed change. `docs/adding-a-step.md` has one numbering scheme, moves the S5 and S6 retellings to an
  appendix, lists the licence line, format, clang-tidy and patch-style checks, and has a section on drivers and
  HAL. The index states the known limits of the checks and tests, which are not scheduled. No firmware image changes.
- Corrections of earlier entries, which were true when written and are not rewritten: the entries under "Build and manifest" about the `crux-pilot` pin and the Mbed TLS group ("no job enables the group", "stays off in every job", "no controller code uses them yet") describe the repository before step S6.
  Since S6, the `S6 build` job and the S6 `Budget` row switch the group on in their own runner, and `app/compose/management_start.c` uses the management headers.
  The "groundwork for a later step S6" entry under "Boundary and budgets" also predates S6: `management_policy` and `management_port.h` are now built into the S6 image.
  The documents `docs/dependencies.md`, `docs/try-on-native-sim.md`, `docs/roadmap.md`, `docs/glossary.md` and `docs/architecture.md` were corrected to match, and the try-on page now gives commands for Ubuntu 24.04 and WSL2.
- Clarification of the same kind: "the S2 comparison with the earlier runs is still to do", in the entry about the
  second zone `app/os` under "Boundary and budgets", means that the S2 image built with that zone has not run on
  a board. The two S2 board runs used an image built before the zone existed, so they are not a comparison with it.
- The documents now open with an audience statement and a reading order (`README.md`), define the roles
  "owner", "reviewer" and "operator" and the terms of the board runs (`docs/glossary.md`), index the findings
  (`docs/findings/README.md`), record the static size of each step (`docs/roadmap.md`), explain why Zephyr build
  evidence comes from CI (`docs/try-on-native-sim.md`) and document the second check of the `Boundary check` job
  (`docs/composition-zone.md`). The S4 and S5 findings record their CI results, the S5 and S6 notes no longer
  describe how the work was organised, and `docs/adding-a-step.md` no longer relies on Git history.
- The finding on the S2 board runs (`docs/findings/s2-first-board-run.md`) records a second run on
  12 November 2026 with the same S2 image on the same bench: the link, ping, S2 log and restore
  checks reproduced those of the first run. That is two runs on one bench; it shows no S2 timing,
  stack or resource use, and it is not qualification.
- The File binding finding and the S3 findings note (`docs/findings/`), the composition zone note, the README with the
  repository's role, and this changelog together with `SECURITY.md`, `RELEASE.md` and
  `docs/dependencies.md`.

### Security

- `SECURITY.md` states the response times (acknowledge in 5 working days, assess in 10 working days, fix or mitigate in 90 calendar days), coordinated disclosure through a private security advisory, and the CVE request by the maintainers.
  The maintainers publish the advisory, with its CVE identifier, together with the release that fixes the vulnerability, and no later than day 90.
  The 90 days count from receipt of the report and are extended only by agreement with the reporter.
  The advisory template is `docs/security-advisory-template.md`.
