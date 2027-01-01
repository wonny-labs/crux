# Architecture

This page explains how the framework is built, for a contributor who changes it: its source trees, its startup sequence, the code behind each part, how it consumes Crux, and its threads.
A product developer starts with the [framework overview](design/framework.md), which says what the framework gives a product and how a product joins it.

The [specification](design/framework-spec.md) holds the requirements and the rules that the code follows, and the [glossary](../glossary.md#product-platform-and-composition) the terms.
What exists is in the [roadmap](roadmap.md), the rules for a change are in [CONTRIBUTING.md](../../CONTRIBUTING.md#the-framework), and the CI jobs and the [source map](contributing.md#source-map) are on the page [Framework checks](contributing.md).

## Overview

The framework is an optional layer of the repository [`crux`](https://github.com/wonny-labs/crux).
Crux publishes components such as Time, Logging, a Sockets profile, File and System as public headers and CMake targets (`crux::time`, `crux::logging` and so on).
The framework takes those components the way an outside product would, through public headers, public targets and approved composition interfaces only, and it checks that rule in CI.
Where a product cannot reach something, the gap is written down as a *finding* instead of being worked around, so the framework also shows where the interfaces of Crux fall short (D12 of the [decision register](design/framework-spec.md#9-decision-register)).
It adds no interface to a Crux component; its own public headers are a framework interface ([ADR-0032](../decisions/0032-one-repository-for-crux-and-its-framework.md)).

The framework builds two images of `tests/framework/fixture/image/`, each for the board and in CI; the [glossary](../glossary.md#framework-and-build-configurations) defines both:

- `base`, the base image: the fragment `tests/framework/fixture/image/conf/base.conf` and the board overlays `net.overlay`, `management.overlay` and `retained.overlay`.
- `minimal`: a build check of Crux and Zephyr alone, the first build a new board must pass.

## Layers and zones

Source is split into the trees of the framework module (see [The framework](#the-framework))
and the `main()` of the image in `tests/framework/fixture/image/src`. A script, `scripts/framework/check_boundary.py`, reads every `#include` in each
tree and fails the CI job `Boundary check` when a tree includes something it may not. The exact lists
are in `scripts/framework/check_boundary.py` and are explained in [composition-zone.md](composition-zone.md);
this table is a summary of the lists on `main`.

```mermaid
flowchart TD
    APP["tests/framework/fixture/image/src<br/>main() of the image"]
    API["framework/include/<br/>crux/framework.h, crux/app.h"]
    CORE["framework/src<br/>portable core in plain C<br/>declares the port headers"]
    OS["framework/ports/zephyr<br/>adapter zone<br/>threads, SNTP, task watchdog, retained region"]
    COMP["framework/compose<br/>composition zone<br/>mount and bind File, start web management, the console and SSH"]
    CRUX["Crux public targets<br/>crux::time, logging, netif, file, system, reboot,<br/>access, config_service, mgmt_status, tls_certificate, cli;<br/>web: crux::web, web_session, web_management,<br/>credential_store, security_event;<br/>network_settings, file_service;<br/>composition: crux::file_zephyr, web_zephyr, cli_zephyr, ssh_zephyr,<br/>credential_store_zephyr, configuration_zephyr, service_priority_zephyr"]
    ZEPHYR["Zephyr kernel, file system and network"]
    APP -->|includes| API
    CORE -->|includes| API
    CORE -->|includes| CRUX
    OS -->|implements the port headers of| CORE
    COMP -->|implements the port headers of| CORE
    OS --> ZEPHYR
    COMP --> ZEPHYR
    COMP -->|composition interfaces| CRUX
```

The arrows from `framework/ports/zephyr` and `framework/compose` to `framework/src` mean that the zone implements a port header
that the core uses. The core calls the port and the zone implements it; the two are joined by the linker, and no
`#include` crosses the line the other way. A third directory of the module is not a zone, `framework/management`,
which holds build files and data for the web route table (see below).

| Tree | Role | May include | Fails on, among others |
|---|---|---|---|
| `tests/framework/fixture/image/src` | `main()` of the base image (calls the start function) and of `minimal` (reads the Crux Time clock). Plain C. | ISO C, public `<crux/NAME.h>` headers except the frozen three, its own tree, `<crux/framework*.h>` and `<crux/app*.h>` | any Zephyr header, the Sockets profile, the *frozen headers*, a header of `framework/src`, any `<crux/NAME_zephyr.h>` or `<crux/NAME_linux.h>` |
| `framework/src` | The portable core of the framework. Built for the image and for the host tests. | ISO C, public `<crux/NAME.h>` headers except the frozen three, its own tree, `<crux/framework*.h>` and `<crux/app*.h>` | any Zephyr header, the Sockets profile, a composition interface, a header of a zone |
| `framework/ports/zephyr` | The adapter zone of the module: the threads of the framework, the SNTP query and the health supervision, with Zephyr calls. | ISO C, public `<crux/NAME.h>` headers except the frozen three, `zephyr/kernel.h`, `zephyr/net/sntp.h`, the supervision headers of [composition-zone.md](composition-zone.md#the-supervision-headers-of-frameworkportszephyr), its own tree, header files (`.h`) of `framework/src` | the Sockets profile and other POSIX headers, any composition interface, every other Zephyr header, vendor headers, the frozen three |
| `framework/compose` | The composition zone of the module. The one place that mounts a file system and binds it to Crux File, starts HTTPS management with the Web composition interface and registers its TLS material, and starts the serial command line and, as a build option, SSH. | ISO C, public `<crux/NAME.h>` headers, the composition interfaces of `COMPOSITION_CRUX_HEADERS` ([composition zone](composition-zone.md)), `zephyr/fs/fs.h`, `zephyr/devicetree.h`, `zephyr/net/tls_credentials.h`, its own tree, header files (`.h`) of `framework/src` | the Sockets profile, Crux private or port headers, every other Zephyr header, vendor headers |

Points that the table cannot carry:

- **Why zones exist.** Portable code should name no provider and no Zephyr facility, so that its
  behaviour stays plain C that a host test can run. Something has to call Zephyr, though. A zone is a
  directory where one narrow kind of Zephyr or composition use is allowed, with an exact allow-list
  and a reason for each entry. Without zones, either the core would grow Zephyr includes or a
  capability such as File could not be composed at all. There is no per-file exception.
- **The allow-lists are exact.** `FRAMEWORK_OS_ZEPHYR_HEADERS` and `COMPOSITION_ZEPHYR_HEADERS` in
  `scripts/framework/check_boundary.py` are sets of names with no wildcards. Changing one is a change of the script,
  of `tests/framework/tooling/test_boundary.py` and of [composition-zone.md](composition-zone.md) in one reviewed
  pull request.
- **`zephyr/net/sntp.h` is allowed in the adapter zone `framework/ports/zephyr`, and one source includes it:
  `framework/ports/zephyr/time_sync_zephyr.c`.** That file calls the Zephyr SNTP library's string-based
  `sntp_simple()` and nothing else of it, so it includes no socket header.
- **The frozen-header rule covers every tree but `framework/compose`.** `<crux/thread.h>`, `<crux/sync.h>` and
  `<crux/serial.h>` are public Crux headers, and the framework does not use them: threads come
  from Zephyr in `framework/ports/zephyr`. The check keeps that from being undone silently. `<crux/queue.h>` is not a published Crux header, so the check refuses it as an unknown name, not as a frozen
  header.
- **The check reads includes only.** It cannot see include paths that CMake adds, so no build file here
  adds one, and `tests/framework/tooling` checks that. An include whose operand is a macro fails, because it cannot
  be checked.
- **Built with warnings as errors.** The module builds the sources of `framework/src`, `framework/ports/zephyr` and
  `framework/compose` with `-Wall -Wextra -Werror`; `framework/compose` is a static library, the only target that links
  the composition interfaces, with one exception: `crux::cli_zephyr` is also linked to `crux_framework`, for the record of
  the framework's commands, and to the target of a product that compiles a record file
  ([composition zone](composition-zone.md)).

## The framework

The framework is described to Zephyr by `zephyr/module.yml`, `framework/Kconfig` and `framework/CMakeLists.txt`.
Each service has a Kconfig switch (`CRUX_FRAMEWORK_ACCESS`, `CRUX_FRAMEWORK_MANAGEMENT`, `CRUX_FRAMEWORK_CLI_SERIAL`, `CRUX_FRAMEWORK_TIME_SYNC`, `CRUX_FRAMEWORK_SUPERVISION`, `CRUX_FRAMEWORK_REBOOT`, `CRUX_FRAMEWORK_SUPERVISION_CLI`, `CRUX_FRAMEWORK_SSH`, `CRUX_FRAMEWORK_NETWORK_SETTINGS`, `CRUX_FRAMEWORK_LOG_FILE`), which is on by default when the Crux and Zephyr symbols it needs are on.

### Startup sequence

The start function `crux_framework_start()` runs the table `steps` of `framework/src/framework.c` with the portable sequence of `framework/src/startup.c` and logs the name and result of each entry.
Step numbers on this page and in the code are those of [specification section 4.1](design/framework-spec.md#41-startup-steps), which says what each step does and what follows a failure.
One exception: the comments of `framework/src/management_port.h` and `framework/compose/web_start.h` number the calls of that port from 1 to 7, and write "startup step" for a number of the specification.

The table has the entries in the order in which the code runs them.
An entry can hold several steps, and an entry without a number runs between its neighbours.

| Name in the log | Step | In an image with | Code |
|---|---|---|---|
| `clock` | 1 | every image; the reset cause, the retained region and the boot counter need health supervision | `framework/src/recovery.c`, `framework/src/boot_record.c` |
| `supervisor` | 2 | health supervision | `framework/ports/zephyr/supervisor_zephyr.c` |
| `reset record` | — | the [reset record](design/framework-spec.md#57-reset-record) | `framework/src/reset_report.c` |
| `reset input` | — | `CONFIG_CRUX_FRAMEWORK_RESET_INPUT` | `framework/src/reset_input.c` |
| `storage access` | 3, 4 | Access | the core part of `framework/src/management_port.h`, then `network_settings_start.c`, `network_second_start.c` and `log_file_start.c` of `framework/src` |
| `app init` | 5 | health supervision | `framework/src/app_contract.c` |
| `web management`, or `device services` without web management | 6, 7, 10 | Access | the services part of `framework/src/management_port.h`, which also starts Crux Reboot, the network settings service and the update agent (`framework/src/update_start.h`) before web management; last, the framework's reboot thread |
| `file area` | — | `CONFIG_CRUX_FRAMEWORK_FILE_AREA`, without SFTP or with the update commands | `framework/src/file_area_port.h` |
| `command line` | 9, serial | the serial command line | `framework/src/cli_port.h` |
| `ssh` | 9, SSH | `CONFIG_CRUX_FRAMEWORK_SSH` | `framework/src/ssh_port.h` |
| `time synchronisation` | 8 | time synchronisation | `framework/src/time_sync.c` |
| `start prerequisites` | 11 | health supervision | `framework/src/framework.c` |
| `application` | 12 | health supervision | `framework/src/app_contract.c` |

Why the code has this order, and what it does beyond the steps:

- **Failure.** Only a failure of step 1 stops startup.
  After any other failure the device runs without that service, until the [health check of a new image](capabilities.md#health-check-of-a-new-image) ends that run for an image on trial.
- **Default address after a failed core part.** An image with DHCP then applies the default address, which stops the client that Zephyr started.
  An image with a second interface does so too, which makes its gateway the default router.
- **Image on trial.** With `CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM`, the update agent and the reboot thread also start when `storage access` or the services part failed, so that the image can go back.
- **File area before the command line.** The area runs before any command can use it.
- **Command line after the services part.** It needs Access and the configuration and status services, and it runs with or without web management.
- **SSH after the command line.** It needs the same services and, with the command line over SSH, the command registry that the entry `command line` fills.

### Application interface

The rules of the interface are in [specification section 3](design/framework-spec.md#3-application-interface).

| Code | What it does |
|---|---|
| `framework/ports/zephyr/app_zephyr.c` | The one framework thread, "application", that calls `init`, `start` and `stop`. After startup it carries out the operator stop and start (serial commands `application stop` and `application start`), the stop of a fault that the application reports, and the stop before a planned reset. |
| `framework/src/app_contract.c` | The order of the calls and the clean-up of each failure, with host tests. |
| `framework/src/app_requests.c` | The rules of the operator requests, with host tests: the newest stop or start wins, and a planned reset waits for the startup steps, then refuses later requests. |
| `framework/src/app_commands.c` | The states in which the commands of a product's modules run; the commands join the command line at build time ([specification section 3.2](design/framework-spec.md#32-context)). |
| `framework/src/app_restart.c` | `crux_app_restart()`, which restarts the device on the calling thread, without `stop`. |

The fixture application of `tests/framework/fixture` and the scenarios `tests/framework/application` and `application_held` exercise the interface on `native_sim`.

### Health supervision

The supervisor thread collects the progress of the device and decides whether to feed the hardware watchdog:

```mermaid
flowchart LR
    step["Startup step<br/>with its deadline"] --> supervisor
    channels["Task watchdog channels<br/>framework, Crux service and application threads"] --> supervisor
    progress["Progress of time synchronisation and SSH"] --> supervisor
    supervisor["Supervisor thread"]
    supervisor -->|"all in time"| feed["Feed the hardware watchdog"]
    supervisor -->|"step late or channel expired"| hang["Reaction to a hang"]
    supervisor -->|"no progress"| alarm["Alarm"]
```

The rules are portable C with host tests in `framework/src`.
The threads, the task watchdog, the retained region and the fatal error handler are in `framework/ports/zephyr`.

| Part | Code | Rules |
|---|---|---|
| Feeding the watchdog, and the reaction to a hang | `supervision.c`, `supervisor_zephyr.c` | [4.3](design/framework-spec.md#43-runtime-supervision) |
| Alarm of time synchronisation and SSH, and the reset after it | `service_alarm.c`, `alarm_reset.c` | [4.3](design/framework-spec.md#43-runtime-supervision) |
| Device state | `device_state.c` | [4.6](design/framework-spec.md#46-device-state-d4) |
| Fatal error handler, which also counts a fault before startup step 1 | `fatal_zephyr.c` | [5.1](design/framework-spec.md#51-retained-region-and-reset-classification-d4) |
| Retained region, boot counter and safe mode | `boot_record.c`, `recovery.c`, `retained_zephyr.c` | [5.1](design/framework-spec.md#51-retained-region-and-reset-classification-d4), [5.2](design/framework-spec.md#52-boot-counter-and-safe-mode-d4) |
| Planned resets, among them the serial command `recovery exit`, which leaves safe mode through Crux Reboot with the operator reset marker | `reboot_policy.c`, `reboot_zephyr.c` | [5.1](design/framework-spec.md#51-retained-region-and-reset-classification-d4), [5.2](design/framework-spec.md#52-boot-counter-and-safe-mode-d4) |
| Crash record | `crash_record.c`, `crash_store.c`, `crash_zephyr.c` | [5.1](design/framework-spec.md#51-retained-region-and-reset-classification-d4) |
| Status items and commands | `supervision_start.c` and, for the record of the commands, `supervision_record.c`, both in `framework/compose` | [capabilities](capabilities.md#health-supervision) |

Limit: which reset cause the board reports, and whether the retained region survives each kind of reset, are board facts that no board check has established ([specification section 5.6](design/framework-spec.md#56-board-facts)).

### Trees and image

| Tree | Role |
|---|---|
| `framework/include/` | The interface headers `<crux/framework.h>`, `<crux/app.h>` and `<crux/app_management.h>`; the test-only `<crux/framework_test.h>` is in `framework/test/include/` |
| `framework/src` | The portable core: startup sequence, start function, time synchronisation glue and policy, management policy, boot counter and reset rules, supervision decisions, device and application states, application contract and requests, image trial, port headers |
| `framework/compose` | The composition zone of the module: storage mount, Access start, web management start, serial command line start, SSH start, the status items and commands of health supervision |
| `framework/ports/zephyr` | The adapter zone of the module: the SNTP query and its thread, the supervisor thread, the task watchdog, the retained region, the fatal error handler, the core dump backend of the [crash record](crash-dump.md), the reboot thread, the storage worker and the application thread |
| `framework/management/` | The build files and data of the web route table: the packaged page, the reviewed route list, `management.cmake` and `entropy.cmake` |

The framework has no version of its own: it is part of Crux and carries Crux's version, `<crux/version.h>`
of Base. That is not an image's version either: an application sets that in a Zephyr
`VERSION` file next to its `CMakeLists.txt` ([Application version management](https://docs.zephyrproject.org/latest/build/version/index.html)),
and the images of this repository have none.

The include rules of these trees are in [composition-zone.md](composition-zone.md#the-trees-of-the-framework-module).

The image links `crux::framework` in `tests/framework/fixture/image/CMakeLists.txt` and calls `crux_framework_image()`, which adds the route table and the packaged page to the target `app`.
Without `CONFIG_CRUX_FRAMEWORK` the same `main()` builds `minimal`.

The nightly check `product-integration` shows with a fixture product, `tests/framework/product_integration`, that west finds the framework in a product's own workspace.
The manifest of the fixture lists `crux` at the commit under test and imports its manifest, and its CMake file names no path of the framework.
`tests/framework/product_integration/run.sh` makes the workspace, builds the fixture for `native_sim` and runs it.

## How Crux is consumed

[Choosing an API](../choosing-an-api.md) (Zephyr, Crux or product code) and
[Composition interfaces](../composition-interfaces.md) give the general rules for a product. This section shows how the
framework applies them.

- **Manifest.** The framework is built from the same clone as Crux. The CI workspace is that of
  `scripts/ci/west-framework.yml`, which imports `west.yml` of this repository and adds one
  test-only project, `picolibc`, for the `native_sim` scenarios. `west.yml` brings Zephyr and
  the Zephyr modules. The import blocks the three GPL or commercial
  projects (`wolfssl`, `wolfssh`, `wolfpsa`) by name; the optional Crux groups stay off. Details and
  licences are in [dependencies.md](dependencies.md).
- **Manifest check.** The `West pins` job runs `west crux-pins`, which must
  print a `CONTRACT crux` line and no `MISMATCH`.
- **Crux pieces used.** Each is a public target that the framework library, its composition zone or the image links,
  plus the Kconfig symbol that `tests/framework/fixture/image/conf/base.conf` turns on. `minimal` uses Time only.

  | Crux piece | Header or target | Used from |
  |---|---|---|
  | Time | `crux::time`, `<crux/time.h>`, `<crux/status.h>`; `<crux/time_authority.h>`, which `crux::time` provides | `tests/framework/fixture/image/src/composition.c` (`minimal`), the startup step of `framework/src/startup.c`; `framework/src/time_sync.c`, the one file that calls the Time authority |
  | Logging | `crux::logging`, `<crux/logging.h>` | the framework library and its zones |
  | Network interface | `crux::netif` | the health of the network service (`framework/CMakeLists.txt`) |
  | File | `crux::file`, `<crux/file.h>`; `crux::file_zephyr` and `<crux/file_zephyr.h>` in the composition zone only | `framework/compose/storage_mount.c`, `framework/compose/access_start.c`, `framework/compose/file_area_start.c` |
  | System, Reboot | `crux::system`, `<crux/system.h>`, `crux::reboot` | the supervision adapters and `framework/compose/supervision_start.c` |
  | Access, credential store, security events | `crux::access`, `crux::credential_store`, `crux::security_event`, `<crux/access.h>`, `<crux/credential_store.h>`, `<crux/security_event.h>`; `crux::credential_store_zephyr` in the composition zone only | `framework/compose/access_start.c` |
  | Configuration service, status service | `crux::config_service`, `crux::mgmt_status` | `framework/compose/access_start.c`, `framework/compose/supervision_start.c` |
  | Configuration saving | `crux::configuration_zephyr` and `<crux/configuration_zephyr.h>` in the composition zone only, with a Settings File selection | `framework/compose/access_start.c` |
  | Network settings | `crux::network_settings`, `<crux/network_settings.h>`, with `CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS` (not in the base image) | `framework/src/network_settings_start.c`, `framework/compose/supervision_start.c`; a second interface: `framework/src/network_second_start.c` |
  | TLS certificate | `crux::tls_certificate`, `<crux/tls_certificate_start.h>` | `framework/compose/management_start.c`, the one file that takes the key material |
  | Web server, sessions, management | `crux::web`, `crux::web_session`, `crux::web_management`; `crux::web_zephyr` and `<crux/web_zephyr.h>` in the composition zone only | `framework/compose/management_start.c`; the route sources are Crux's own, named in `framework/management/management.cmake` |
  | File area | `crux::file_service`, `<crux/file_service.h>`, with `CONFIG_CRUX_FRAMEWORK_FILE_AREA` (not in the base image) | `framework/compose/file_area_start.c` |
  | Update agent | `crux::update_agent`, `<crux/update_agent.h>`, with `CONFIG_CRUX_FRAMEWORK_UPDATE` (not in the base image); product code may not use it ([rule](capabilities.md#update-commands)) | `framework/src/update_start.c` |
  | SSH and SFTP | `crux::ssh_zephyr` and `<crux/ssh_zephyr.h>` in the composition zone only, with `CONFIG_CRUX_FRAMEWORK_SSH` (not in the base image) | `framework/compose/ssh_start.c` |
  | Service thread progress | `crux::service_priority_zephyr` and `<crux/service_priority_zephyr.h>` in the composition zone only | `framework/compose/supervision_start.c` |
  | Command line | `crux::cli`, `<crux/cli.h>`; `crux::cli_zephyr` in the composition zone, and in a record file of a product | `framework/compose/cli_start.c`, `framework/compose/supervision_record.c`, `framework/src/cli_modules.c` |

  The code of the framework includes no Crux Thread, Sync, Queue or Serial header, and no fragment of the
  framework names their symbols. The Crux services of web management, Access and Reboot need Thread and Sync
  and select them for themselves, so the base image has them on. The framework changes no interface of a Crux component.
- **Build and board.** Every CI build of the image is for `mimxrt1060_evk@B//qspi` with the *baseline
  gate* required. The `native_sim` scenarios are the exception: they run on the simulated board.
  [CI is the reference](contributing.md#ci-as-the-reference) for both.

## Threads and scheduling

In the base image, `main()` calls `crux_framework_start()` once, with no descriptor, and returns; the
[startup sequence](#startup-sequence) starts the threads below. In `minimal`, `main()` calls
`composition_start()` in `tests/framework/fixture/image/src/composition.c`, which reads the Crux monotonic clock once and fails if it does not
answer; no other thread of this repository runs.

| Thread | Created by | Zephyr priority | Stack | What it does |
|---|---|---|---|---|
| main | Zephyr | 8 (`CONFIG_MAIN_THREAD_PRIORITY` in `tests/framework/fixture/image/conf/base.conf`) | 16384 bytes (`CONFIG_MAIN_STACK_SIZE` in `tests/framework/fixture/image/conf/base.conf`) | Runs the startup steps, then ends. |
| supervisor | `framework/ports/zephyr/supervisor_zephyr.c` | 7 | 3072 bytes | Feeds the Crux System watchdog while the current step is within its deadline and no task watchdog channel has expired. |
| application | `framework/ports/zephyr/app_zephyr.c` | 8 | `CONFIG_CRUX_FRAMEWORK_APP_THREAD_STACK`: 4096 bytes by default | Calls the application's `init`, `start` and `stop`; the base image has no application. |
| time synchronisation | `framework/ports/zephyr/time_sync_zephyr.c`, through `crux_framework_time_sync_port_start()` | 10 | `CONFIG_CRUX_FRAMEWORK_TIME_STACK`: 8192 bytes by default | Waits 5 seconds, then queries the SNTP server once and again after every `CONFIG_CRUX_FRAMEWORK_TIME_INTERVAL_S` seconds (600 by default); the policy decides whether the answer sets the Crux Time realtime clock. No task watchdog channel; a hang raises an alarm. |
| storage worker | `framework/ports/zephyr/storage_worker_zephyr.c` | 10 | 2048 bytes; 4096 bytes with `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE` | Checks the size of the application data and [stores a crash record](crash-dump.md#store-the-record-as-files), off the other threads. |
| reboot | `framework/ports/zephyr/reboot_zephyr.c` | 12 | `CRUX_THREAD_STACK_BYTES` of Crux, the stack of the threads that save: 8192 bytes by default with the web session or the serial console, else 4096 | Carries out a planned reset through Crux Reboot. A factory reset stops SSH, saves the changed settings one last time and removes the files here. With `CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM` it also runs the [health check of a new image](capabilities.md#health-check-of-a-new-image) and the reset at the trial deadline, and the build refuses a stack below 8192 bytes. With `CONFIG_CRUX_FRAMEWORK_ALARM_RESET` it carries out the [reset after a lasting alarm](capabilities.md#reset-after-a-lasting-alarm). |
| web session worker, web management worker, security event drain | Crux services, started by the composition zone | 11 (`tests/framework/fixture/image/conf/base.conf`) | `CRUX_THREAD_STACK_BYTES` of Crux, 8192 by default with the web session | Verify a login (password hashing), run a configuration save, write security events to Logging. |
| serial console | Crux, started by `framework/compose/cli_start.c` | 11 (`CONFIG_CRUX_CLI_CONSOLE_PRIORITY`) | Crux's default | Reads the UART of `crux-serial0` and runs the login and the commands. |
| network settings worker, not in the base image | Crux, started by `framework/src/network_settings_start.c` | 11 (`CONFIG_CRUX_NETWORK_SETTINGS_WORKER_PRIORITY`, the default with `CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS`) | `CRUX_THREAD_STACK_BYTES` of Crux | Saves a changed network address. |
| SSH listener and connection workers, only with SSH | Crux, started by `framework/compose/ssh_start.c` | the lowest application priority, unless `CONFIG_CRUX_SSH_LISTENER_PRIORITY` or `CONFIG_CRUX_SSH_WORKER_PRIORITY` is set | `CONFIG_CRUX_SSH_LISTENER_STACK_BYTES`: 4096 bytes by default; `CONFIG_CRUX_SSH_WORKER_STACK_BYTES`: 16384 bytes by default for each of up to `CONFIG_CRUX_SSH_MAX_CONNECTIONS` (4) workers | Accept connections and serve SSH and SFTP sessions. No task watchdog channel; a hang raises an alarm. |
| file log, only with `CONFIG_CRUX_LOG_FILE` | Crux, when the kernel starts | 13 (`CONFIG_CRUX_LOG_FILE_PRIORITY`) | `CONFIG_CRUX_LOG_FILE_STACK_BYTES`: 4096 bytes by default | Writes the log lines to the [log files](capabilities.md#log-files). No task watchdog channel. |
| network receive | Zephyr | -1, cooperative; 13 with `CONFIG_CRUX_NETIF_RECEIVE_LIMIT` ([receive limit](../networking-contract.md#receive-limit)) | `CONFIG_NET_RX_STACK_SIZE` | Runs the network stack for each received frame. |
| HTTP server | Zephyr | as Zephyr sets it; 14 with `CONFIG_CRUX_NETIF_RECEIVE_LIMIT` | `CONFIG_HTTP_SERVER_STACK_SIZE`: 16384 bytes | Accepts connections, runs each TLS handshake inside accept and serves requests. |
| log processing | Zephyr, deferred logging | 14 | 2048 bytes | Writes the log lines to LPUART1 at 115200 baud. |

Priority numbers are Zephyr's, where a lower number is a higher priority. The watchdog is hardware (WDOG1 on this
board), not a thread. The numbers come from `tests/framework/fixture/image/conf/base.conf`, the sources of `framework/ports/zephyr` and `framework/Kconfig`.
The stack sizes are starting values without a board measurement of stack use, so a product checks them on its board;
the status service shows the thread with the least unused stack.

On `native_sim` the scenarios in `tests/framework` are Zephyr applications that build the framework from the module
through the fixture application or the base configuration. They do not boot the board image.
