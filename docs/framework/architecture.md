# Architecture

This page explains how the repository is built, for a reader who has not seen Crux or this
repository before. Terms in italics on first use, and the words "product", "platform" and "composition",
are used as the [glossary](../glossary.md#product-platform-and-composition) explains. What exists is in the
[roadmap](roadmap.md), and the rules for a change are in [CONTRIBUTING.md](../../CONTRIBUTING.md#the-framework).

## Overview

The framework is an optional layer of the repository [`crux`](https://github.com/wonny-labs/crux), a reusable embedded software platform, for building devices.
The framework is part of the Zephyr module `crux` that products import, with a base image that runs its services and no application.
The [application template](../../templates/product/README.md) is a folder that a product team copies once into the product repository.
The framework's images are built for one board, the NXP RT1060-EVKB Rev B.
Crux publishes components such as Time, Logging, a Sockets profile, File and System as public headers and
CMake targets (`crux::time`, `crux::logging` and so on).
The framework takes those components the way an outside product would, through public headers, public targets and approved composition interfaces only, and it checks that rule in CI.
Where a product cannot reach something, the gap is written down as a *finding* instead of being
worked around.
It is not a product (a product imports it), and it has no real control logic.
It adds no interface to a Crux component; its own public headers are a framework interface ([ADR-0032](../decisions/0032-one-repository-for-crux-and-its-framework.md)).

The framework builds two images of `tests/framework/fixture/image/`, each for the board and in CI:

- `base`: the image with web management, the serial command line, time synchronisation and health supervision, and no application ([definition](../glossary.md#framework-and-build-configurations)).
- `minimal`: a build check of Crux and Zephyr alone, the first build a new board must pass ([definition](../glossary.md#framework-and-build-configurations)).

The base image is `tests/framework/fixture/image/` with the fragment `tests/framework/fixture/image/conf/base.conf` and the board overlays `net.overlay`,
`management.overlay` and `retained.overlay`; its services are those of [The framework](#the-framework).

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

The framework is part of the Zephyr module `crux`: `zephyr/module.yml`, `framework/Kconfig` and
`framework/CMakeLists.txt`. The Kconfig symbol `CRUX_FRAMEWORK` turns it on, and each service under it
(`CRUX_FRAMEWORK_ACCESS`, `CRUX_FRAMEWORK_MANAGEMENT`, `CRUX_FRAMEWORK_CLI_SERIAL`, `CRUX_FRAMEWORK_TIME_SYNC`,
`CRUX_FRAMEWORK_SUPERVISION`, `CRUX_FRAMEWORK_REBOOT`, `CRUX_FRAMEWORK_SUPERVISION_CLI`, `CRUX_FRAMEWORK_SSH`,
`CRUX_FRAMEWORK_NETWORK_SETTINGS`, `CRUX_FRAMEWORK_LOG_FILE`) is on by default when the Crux and Zephyr
symbols it needs are on. A product's `main()` calls `crux_framework_start()` of `<crux/framework.h>` once;
the start function runs a table of steps with the portable startup sequence of `framework/src/startup.c` and logs the
name and result of each:

1. clock: the Crux monotonic clock answers; a failure stops startup. With health supervision, the reset cause is read
   once and cleared, the retained region is read, and the boot counter decides normal boot or safe mode.
2. supervisor: the supervisor thread arms the Crux System watchdog with one timeout and supervises every later step.
   With the [reset record](design/framework-spec.md#57-reset-record), a step `reset record` follows and decides
   whether the volume may be mounted; with `CONFIG_CRUX_FRAMEWORK_RESET_INPUT`, the step `reset input` then reads the
   input of the product.
3. storage access: the storage mount, the roots of the credential store and of the application's data,
   the credential store, configuration saving and Access, then, with web management, the TLS certificate (the
   core part of `framework/src/management_port.h`). With `CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS`, the step then
   applies the saved or the default IPv4 address, or starts the DHCP client when DHCP is saved. After a failed core
   part, an image with DHCP applies the default address, which stops the client that Zephyr started, and so does an
   image with a second interface, which makes its gateway the default router. With
   `CONFIG_CRUX_FRAMEWORK_LOG_FILE`, the file log starts last, in safe mode too.
4. app init: the application's `init`, which registers its channel requirements, status items and parameter table;
   left out with no application, and the application is held in safe mode.
5. web management, named "device services" when web management is off: Crux Reboot, with
   `CONFIG_CRUX_FRAMEWORK_UPDATE` the update agent (`framework/src/update_start.h`), the configuration service with
   the application's parameter table, the status service with the framework's and the application's items, then,
   with web management, the TLS material, sessions, web management and the listener (the services part of the
   port); then the framework's reboot thread. A refused TLS certificate (step 3) turns only web management off:
   the services of this step and the reboot thread stay started. With
   `CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM`, the update agent and the reboot thread also start when step 3 or
   the services of this step failed, so that an image on trial can go back. With `CONFIG_CRUX_FRAMEWORK_FILE_AREA` in an image
   without SFTP or with the update commands, the step "file area" follows: the Crux File service with its area
   `files`, `logs` when the image keeps [log files](capabilities.md#log-files), and `crashes` when it
   [stores crash records](crash-dump.md#store-the-record-as-files)
   (`framework/src/file_area_port.h`), before any command can use it.
6. command line: the Crux serial console on the UART of the devicetree alias `crux-serial0`, with its login, its
   first-account setup and the commands of the image's modules, the framework's included
   (`framework/src/cli_port.h`). It needs Access and the configuration and status services, so it runs only after
   step 5 started them, with or without web management.
7. ssh, only with `CONFIG_CRUX_FRAMEWORK_SSH`: with SFTP the file area unless step 5 started it, then the Crux SSH
   server (`framework/src/ssh_port.h`). It needs the services of step 5 and, with the command line over SSH, the
   command registry of step 6. It also runs in safe mode, except when a required device identity is missing or not established.
8. time synchronisation: the SNTP thread of `framework/src/time_sync.c`; left out in safe mode.
9. start prerequisites: the health of the services that the build selects as start prerequisites; left out with no
   application.
10. application: unless the application is held, the activation of its task watchdog channels and its `start`; then
   startup supervision ends.

A failure of steps 3 to 9 is logged and the device runs without that service. The
[health check of a new image](capabilities.md#health-check-of-a-new-image) can end that run for an image on trial.

The application interface (specification section 3) is a descriptor of four entries (`init`, `start`, `stop`,
`safe_state`) that the product's `main()` passes to the start function; the base image passes none. One framework
thread, "application", calls `init`, `start` and `stop`, and after startup carries out the operator stop and start
(serial commands `application stop` and `application start`), the stop of a fault that the application reports,
and the stop before a planned reset. The order of the calls and the clean-up of each failure are portable C with
host tests (`framework/src/app_contract.c`), and so are the rules of the operator requests: the newest stop or start
wins, and a planned reset waits for the startup steps, then refuses later requests (`framework/src/app_requests.c`).
Commands of a product's modules join the command line at build time, and `framework/src/app_commands.c` decides in
which states they run ([specification section 3.2](design/framework-spec.md#32-context)).
The thread is in `framework/ports/zephyr/app_zephyr.c`. The framework creates no
thread for the application's own work. The fixture application of `tests/framework/fixture` and the scenarios
`tests/framework/application` and `application_held` exercise the interface on `native_sim`.
`crux_app_restart()` (`framework/src/app_restart.c`) restarts the device on the calling thread, without `stop`.

Health supervision follows specification sections 4 and 5 of the framework. The supervisor feeds the
watchdog only while the current step is within its deadline and no task watchdog channel of a framework thread (storage
worker, reboot), of a Crux service thread or of the application has expired; a hang latches the fault, writes the
last-fault record to the retained region and ends in a reset. A hang of time synchronisation or SSH raises an alarm only,
or resets the device later with `CONFIG_CRUX_FRAMEWORK_ALARM_RESET`
(`framework/src/service_alarm.c`, `framework/src/alarm_reset.c`, [specification section 4.3](design/framework-spec.md#43-runtime-supervision)). The framework's fatal error handler writes a minimal record and resets the device at once,
also in interrupt context and without a watchdog. It counts a fault that comes before startup step 1
([specification section 5.1](design/framework-spec.md#51-retained-region-and-reset-classification-d4)). Consecutive fault
resets lead to safe mode, which leaves out time synchronisation and the application, and the serial command
`recovery exit` leaves it through Crux Reboot with the operator reset marker. The rules are portable C with host
tests (`framework/src/boot_record.c`, `supervision.c`, `device_state.c`, `reboot_policy.c`, `crash_record.c`, `crash_store.c`), the threads, the
task watchdog, the retained region and the fatal error handler are in `framework/ports/zephyr`, and the status items and
commands are in `framework/compose/supervision_start.c`, and the record of the commands in `supervision_record.c`. The status service shows the device state, the boot
counter, the watchdog state, the last-fault record and the thread with the least unused stack. Which reset cause
the board reports and whether the retained region survives its resets are board facts that no board check has shown
([specification section 5.6](design/framework-spec.md#56-board-facts) says what one board has shown). The `main()` of the base image calls the start function, and `tests/framework/fixture/image/CMakeLists.txt` links `crux::framework` and calls
`crux_framework_image()`, which adds the route table and the packaged page to the target `app`. Without
`CONFIG_CRUX_FRAMEWORK` the same `main()` builds `minimal`.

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

A product imports the framework as a project of its own west workspace. The nightly check `product-integration`
shows that with a fixture product, `tests/framework/product_integration`: its manifest lists `crux` at the commit
under test and imports its manifest, which brings Zephyr and the modules; its CMake file names no path of
the framework, and west finds the module. `tests/framework/product_integration/run.sh` makes the workspace, builds the
fixture for `native_sim` and runs it.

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
  gate* required. The `native_sim` scenarios are the exception: they run on the simulated board. CI is the reference for the Zephyr builds and Twister runs;
  the [Tutorial](tutorial.md) and [Set up without the Dev Container](native-setup.md) give the CI commands for a
  local `native_sim` run, and a local result does not replace CI.

## Threads and scheduling

In the base image, `main()` calls `crux_framework_start()` once and returns; the startup steps of
[The framework](#the-framework) start the threads below. In `minimal`, `main()` calls
`composition_start()` in `tests/framework/fixture/image/src/composition.c`, which reads the Crux monotonic clock once and fails if it does not
answer; no other thread of this repository runs.

| Thread | Created by | Zephyr priority | Stack | What it does |
|---|---|---|---|---|
| main | Zephyr | 8 (`CONFIG_MAIN_THREAD_PRIORITY` in `tests/framework/fixture/image/conf/base.conf`) | 16384 bytes (`CONFIG_MAIN_STACK_SIZE` in `tests/framework/fixture/image/conf/base.conf`) | Runs the startup steps, then ends. |
| supervisor | `framework/ports/zephyr/supervisor_zephyr.c` | 7 | 3072 bytes | Feeds the Crux System watchdog while the current step is within its deadline and no task watchdog channel has expired. |
| application | `framework/ports/zephyr/app_zephyr.c` | 8 | `CONFIG_CRUX_FRAMEWORK_APP_THREAD_STACK`: 4096 bytes by default | Calls the application's `init`, `start` and `stop`; the base image has no application. |
| time synchronisation | `framework/ports/zephyr/time_sync_zephyr.c`, through `crux_framework_time_sync_port_start()` | 10 | `CONFIG_CRUX_FRAMEWORK_TIME_STACK`: 8192 bytes by default | Waits 5 seconds, then queries the SNTP server once and again after every `CONFIG_CRUX_FRAMEWORK_TIME_INTERVAL_S` seconds (600 by default); the policy decides whether the answer sets the Crux Time realtime clock. No task watchdog channel; a hang raises an alarm. |
| storage worker | `framework/ports/zephyr/storage_worker_zephyr.c` | 10 | 2048 bytes; 4096 bytes with `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE`. Not measured on a target | Checks the size of the application data and [stores a crash record](crash-dump.md#store-the-record-as-files), off the other threads. |
| reboot | `framework/ports/zephyr/reboot_zephyr.c` | 12 | `CRUX_THREAD_STACK_BYTES` of Crux, the stack of the threads that save: 8192 bytes by default with the web session or the serial console, else 4096 | Carries out a planned reset through Crux Reboot. A factory reset stops SSH, saves the changed settings one last time and removes the files here. With `CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM` it also runs the [health check of a new image](capabilities.md#health-check-of-a-new-image) and the reset at the trial deadline, and the build refuses a stack below 8192 bytes. With `CONFIG_CRUX_FRAMEWORK_ALARM_RESET` it carries out the [reset after a lasting alarm](capabilities.md#reset-after-a-lasting-alarm). Its stack use is not measured on a target. |
| web session worker, web management worker, security event drain | Crux services, started by the composition zone | 11 (`tests/framework/fixture/image/conf/base.conf`) | `CRUX_THREAD_STACK_BYTES` of Crux, 8192 by default with the web session | Verify a login (password hashing), run a configuration save, write security events to Logging. Starting values, not measured. |
| serial console | Crux, started by `framework/compose/cli_start.c` | 11 (`CONFIG_CRUX_CLI_CONSOLE_PRIORITY`) | Crux's default | Reads the UART of `crux-serial0` and runs the login and the commands. |
| network settings worker, not in the base image | Crux, started by `framework/src/network_settings_start.c` | 11 (`CONFIG_CRUX_NETWORK_SETTINGS_WORKER_PRIORITY`, the default with `CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS`) | `CRUX_THREAD_STACK_BYTES` of Crux | Saves a changed network address. Not measured. |
| SSH listener and connection workers, only with SSH | Crux, started by `framework/compose/ssh_start.c` | the lowest application priority, unless `CONFIG_CRUX_SSH_LISTENER_PRIORITY` or `CONFIG_CRUX_SSH_WORKER_PRIORITY` is set | `CONFIG_CRUX_SSH_LISTENER_STACK_BYTES`: 4096 bytes by default; `CONFIG_CRUX_SSH_WORKER_STACK_BYTES`: 16384 bytes by default for each of up to `CONFIG_CRUX_SSH_MAX_CONNECTIONS` (4) workers | Accept connections and serve SSH and SFTP sessions. No task watchdog channel; a hang raises an alarm. Not measured on a target. |
| file log, only with `CONFIG_CRUX_LOG_FILE` | Crux, when the kernel starts | 13 (`CONFIG_CRUX_LOG_FILE_PRIORITY`) | `CONFIG_CRUX_LOG_FILE_STACK_BYTES`: 4096 bytes by default | Writes the log lines to the [log files](capabilities.md#log-files). No task watchdog channel. Not measured on a target. |
| network receive | Zephyr | -1, cooperative; 13 with `CONFIG_CRUX_NETIF_RECEIVE_LIMIT` ([receive limit](../networking-contract.md#receive-limit)) | `CONFIG_NET_RX_STACK_SIZE` | Runs the network stack for each received frame. |
| HTTP server | Zephyr | as Zephyr sets it; 14 with `CONFIG_CRUX_NETIF_RECEIVE_LIMIT` | `CONFIG_HTTP_SERVER_STACK_SIZE`: 16384 bytes | Accepts connections, runs each TLS handshake inside accept and serves requests. Not measured. |
| log processing | Zephyr, deferred logging | 14 | 2048 bytes | Writes the log lines to LPUART1 at 115200 baud. |

Priority numbers are Zephyr's, where a lower number is a higher priority. The watchdog is hardware (WDOG1 on this
board), not a thread. The numbers come from `tests/framework/fixture/image/conf/base.conf`, the sources of `framework/ports/zephyr` and `framework/Kconfig`.
The stack sizes are declared values; the status service shows the thread with the least unused stack.
No board measurement of stack use exists.

On `native_sim` the scenarios in `tests/framework` are Zephyr applications that build the framework from the module
through the fixture application or the base configuration. They do not boot the board image.

## CI as the reference

[CONTRIBUTING.md](../../CONTRIBUTING.md#the-framework) says that CI is the reference for the Zephyr builds and the Twister runs, that a local
result does not replace CI, and that a change to `tests/framework/fixture/image/`, `conf`, overlays or the scenarios
takes its evidence from CI, with the pull request saying so. It states the rule and gives no reason. What the
repository's own files show:

- CI is one environment with pinned versions: `ubuntu-24.04` on x86_64, Python 3.12, CMake 3.28.4, Ninja 1.11.1,
  west 1.5.0, the Zephyr SDK 1.0.1 and a fixed package list (`.github/workflows/framework.yml`). A reviewer can open the
  same job logs for every change, and a number in them (a size, a Twister count, an image hash) was produced under
  the same conditions as the one before it.
- A local environment differs, for example in the compiler ([adding-a-capability.md](adding-a-capability.md)).
  CI covers only x86_64 Ubuntu, and so does the job that runs the [Dev Container](getting-started.md#dev-container).
  Arm64 hosts have no test beyond one set-up of the virtual environment in an arm64 `ubuntu:24.04` container
  ([arm64 hosts](../build.md#development-environment)), WSL2 hosts have none, and nobody has run the Dev Container on WSL2.
- A Zephyr workspace is large. `west update` and the SDK install take a long time and a lot of disk (see
  [What you need first](native-setup.md#what-you-need-first)), so a local build is optional.

GitHub Actions logs expire ([retention period](https://docs.github.com/en/organizations/managing-organization-settings/configuring-the-retention-period-for-github-actions-artifacts-and-logs-in-your-organization), 90 days by default), so a run number cited in a document, and the logs behind the roadmap, will stop resolving. The result itself
belongs in the issue or pull request, or an evidence record, as "Validation and evidence" in [AGENTS.md](../../AGENTS.md) asks.

So the local commands of the [Tutorial](tutorial.md) and of [Set up without the Dev Container](native-setup.md) are a convenience for finding a failure before you push. A local pass does not replace the
CI result in a pull request, and a local failure that CI does not show is a difference in your host to look at, not
a reason to change a check.

## Source map

Top-level directories and files:

| Path | What it holds |
|---|---|
| `tests/framework/fixture/image/` | The Zephyr application, described below. |
| `framework/`, `zephyr/` | The framework (`framework/`) in the Zephyr module that `zephyr/module.yml` describes; see [The framework](#the-framework). |
| `tests/framework/` | The `native_sim` scenarios of the framework and the base image, with the fixture application (they need the Mbed TLS modules); `host/` (C tests of the portable core that run on the build host, and the fuzz targets); `product_integration/` (the nightly product check) and `template/` (the application template check, in the full tier, which a documentation-only change skips while it is developed: [selection rules](../ci.md#selection-rules)); `tooling/` (Python tests of the scripts, workflows, documents and build files). |
| `scripts/framework/` | `check_board_names.py` (checks that no C source or header of the framework module, the application interface or the base image names a board or an SoC, criterion 30), `check_boundary.py` (the include check), `check_retired_prefix.py` (check B-4: fails on any retired framework name of the former separate framework repository outside the retained records), `check_mbed_only.py` (checks that the Crux import cannot activate the GPL stacks), `check_settings_sources.py` (checks that a build with Crux's Settings File provider compiles none of its sources from Crux's `tests/`, criterion 32), `check_template.py` (checks that the build files of the application template's `app/` add nothing from outside the folder and that no file of it holds an absolute path or a path that leaves it), `check_tls_policy.py` (checks the protocols, cipher suites and stated device key type in the resolved configuration of the base image, criterion 39), `check_update_callers.py` (checks that no object from outside Crux calls the update agent, see [Update commands](capabilities.md#update-commands)), `check-update-image.sh` (builds and runs the scenario of the update commands on `native_sim`, or builds the base image with them for the board), `analyze_host.py` (clang-tidy over the host-built sources, then the list of sources it did not analyse), `analyze_zephyr.py` (clang-tidy over this repository's sources in a `native_sim` compile database), `check_spdx.py` (checks that the first-party C, CMake, Kconfig, Python and shell files start with the licence identifier line), `check_include_domains.py` (runs the product include check and its wrapper of this tree over the framework's files; see [dependencies.md](dependencies.md#include-check)), `framework_trees.py` (the paths of the framework that its repository-wide checks read), `migrate_names.py` with its table `rename-map.tsv` (renames framework names to Crux names; `--check` lists those still pending), `build-board.sh` (the board build of `base` or `minimal` for the VS Code tasks and debug profiles, see [the board route](board-bring-up.md#vs-code-tasks-and-debug-profiles)), and `run-native-sim.sh` (builds and runs the base image on `native_sim` for use by hand, see [Run the base image on your PC](native-sim-interactive.md)). |
| `scripts/framework/budgets/` | `collect.py` (reads a build log into a measurement), `check.py` (compares a measurement with the limits in `tests/framework/fixture/image/budgets/limits.json`, the declared minimum free percent per memory region and configuration) and `delta.py` (compares a measurement with the size baseline in `tests/framework/fixture/image/budgets/baseline.json` and warns on growth of 2 percent or more, without failing the job). |
| `scripts/framework/release/` | The release bundle tools: `assemble_bundle.py`, `check_sbom.py`, `check_triage.py` (checks the OpenVEX triage records in `triage.openvex.json` against the known vulnerabilities of a release), `rebuild_compare.py` and `parse_spdx.py`. Crux's `scripts/check-release-bundle.py` checks the bundle against `docs/schemas/release-manifest.schema.json`. Hashes and identities only; no image is ever published. |
| `templates/product/` | The application template that a product team copies once to start a product repository: `west.yml` (imports Crux, pinned at a full commit by the joining steps) and `app/` (`main()` in `src/main.c`, the descriptor in `src/app.c`, the board files and a first test), with Crux's driver and style kits; see [templates/product/README.md](../../templates/product/README.md). |
| `docs/framework/` | This documentation: [architecture.md](architecture.md), [glossary.md](glossary.md), [adding-a-capability.md](adding-a-capability.md), [roadmap.md](roadmap.md), the [Tutorial](tutorial.md), [Getting started](getting-started.md), [board-bring-up.md](board-bring-up.md), [composition-zone.md](composition-zone.md), [dependencies.md](dependencies.md). |
| `.github/workflows/` | `ci.yml` (Crux's gate, which calls the framework workflow), `framework.yml` (the framework jobs of `scripts/ci/checks.toml`: tooling tests, west pins, host tests, the `minimal` and `base` builds, the boundary check, the patch style, static analysis, the application template check, the budgets, the Dev container, rebuild and release dry run jobs, and the nightly product integration check; see [Build and test](contributing.md#build-and-test)). |
| `west.yml` | Crux's west manifest. `scripts/ci/west-framework.yml` is the manifest of the framework's CI workspace. |
| `README.md`, `CONTRIBUTING.md`, `LICENSE` | Crux's own root files. `CONTRIBUTING.md` holds the rules for the framework too. The framework's checks, release flow and security policy are in `docs/framework/`: [contributing.md](contributing.md), [release.md](release.md), [security.md](security.md). |

Inside `tests/framework/fixture/image/`:

| Path | What it holds |
|---|---|
| `CMakeLists.txt`, `Kconfig`, `prj.conf` | The build, an application Kconfig file with no option of its own, and the base configuration of every image (`prj.conf` alone is `minimal`). |
| `conf/base.conf` | The fragment of the base image. |
| `boards/` | Devicetree overlays. `mimxrt1060_evk_mimxrt1062_qspi.overlay` sets LPUART1 as the log UART and LPUART3 as `crux-serial0` and is not passed on any CI command line (Zephyr applies a board-named overlay automatically); `net.overlay`, `management.overlay` and `retained.overlay` are passed by CI for the base image. |
| `src/main.c`, `composition.[ch]` | `main()`, and the clock check of `minimal`. |

The two board records under `docs/evidence/framework/` record what the framework's images showed on a board. Each
statement in them is labelled as measured, recorded or not shown.
