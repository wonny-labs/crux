# Architecture

This page explains how the repository is built, for a reader who has not seen Crux or this
repository before. Terms in italics on first use, and the words "product", "platform" and "composition",
are used as the [glossary](glossary.md#product-platform-and-composition) explains. What exists is in the
[roadmap](roadmap.md), and the rules for a change are in [CONTRIBUTING.md](contributing.md).

## What the controller is and does

Crux Controller (this repository, `crux-controller`) is a controller framework for building devices on Crux, a reusable embedded software platform that lives in the repository [`crux`](https://github.com/wonny-labs/crux).
The framework is a Zephyr module that products import, with a base image that runs its services and no application.
The [application template](../../tests/framework/fixture/product_template/README.md) is a folder that a product team copies once into the product repository.
The framework runs on Zephyr today, and its images are built for one board, the NXP RT1060-EVKB Rev B.
Crux publishes components such as Time, Logging, a Sockets profile, File and System as public headers and
CMake targets (`crux::time`, `crux::logging` and so on).
This repository takes those components the way an outside product would, through public headers, public targets and approved composition interfaces only, and it checks that rule in CI.
Where a product cannot reach something, the gap is written down as a *finding* instead of being
worked around.
It is not a product (a product imports it), it adds no Crux interface, and it has no real
control logic.

The repository builds two images of `tests/framework/fixture/image/`, each for the board and in CI:

- `base`: the controller image with every framework service and no application ([definition](glossary.md#framework-and-build-configurations)).
- `minimal`: a build check of Crux and Zephyr alone, the first build a new board must pass ([definition](glossary.md#framework-and-build-configurations)).

The base image is `tests/framework/fixture/image/` with the fragment `tests/framework/fixture/image/conf/base.conf` and the board overlays `net.overlay`,
`management.overlay` and `retained.overlay`. Its services are those of [The controller framework](#the-controller-framework):
health supervision, web management over HTTPS, the serial command line, time synchronisation over SNTP and the
operator reboot. The board record of the base image covers only boot log lines across resets; see the [roadmap](roadmap.md).

## Layers and zones

Source is split into the trees of the framework module (see [The controller framework](#the-controller-framework))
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
    COMP["framework/compose<br/>composition zone<br/>mount and bind File, start web management and the console"]
    CRUX["Crux public targets<br/>crux::time, logging, netif, file, system, reboot,<br/>access, config_service, mgmt_status, tls_certificate, cli;<br/>web: crux::web, web_session, web_management,<br/>credential_store, security_event;<br/>composition: crux::file_zephyr, web_zephyr, cli_zephyr"]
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
| `framework/compose` | The composition zone of the module. The one place that mounts a file system and binds it to Crux File, starts HTTPS management with the Web composition interface and registers its TLS material, and starts the serial command line. | ISO C, public `<crux/NAME.h>` headers, the five composition interfaces of `COMPOSITION_CRUX_HEADERS`, `zephyr/fs/fs.h`, `zephyr/devicetree.h`, `zephyr/net/tls_credentials.h`, its own tree, header files (`.h`) of `framework/src` | the Sockets profile, Crux private or port headers, every other Zephyr header, vendor headers |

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
  from Zephyr in `framework/ports/zephyr`. The check keeps that from being undone silently. Crux removed `<crux/queue.h>`
  at the pinned revision, so the check refuses it as a name that Crux does not publish, not as a frozen
  header.
- **The check reads includes only.** It cannot see include paths that CMake adds, so no build file here
  adds one, and `tests/framework/tooling` checks that. An include whose operand is a macro fails, because it cannot
  be checked.
- **Built with warnings as errors.** The module builds the sources of `framework/src`, `framework/ports/zephyr` and
  `framework/compose` with `-Wall -Wextra -Werror`; `framework/compose` is a static library, the only target that links
  the composition interfaces.

## The controller framework

The controller framework is a Zephyr module of this repository: `zephyr/module.yml`, `framework/Kconfig` and
`framework/CMakeLists.txt`. The Kconfig symbol `CRUX_FRAMEWORK` turns it on, and each service under it
(`CRUX_FRAMEWORK_MANAGEMENT`, `CRUX_FRAMEWORK_CLI_SERIAL`, `CRUX_FRAMEWORK_TIME_SYNC`,
`CRUX_FRAMEWORK_SUPERVISION`, `CRUX_FRAMEWORK_REBOOT`) is on by default when the Crux and Zephyr
symbols it needs are on. A product's `main()` calls `crux_framework_start()` of `<crux/framework.h>` once;
the start function runs a table of steps with the portable startup sequence of `framework/src/startup.c` and logs the
name and result of each:

1. clock: the Crux monotonic clock answers; a failure stops startup. With health supervision, the reset cause is read
   once and cleared, the retained region is read, and the boot counter decides normal boot or safe mode.
2. supervisor: the supervisor thread arms the Crux System watchdog with one timeout and supervises every later step.
3. storage access: the storage mount, the roots of the credential store and of the application's data, the
   credential store and Access (the core part of `framework/src/management_port.h`).
4. app init: the application's `init`, which registers its channel requirements, status items and parameter table;
   left out with no application, and the application is held in safe mode.
5. web management: Crux Reboot, the configuration service with the application's parameter table, the status service
   with the framework's and the application's items, the TLS certificate, sessions, web management and the
   listener (the services part of the port); then the framework's reboot thread. A refused TLS certificate turns
   only web management off: the services before it and the reboot thread stay started.
6. command line: the Crux serial console on the UART of the devicetree alias `crux-serial0`, with its login, its
   first-account setup and the framework's commands (`framework/src/cli_port.h`). It needs Access and the
   configuration and status services, so it runs only after step 5 started them, with or without web management.
7. time synchronisation: the SNTP thread of `framework/src/time_sync.c`; left out in safe mode.
8. start prerequisites: the health of the services that the build selects as start prerequisites; left out with no
   application.
9. application: unless the application is held, the activation of its task watchdog channels and its `start`; then
   startup supervision ends.

A failure of steps 3 to 8 is logged and the controller runs without that service.

The application interface (specification section 3) is a descriptor of four entries (`init`, `start`, `stop`,
`safe_state`) that the product's `main()` passes to the start function; the base image passes none. One framework
thread, "application", calls `init`, `start` and `stop`, and after startup carries out the operator stop and start
(serial commands `application stop` and `application start`), the stop of a fault that the application reports,
and the stop before a planned reset. The order of the calls and the clean-up of each failure are portable C with
host tests (`framework/src/app_contract.c`), and so are the rules of the operator requests: the newest stop or start
wins, and a planned reset waits for the startup steps, then refuses later requests (`framework/src/app_requests.c`).
The thread is in `framework/ports/zephyr/app_zephyr.c`. The framework creates no
thread for the application's own work. The fixture application of `tests/framework/fixture` and the scenarios
`tests/framework/application` and `application_held` exercise the interface on `native_sim`.

Health supervision follows specification sections 4 and 5 of the controller framework. The supervisor feeds the
watchdog only while the current step is within its deadline and no task watchdog channel of a framework thread (time
synchronisation, reboot) has expired; a hang latches the fault, writes the last-fault record to the retained region
and ends in a reset. The framework's fatal error handler writes a minimal record and resets: in thread context
through Crux System, and in the fault exception of a Cortex-M by halting, so that the armed hardware watchdog
resets the device; with no armed watchdog the halt is final. Consecutive fault
resets lead to safe mode, which leaves out time synchronisation and the application, and the serial command
`recovery exit` leaves it through Crux Reboot with the operator reset marker. The rules are portable C with host
tests (`framework/src/boot_record.c`, `supervision.c`, `controller_state.c`, `reboot_policy.c`), the threads, the
task watchdog, the retained region and the fatal error handler are in `framework/ports/zephyr`, and the status items and
commands are in `framework/compose/supervision_start.c`. The status service shows the controller state, the boot
counter, the watchdog state, the last-fault record and the thread with the least unused stack. Which reset cause
the board reports and whether the retained region survives its resets are board facts that no board check has shown
([specification section 5.6](design/controller-framework-spec.md#56-board-facts) says what one board has shown). The base image is `tests/framework/fixture/image/` with `tests/framework/fixture/image/conf/base.conf`:
its `main()` calls the start function, and `tests/framework/fixture/image/CMakeLists.txt` links `crux::framework` and calls
`crux_framework_image()`, which adds the route table and the packaged page to the target `app`. Without
`CONFIG_CRUX_FRAMEWORK` the same `main()` builds `minimal`.

| Tree | Role |
|---|---|
| `framework/include/` | The interface headers `<crux/framework.h>`, `<crux/app.h>` and `<crux/app_management.h>`; the test-only `<crux/framework_test.h>` is in `framework/test/include/` |
| `framework/src` | The portable core: startup sequence, start function, time synchronisation glue and policy, management policy, boot counter and reset rules, supervision decisions, controller and application states, application contract and requests, image trial, port headers |
| `framework/compose` | The composition zone of the module: storage mount, web management start, serial command line start, the status items and commands of health supervision |
| `framework/ports/zephyr` | The adapter zone of the module: the SNTP query and its thread, the supervisor thread, the task watchdog, the retained region, the fatal error handler, the reboot thread, the storage worker and the application thread |
| `framework/management/` | The build files and data of the web route table: the packaged page, the reviewed route list, `management.cmake` and `entropy.cmake` |

The framework has no version of its own: it is part of Crux and carries Crux's version, `<crux/version.h>`
of Base. That is not an image's version either: an application sets that in a Zephyr
`VERSION` file next to its `CMakeLists.txt` ([Application version management](https://docs.zephyrproject.org/latest/build/version/index.html)),
and the images of this repository have none.

The include rules of these trees are in [composition-zone.md](composition-zone.md#the-trees-of-the-framework-module).

A product imports the framework as a project of its own west workspace. The nightly check `product-integration`
shows that with a fixture product, `tests/framework/product_integration`: its manifest lists `crux-controller` at the commit
under test and imports its manifest, so Crux comes at the pin of this repository; its CMake file names no path of
`crux-controller`, and west finds the module. `tests/framework/product_integration/run.sh` makes the workspace, builds the
fixture for `native_sim` and runs it.

## How Crux is consumed

Crux states the general rules for a product in its own guides at the pinned revision:
[Choosing an API](https://github.com/wonny-labs/crux/blob/bf9a0bb1fbc0b8cec48e311fc2dedff40096ba1d/docs/choosing-an-api.md)
(Zephyr, Crux or product code) and
[Composition interfaces](https://github.com/wonny-labs/crux/blob/bf9a0bb1fbc0b8cec48e311fc2dedff40096ba1d/docs/composition-interfaces.md).
This section shows how this repository applies them.

- **Manifest.** `west.yml` makes this repository the west manifest repository. It imports `crux`
  at a pinned full commit (the `revision` in `west.yml`), never a branch or tag, and adds one
  test-only project, `picolibc`, for the `native_sim` scenarios. Crux's own manifest brings Zephyr and
  the Zephyr modules, so this repository does not name them. The import blocks the three GPL or commercial
  projects (`wolfssl`, `wolfssh`, `wolfpsa`) by name; the optional Crux groups stay off. Details and
  licences are in [dependencies.md](dependencies.md).
- **Where the pinned revision is recorded.** `west.yml` is the source. The revision is repeated in
  `tests/framework/tooling/test_manifest.py` (the approved commit), [dependencies.md](dependencies.md),
  [RELEASE.md](release.md) and [CHANGELOG.md](changelog.md), and a test (`tests/framework/tooling/test_docs.py`)
  checks that the last three carry the short hash. The `West pins` job runs `west crux-pins`, which must
  print a `CONTRACT crux` line and no `MISMATCH`. Moving the *pin* is its own small pull request; the
  steps are in [CONTRIBUTING.md](contributing.md). Notes under `docs/framework/findings/` keep the revision they
  were read at and are not updated when the pin moves.
- **Crux pieces used.** Each is a public target that the framework library, its composition zone or the image links,
  plus the Kconfig symbol that `tests/framework/fixture/image/conf/base.conf` turns on. `minimal` uses Time only.

  | Crux piece | Header or target | Used from |
  |---|---|---|
  | Time | `crux::time`, `<crux/time.h>`, `<crux/status.h>`; `<crux/time_authority.h>`, which `crux::time` provides | `tests/framework/fixture/image/src/composition.c` (`minimal`), the startup step of `framework/src/startup.c`; `framework/src/time_sync.c`, the one file that calls the Time authority |
  | Logging | `crux::logging`, `<crux/logging.h>` | the framework library and its zones |
  | Network interface | `crux::netif` | the health of the network service (`framework/CMakeLists.txt`) |
  | File | `crux::file`, `<crux/file.h>`; `crux::file_zephyr` and `<crux/file_zephyr.h>` in the composition zone only | `framework/compose/storage_mount.c`, `framework/compose/management_start.c` |
  | System, Reboot | `crux::system`, `<crux/system.h>`, `crux::reboot` | the supervision adapters and `framework/compose/supervision_start.c` |
  | Access, credential store, security events | `crux::access`, `crux::credential_store`, `crux::security_event`, `<crux/access.h>`, `<crux/credential_store.h>`, `<crux/security_event.h>`; `crux::credential_store_zephyr` in the composition zone only | `framework/compose/management_start.c` |
  | Configuration service, status service | `crux::config_service`, `crux::mgmt_status` | `framework/compose/management_start.c`, `framework/compose/supervision_start.c` |
  | TLS certificate | `crux::tls_certificate`, `<crux/tls_certificate_start.h>` | `framework/compose/management_start.c`, the one file that takes the key material |
  | Web server, sessions, management | `crux::web`, `crux::web_session`, `crux::web_management`; `crux::web_zephyr` and `<crux/web_zephyr.h>` in the composition zone only | `framework/compose/management_start.c`; the route sources are Crux's own, named in `framework/management/management.cmake` |
  | Command line | `crux::cli`, `<crux/cli.h>`; `crux::cli_zephyr` in the composition zone only | `framework/compose/cli_start.c` |

  The code of this repository includes no Crux Thread, Sync, Queue or Serial header, and no fragment of this
  repository names their symbols. The Crux services of web management, Access and Reboot need Thread and Sync
  and select them for themselves, so the base image has them on. This repository adds no Crux public interface.
- **Build and board.** Every CI build of the image is for `mimxrt1060_evk@B//qspi` with the *baseline
  gate* required. The `native_sim` scenarios are the exception: they run on the simulated board. CI is the reference for the Zephyr builds and Twister runs;
  the [Tutorial](tutorial.md) and [Set up without the Dev Container](native-setup.md) give the CI commands for a
  local `native_sim` run, and a local result does not replace CI.

## What runs in the image: threads and scheduling

In the base image, `main()` calls `crux_framework_start()` once and returns; the startup steps of
[The controller framework](#the-controller-framework) start the threads below. In `minimal`, `main()` calls
`composition_start()` in `tests/framework/fixture/image/src/composition.c`, which reads the Crux monotonic clock once and fails if it does not
answer; no other thread of this repository runs.

| Thread | Created by | Zephyr priority | Stack | What it does |
|---|---|---|---|---|
| main | Zephyr | 8 (`CONFIG_MAIN_THREAD_PRIORITY` in `tests/framework/fixture/image/conf/base.conf`) | 16384 bytes (`CONFIG_MAIN_STACK_SIZE` in `tests/framework/fixture/image/conf/base.conf`) | Runs the startup steps, then ends. |
| supervisor | `framework/ports/zephyr/supervisor_zephyr.c` | 7 | 3072 bytes | Feeds the Crux System watchdog while the current step is within its deadline and no task watchdog channel has expired. |
| application | `framework/ports/zephyr/app_zephyr.c` | 8 | `CONFIG_CRUX_FRAMEWORK_APP_THREAD_STACK`: 4096 bytes by default | Calls the application's `init`, `start` and `stop`; the base image has no application. |
| time synchronisation | `framework/ports/zephyr/time_sync_zephyr.c`, through `crux_framework_time_sync_port_start()` | 10 | `CONFIG_CRUX_FRAMEWORK_TIME_STACK`: 8192 bytes by default | Waits 5 seconds, then queries the SNTP server once and again after every `CONFIG_CRUX_FRAMEWORK_TIME_INTERVAL_S` seconds (600 by default); the policy decides whether the answer sets the Crux Time realtime clock. |
| storage worker | `framework/ports/zephyr/storage_worker_zephyr.c` | 10 | 2048 bytes | Runs the storage work of web management off the web threads. |
| reboot | `framework/ports/zephyr/reboot_zephyr.c` | 12 | 2048 bytes | Carries out a planned reset through Crux Reboot. |
| web session worker, web management worker, security event drain | Crux services, started by the composition zone | 11 (`tests/framework/fixture/image/conf/base.conf`) | `CRUX_THREAD_STACK_BYTES` of Crux, 8192 by default with the web session | Verify a login (password hashing), run a configuration save, write security events to Logging. Starting values, not measured. |
| serial console | Crux, started by `framework/compose/cli_start.c` | 11 (`CONFIG_CRUX_CLI_CONSOLE_PRIORITY`) | Crux's default | Reads the UART of `crux-serial0` and runs the login and the commands. |
| HTTP server | Zephyr | the lowest preemptive priority; Crux has no setting for it | `CONFIG_HTTP_SERVER_STACK_SIZE`: 16384 bytes | Accepts connections, runs each TLS handshake inside accept and serves requests. Not measured. |
| log processing | Zephyr, deferred logging | 14 | 2048 bytes | Writes the log lines to LPUART1 at 115200 baud. |

Priority numbers are Zephyr's, where a lower number is a higher priority. The watchdog is hardware (WDOG1 on this
board), not a thread. The numbers come from `tests/framework/fixture/image/conf/base.conf`, the sources of `framework/ports/zephyr` and `framework/Kconfig`.
The stack sizes are declared values; the status service shows the thread with the least unused stack, and stack use
on a board has not been measured.

On `native_sim` the scenarios in `tests/framework` are Zephyr applications that build the framework from the module
through the fixture application or the base configuration. They do not boot the board image.

## Why the evidence comes from CI

[CONTRIBUTING.md](contributing.md) says that CI is the reference for the Zephyr builds and the Twister runs, that
[Set up without the Dev Container](native-setup.md) gives the CI commands for a local `native_sim` run, that a local result does not replace CI, and that a
change to `tests/framework/fixture/image/`, `conf`, overlays or the scenarios takes its evidence from CI, with the pull request saying so.
It states the rule and gives no reason. What the repository's own files show:

- CI is one environment with pinned versions: `ubuntu-24.04` on x86_64, Python 3.12, CMake 3.28.4, Ninja 1.11.1,
  west 1.4.0, the Zephyr SDK 1.0.1 and a fixed package list (`.github/workflows/framework-ci.yml`). A reviewer can open the
  same job logs for every change, and a number in them (a size, a Twister count, an image hash) was produced under
  the same conditions as the one before it.
- A local environment differs in ways that matter. For example, GCC in CI rejected a comparison between constants of two
  anonymous enums (`-Werror=enum-compare`) that the Apple clang on a developer's machine had accepted
  ([adding-a-capability.md](adding-a-capability.md)). CI covers only x86_64 Ubuntu, and so does the job that runs the
  [Dev Container](getting-started.md#dev-container). Apart from the setup steps listed under
  the [setup checks record](history/setup-checks.md), arm64 and WSL2 are untested, and nobody has run the Dev Container
  on WSL2.
- A Zephyr workspace is large. `west update` and the SDK install take a long time and a lot of disk (see
  [What you need first](native-setup.md#what-you-need-first)), so a local build is optional.

GitHub Actions logs expire (the default retention is 90 days), so the run numbers in the Recorded rows of the
findings will stop resolving, and so will the logs behind the roadmap table; that is why the results themselves are
copied into those notes.

So the local commands of the [Tutorial](tutorial.md) and of [Set up without the Dev Container](native-setup.md) are a convenience for finding a failure before you push. A local pass does not replace the
CI result in a pull request, and a local failure that CI does not show is a difference in your host to look at, not
a reason to change a check.

## Source map

Top-level directories and files:

| Path | What it holds |
|---|---|
| `tests/framework/fixture/image/` | The Zephyr application, described below. |
| `framework/`, `include/`, `zephyr/` | The controller framework module, described in [The controller framework](#the-controller-framework). |
| `tests/` | `host/` (C tests of the portable core that run on the build host, and the fuzz targets), `framework/` (the `native_sim` scenarios of the framework and the base image, with the fixture application; they need the Mbed TLS modules), `product_integration/` and `tests/framework/fixture/product_template/` (the nightly product and template checks), `tooling/` (Python tests of the scripts, workflows, documents and build files). |
| `scripts/framework/` | `check_board_names.py` (checks that no C source or header of the framework module, the application interface or the base image names a board or an SoC, criterion 30), `check_boundary.py` (the include check), `check_retired_prefix.py` (check B-4: fails on any retired crux-controller framework name outside the retained records), `check_mbed_only.py` (checks that the Crux import cannot activate the GPL stacks), `check_settings_sources.py` (checks that a build with Crux's Settings File provider compiles none of its sources from Crux's `tests/`, criterion 32), `check_template.py` (checks that the build files of the application template add nothing from outside the folder and that no file of a copy holds an absolute path or a path that leaves it), `check_tls_policy.py` (checks the protocols, cipher suites and stated device key type in the resolved configuration of the base image, criterion 39), `pin_template.py` (pins the framework at the full commit of a clone in the manifest of a copy of the application template, see [tests/framework/fixture/product_template/README.md](../../tests/framework/fixture/product_template/README.md)), `check-format.sh` (clang-format over every C file), `analyze_host.py` (clang-tidy over the host-built sources, then the list of sources it did not analyse), `analyze_zephyr.py` (clang-tidy over this repository's sources in a `native_sim` compile database), `check_spdx.py` (checks that the first-party C, CMake, Kconfig, Python and shell files start with the licence identifier line), `check-patch.sh` (Zephyr's checkpatch, rule BRACES, on the C lines of a Git range; a copy of the checkpatch wrapper that Crux publishes for product repositories), `check_include_domains.py` (runs the product include check and its wrapper from a local Crux checkout after checking their pinned SHA-256, which it reads from `ci.yml` or, without it, from `include-check-pins.json`; see [dependencies.md](dependencies.md#include-check)), `framework_trees.py` (the paths of the framework that its repository-wide checks read), `migrate_names.py` with its table `rename-map.tsv` (renames the crux-controller framework names to the Crux names in this tree or in a product, one table row per name; `--check` lists what is still pending), `bootstrap.sh` (the one entry that prepares a clone: the layout check and the workspace setup, run by the Dev Container after it is created), `build-board.sh` (the board build of `base` or `minimal` for the VS Code tasks and debug profiles, see [the board route](board-bring-up.md#vs-code-tasks-and-debug-profiles)), `dev-shell.sh` (runs a shell or one command in the Dev Container, see the [Dev Container reference](dev-container.md#without-vs-code)), which also passes the USB bus of the host for a J-Link probe (what has been run is listed on [the board page](board-bring-up.md#board-route-for-the-rt1060-evkb-rev-b)), and `run-native-sim.sh` (builds and runs the base image on `native_sim` for use by hand, see [Run the base image on your PC](native-sim-interactive.md)). |
| `budgets/` | `limits.json` (declared minimum free percent per memory region and configuration), `collect.py` (reads a build log into a measurement), `check.py` (compares a measurement with the limits). |
| `scripts/framework/release/` | The release bundle tools: `assemble_bundle.py`, `check_bundle.py`, `check_sbom.py`, `check_triage.py` (checks the OpenVEX triage records in `triage.openvex.json` against the known vulnerabilities of a release), `rebuild_compare.py`, `parse_spdx.py` and `release-manifest.schema.json`. Hashes and identities only; no image is ever published. |
| `tests/framework/fixture/product_template/` | The application template that a product team copies once to start a product repository: `west.yml` (imports the framework at a full commit) and `tests/framework/fixture/image/` (`main()` with a descriptor, the board files and a first test); see [tests/framework/fixture/product_template/README.md](../../tests/framework/fixture/product_template/README.md). |
| `docs/framework/` | This documentation: [architecture.md](architecture.md), [glossary.md](glossary.md), [adding-a-capability.md](adding-a-capability.md), [roadmap.md](roadmap.md), the [Tutorial](tutorial.md), [Getting started](getting-started.md), [board-bring-up.md](board-bring-up.md), [composition-zone.md](composition-zone.md), [dependencies.md](dependencies.md), `findings/` and `history/` (the project history). |
| `.github/workflows/` | `ci.yml` (tooling tests, west pins, host tests, the `minimal` and `base` builds, the boundary check, the patch style and static analysis), `budget.yml`, `devcontainer.yml`, `rebuild.yml`, `release.yml`, `scheduled-main.yml` (the nightly jobs: the build against Crux `main`, the product integration check and the application template check), `crux-pin-update.yml` (keeps the Crux pin pull request open, see `CONTRIBUTING.md`). |
| `west.yml` | The west manifest and the pin. |
| `README.md`, `CONTRIBUTING.md`, `CHANGELOG.md`, `RELEASE.md`, `SECURITY.md`, `LICENSE`, `CODEOWNERS`, `tests/framework/fixture/product_template/Jenkinsfile.example` | Role and status, contribution rules, changes, release flow, vulnerability reporting, licence, ownership, an example Jenkins pipeline for the pin pull request. |

Inside `tests/framework/fixture/image/`:

| Path | What it holds |
|---|---|
| `CMakeLists.txt`, `Kconfig`, `prj.conf` | The build, an application Kconfig file with no option of its own, and the base configuration of every image (`prj.conf` alone is `minimal`). |
| `conf/base.conf` | The fragment of the base image. |
| `boards/` | Devicetree overlays. `mimxrt1060_evk_mimxrt1062_qspi.overlay` sets LPUART1 as the log UART and LPUART3 as `crux-serial0` and is not passed on any CI command line (Zephyr applies a board-named overlay automatically); `net.overlay`, `management.overlay` and `retained.overlay` are passed by CI for the base image. |
| `src/main.c`, `composition.[ch]` | `main()`, and the clock check of `minimal`. |

The documents under `docs/framework/findings/` record what building each capability or asking a question taught, including the
build configurations `workload` to `management` (step ids S1 to S6), which `main` does not build. Each statement in them
is labelled as measured, inferred or open, and they are kept as written.
