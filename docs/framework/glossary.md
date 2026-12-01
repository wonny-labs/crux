# Glossary

Each entry says how this repository uses the word, with the file where the use can be checked. Where
the repository is not consistent, the entry says so. Start with the [README](repository-readme.md) and the
[architecture](architecture.md) if the terms are new. The sections are: product, platform and
composition; framework and build configurations; boundary and zones; build, pin and evidence; time; people and board
procedures; terms from outside this repository; and wording that differs between files.

## Product, platform and composition

**Product.** Crux's sense: a firmware repository outside this repository that is built on Crux, imports the
[controller framework](#framework-and-build-configurations) and adds its application, as the product
composition guide describes (`docs/product-composition.md` of Crux at the pinned revision). This
repository is not a product. In source comments and build files, "product code", a "product-owned" header (one
that this repository's code declares), the "product's" Kconfig symbols (`CRUX_FRAMEWORK_`) and the "product's"
policy mean this repository's own code, as opposed to the Crux platform code that `west.yml` imports.

**Platform.** Crux, the embedded software platform in the repository [`crux`](https://github.com/wonny-labs/crux): "the platform" and "a platform milestone" mean Crux and its work, never Zephyr (the RTOS that Crux integrates) or this firmware.

**Composition.** The word has four meanings here. The context says which one is meant:

1. Crux's word, for the board- or project-specific configuration and initialisation that choose OS
   implementations and bind hardware resources (Kconfig, providers, device bindings). The concepts glossary of
   Crux defines it (`docs/framework/README.md` at the pinned revision). The finding titles that say "composing File"
   or "composing Crux System" use the verb in this sense.
2. The [composition zone](#boundary-and-zones), the directory `framework/compose`, where this repository holds the
   framework code that does that for File, for HTTPS management and for the serial command line.
3. A [composition interface](#boundary-and-zones), a Crux header such as `<crux/file_zephyr.h>` that only
   composition code may include.
4. `tests/framework/fixture/image/src/composition.c`, with `composition_start()`: the clock check of `minimal`. It is not the composition zone
   and it includes no composition interface.

## Framework and build configurations

**Controller framework.** The Zephyr module of this repository (`zephyr/module.yml`): the start function
`crux_framework_start()` of `<crux/framework.h>`, which composes the Crux services of a device
in a defined order. One Kconfig symbol, `CRUX_FRAMEWORK`, turns it on, and each service has a
switch under it (`framework/Kconfig`). Its sources are in `framework/` and its interface headers in `framework/include/`.

**Area words `framework` and `app`.** The framework's names inside the Crux namespace. A public function whose
first parameter is the application context (`crux_app_context_t *`) and a type that exists only for the hosted
application start with `crux_app_` (macros and enumerators `CRUX_APP_`), in `<crux/app.h>` and
`<crux/app_management.h>`. Every other name, internal names included, starts with `crux_framework_` or
`CRUX_FRAMEWORK_`: the start function `crux_framework_start()` of `<crux/framework.h>`, the Kconfig symbols
(`CRUX_FRAMEWORK`), the CMake alias target `crux::framework` (a CMake target name, not a C++ namespace) and the
Twister ids `crux.framework.*`. Static functions need no prefix. The names that crux-controller used, with the
prefix that check B-4 refuses, map to these in `scripts/framework/rename-map.tsv`.

**Service.** One part of the framework that a product can leave out with its Kconfig switch: health supervision, web
management over HTTPS, the serial command line, time synchronisation over SNTP and the operator reboot
(`CRUX_FRAMEWORK_*` in `framework/Kconfig`). A service composes one or more Crux components.

**Build configuration.** A named set of Kconfig fragments and devicetree overlays that builds one image of `tests/framework/fixture/image/`.
This repository has two, each with a CI build job named after it, its own row in the `Budget` matrix and in
`tests/framework/fixture/image/budgets/limits.json`, and a row in the [capabilities](capabilities.md#build-configurations) table:

- `base`: the controller image with every framework service and no application; the image that products build on and testers run.
- `minimal`: a build check of Crux and Zephyr alone, with no framework service, and the first build a new board must pass (specification 8.1, D13).

`base` is built from `tests/framework/fixture/image/prj.conf` with the fragment `tests/framework/fixture/image/conf/base.conf`, which turns on the framework's symbol,
and the overlays `boards/net.overlay`, `boards/management.overlay` and `boards/retained.overlay`; `minimal` is
`tests/framework/fixture/image/prj.conf` alone. `scripts/framework/build-board.sh` builds either. What each one has and has not run is in
[roadmap.md](roadmap.md), and how a service is added is in [adding-a-capability.md](adding-a-capability.md).

**Base image.** The image of the build configuration `base`.

**Capability.** A service as the recipe [adding-a-capability.md](adding-a-capability.md) adds it: one thing that the
base image shows a product how to do with Crux. The notes in `docs/framework/findings/` and `docs/framework/history/` use the word for
the build configurations from `workload` to `management`, which `main` does not build.

**Step.** In a CI workflow, one entry of a job (`ci.yml`, `budget.yml`). In `RELEASE.md` the table "Step, Tool,
What fails the run" lists the actions of the release dry run. The notes in `docs/framework/findings/` and `docs/framework/history/`
also use step ids, S0 to S6, for the build configurations of that time; the [findings index](findings/README.md)
maps each id to its name.

**Stage.** A planning label that the notes in `docs/framework/findings/` and `docs/framework/history/` use for phases of the repository's own work. It is not a property of the code, and no current
document defines it. `docs/framework/findings/s2-first-board-run.md` says "an earlier platform stage", which means a phase
of Crux. How the stages were tracked is in [history](history/board-runs-and-tracking.md). The delivery stages of
the framework are a different thing, defined in the [specification](design/controller-framework-spec.md#82-delivery-stages).

## Boundary and zones

**Boundary.** The include rules of the source trees, enforced by `scripts/framework/check_boundary.py` in the CI
job `Boundary check`. There is no exception, waiver or per-file opt-out.

**Product include check.** The second include check of the `Boundary check` job: the script
`templates/product/check_domain_includes.py` of Crux, run in product mode. These documents call it "the
product include check". In product mode it fails on an include of one of the three frozen headers, or of the removed
`<crux/queue.h>`, in any C or C++ source under the repository, tests included. CI runs it twice: from a downloaded copy of the script, and through
the wrapper `check-includes.sh` of Crux, which calls the same script. The first check, `scripts/framework/check_boundary.py`,
belongs to this repository. See [composition-zone.md](composition-zone.md#running-the-check).

**Adapter zone.** The directory `framework/ports/zephyr`, the place that creates the framework's threads, sleeps, queries an
SNTP server and carries out the health supervision, using Zephyr calls directly. It implements port headers of
`framework/src`, such as `framework/src/time_sync_port.h`. It may include the Zephyr headers of
`FRAMEWORK_OS_ZEPHYR_HEADERS` in `scripts/framework/check_boundary.py` (`zephyr/kernel.h`, `zephyr/net/sntp.h` and the
supervision headers), and no Sockets profile, POSIX or composition header. `framework/ports/zephyr/time_sync_zephyr.c` includes
the SNTP header. See [composition-zone.md](composition-zone.md#the-adapter-zone).

**Composition zone.** The directory `framework/compose`. The one place that mounts a file system and binds it
to Crux File with the composition interface `<crux/file_zephyr.h>`, the place that starts HTTPS management with
the Web composition interface `<crux/web_zephyr.h>`, and the place that starts the serial command line with
`<crux/cli_zephyr.h>`. It may include three Zephyr headers, `zephyr/fs/fs.h`, `zephyr/devicetree.h` and
`zephyr/net/tls_credentials.h`. It implements port headers such as `framework/src/storage_port.h`,
`framework/src/management_port.h` and `framework/src/cli_port.h`.
"Composition" has [four meanings](#product-platform-and-composition). Here the composition zone holds the
framework code that does what Crux calls composition (meaning 1). Do not confuse `tests/framework/fixture/image/src/composition.c`, the clock
check of `minimal`, with the zone.

**Composition interface.** A Crux header that names a provider and is meant for composition code only,
for example `<crux/file_zephyr.h>` with the CMake target `crux::file_zephyr`, or `<crux/web_zephyr.h>`
with `crux::web_zephyr`. Crux publishes these
under `components/*/ports/*/include/crux/`, apart from the public headers. Only the composition zone may include
one.

**Port header.** A header that the framework core `framework/src` declares and a zone implements: for example
`framework/src/time_sync_port.h` (implemented in `framework/ports/zephyr`), and `framework/src/storage_port.h` and
`framework/src/management_port.h` (both implemented in `framework/compose`). It includes ISO C only, so it stays inside the rules of its tree. The declaring code calls
it; the linker joins the two sides.

**Frozen headers.** The three public Crux headers `<crux/thread.h>`, `<crux/sync.h>` and `<crux/serial.h>`
(`FROZEN_CRUX_HEADERS` in `scripts/framework/check_boundary.py`). Every tree but the composition zone fails on them although
they are public, because the framework uses Zephyr directly for threads. Crux marks these headers
"frozen for new product code": no new features, existing users keep working, and any deprecation waits for a
separate decision (concepts glossary, `docs/framework/README.md` of Crux at the pinned revision). This
repository's rule goes further and refuses them in every tree but the composition zone. Crux publishes no `<crux/queue.h>` at
the pinned revision, so it is not on the list; the check refuses it with `--crux-root` as a name that Crux does not
publish.

**Sockets profile.** The set of standard POSIX socket headers that Crux's networking contract lists
(`SOCKET_PROFILE` in `scripts/framework/check_boundary.py`: `sys/socket.h`, `netinet/in.h`, `arpa/inet.h`,
`poll.h`, `fcntl.h`, `unistd.h`, `errno.h`, `time.h`). No tree of this repository may include the ones that are not
ISO C headers; `errno.h` and `time.h` are also ISO C headers, so they are allowed in every tree. The base image
turns on the Crux targets `crux::sockets` and `crux::netif` (`tests/framework/fixture/image/conf/base.conf`), which the Crux services use.

## Build, pin and evidence

**Baseline gate.** The CMake option `-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON`, which every CI build of the
board image passes. It makes the Crux module refuse a Zephyr that is not the verified baseline
(`RELEASE.md`, the Build row). The gate is in Crux, not here. One quirk is recorded in
`docs/framework/findings/s3-file-composition.md` (friction 5): CMake prints that the variable was "not used by the
project" even when the gate passes.

**Workspace.** The west workspace: the parent folder that holds the clone `crux` next to `.west/` and
the projects that `west.yml` fetches (`zephyr/`, `modules/`). The Dev Container mounts it at
`/workspaces/ws`. Crux's Getting started (`docs/framework/getting-started.md` of Crux at the pinned revision) also calls
the parent folder of the clone the workspace.

**Dev Container.** The Docker image in `scripts/framework/pending/devcontainer/` with the tools of the CI jobs, an Ubuntu 24.04 userland and
Python 3.12, plus the script that fetches the workspace and the Zephyr SDK. It is opened through
`scripts/framework/dev-shell.sh`; VS Code does not open it until a follow-up change merges it with Crux's container
([Getting started](getting-started.md#dev-container)).

**Host tests.** The plain C tests of `tests/framework/host`, built with CMake and run with CTest on the build machine, with no
Zephyr. Crux calls the matching environment the Linux Host; here the same tests also run on macOS.

**Pin.** The full commit of Crux that `west.yml` imports; the `revision` of the `crux` project
there is the current pin. It is a commit and never a branch or a tag; no Crux tag exists. `west crux-pins`
checks it in CI. A pin moves in its own pull request. See the pin section of
[CONTRIBUTING.md](contributing.md).

**Hashes and numbers.** Short hashes, pull request numbers and issue numbers (for example "pull request 50",
"#44") name the history of the public repositories `wonny-labs/crux-controller` and `wonny-labs/crux` on
GitHub. The facts that matter are stated in the text next to them, and the documents do not depend on the content
of an issue.

**Finding.** A note under `docs/framework/findings/` that records what building a capability or asking a question taught
about this repository's use of Crux. Each statement in a finding carries a label, and the label set differs by note: Measured, Inferred and Open
(the `file` note, where "Measured" means that a CI job produced the result), Measured, Inferred, Recorded and Open
(the `system` and `sntp` notes, where "Measured" means that it was run locally while the note was written), Verified,
Inferred and Not verified (the `management` groundwork note), Verified, Inferred, Recorded and Open (the `management` composition note),
Measured and Not shown (the `net` board-run note), and Recorded and Not shown (the `base` reset-button note, where
"Recorded" means stated in the issue that reported the run). In the other notes, "Recorded" is a CI result read from the job logs at a named revision. A finding is kept as written: when the pin or the facts
move, a later result is added as a dated update or a banner and the recorded reading is not rewritten, so each
note names the revision it was read at.

**Budget.** The static resource check. The `Budget` job in `.github/workflows/framework-budget.yml` builds `minimal` and
`base`, reads the memory region table and the ROM and RAM reports, and `scripts/framework/budgets/check.py` compares them
with `tests/framework/fixture/image/budgets/limits.json`, which declares a minimum percentage of free space per region for each
configuration (placeholder values, 25 percent). It measures size only, not stack use, heap use or timing. A new
configuration needs a row in the limits file first, because the checker fails one that has none.

**`native_sim`.** Zephyr's simulated board, run on the build host as an ordinary program with emulated devices
instead of hardware: no Ethernet PHY, no microSD card, no hardware watchdog and no RT1060 is involved. The `base` job of
CI runs the scenarios in `tests/framework`, which need the Mbed TLS modules of the Crux manifest, with Twister for
`native_sim/native/64`. Each scenario builds the framework from the module; none boots the board image. A
`native_sim` pass is not evidence about the board: the reset cause and the retained region of the board are
facts that no board check has shown.

**EVKB.** Short for the board the repository targets, written "NXP RT1060-EVKB Rev B" in prose and
"RT1060-EVKB" in CI job names. CI passes it to `west build` as `mimxrt1060_evk@B//qspi`. In Zephyr's board naming that is the board
`mimxrt1060_evk`, its revision `B` (`@B`) and the variant `qspi`, with the default SoC left out between the two
slashes. An "EVKB build" in this repository means a cross-compile in CI. It never means a run.

**Scenario.** One Zephyr test application under `tests/framework/<name>`, with a `testcase.yaml` for Twister. A
scenario is a ztest application or runs on Twister's console or pytest harness, and some build one image per case
(`storage_port` has two). `tests/framework/fixture` and `tests/framework/common` are shared sources, not scenarios.

## Time

**Time Authority.** The part of a product that owns the realtime clock of Crux Time. Crux's Time contract
(`docs/time-contract.md` of Crux at the pinned revision) says that the designated product Time Authority
coordinates native clock changes with any external time manager and owns source selection and stale
synchronisation callbacks, and that the authority header is not a runtime permission mechanism. That is why
Crux provides no SNTP client: the product chooses the time source ([composition-zone.md](composition-zone.md)).
In code, `framework/src/time_sync.c` is the one file that calls the Crux Time authority
(`<crux/time_authority.h>`, with `crux_realtime_set()`).

## People and board procedures

**Owner.** Whoever owns this repository on GitHub: the account in `CODEOWNERS`. The documents reserve to the
owner: merging a pull request, tags, GitHub Releases and forks (`CONTRIBUTING.md`), the release approval in
`RELEASE.md`, filing a request in Crux, and any run on a board (`docs/framework/board-bring-up.md`). A review
`PASS` or a green CI result informs these decisions and does not make them. No rule reserves a change of the pinned
Crux revision to the owner; in practice the owner has approved each one (`west.yml` and
`tests/framework/tooling/test_manifest.py` record the approval of the current pin). "The project owner" and "the
repository owner" (the wording of `RELEASE.md` and `SECURITY.md`) mean the same role.

**Maintainer.** Not a separate role. The board-run note of the `net` image (`docs/framework/findings/s2-first-board-run.md`) says "the repository maintainer" and means the owner.
No document gives rights to a "maintainer", and `CODEOWNERS` lists one account for every file.

**Reviewer.** Someone who did not write the change and who reads the actual files and the check results, as
`CONTRIBUTING.md`, section "Review", describes. The checklist is in [reviewing.md](reviewing.md).

**PASS, REVISE and ESCALATE.** The three results of an independent review, defined in `CONTRIBUTING.md`,
section "Review". A blocking finding is an unmet acceptance criterion, a broken rule of that guide or a factual
error.

- `PASS`: there is no blocking finding.
- `REVISE`: there are blocking findings that the author can fix. The author fixes them and gets one re-check.
- `ESCALATE`: the owner has to decide.

Other findings go in the pull request. A `PASS` does not grant merge, scope, hardware or release authority:
merging a pull request needs the owner's approval. A review finding is not the same thing as a *finding* under
`docs/framework/findings/` (see Finding above).

**Files that need a reviewed change.** This repository's term for the files whose change a reviewer must look at
with care, because they hold the checks, the boundary lists, the pin, the limits or the rules. The list is in
[adding-a-capability.md](adding-a-capability.md#files-that-need-a-reviewed-change). `CONTRIBUTING.md` is the authority for
that list, and it states a rule for some of the files and none for the others. Other projects call such files
"protected"; this repository does not use that word.

**Operator.** The person who runs a board procedure on a bench, under the owner's approval for that task. The
`net` board-run note uses the word for the person who ran the reviewed driver.
The [controller framework specification](design/controller-framework-spec.md#10-terms) uses the word in another sense: a person who uses device management after an Access login.

**Bench.** The physical setup of a board run: the board, its probe and UART adapter, the Ethernet cable and the
host peer. "Two runs on one bench" means the same board and the same setup both times.

**Gated procedure.** The fixed sequence of the `net` board runs: identify the board, program it, run the host checks,
restore. Its approvals and guard checks are recorded in `docs/framework/findings/s2-first-board-run.md`, "Method". The
procedure and its driver are
not in this repository: the driver is the Crux target test driver, and the run records are kept privately.

**Accepted normal image.** The firmware that was on the board before a run and that the procedure puts back and
verifies afterwards. It is not part of this repository. The `net` note records its SHA-256 and size.

## Terms from outside this repository

**west.** Zephyr's tool for workspaces, builds and tests. A west manifest (`west.yml`) lists the projects of a
workspace and their revisions; a manifest group filter switches optional groups of projects on or off. This
repository uses `west init -l`, `west update`, `west build` and `west twister`.

**Twister.** Zephyr's test runner (`west twister`). It builds and runs the scenarios that `testcase.yaml` files
describe.

**ztest.** Zephyr's test framework. Each `native_sim` scenario is a ztest application.

**Provider.** The implementation behind a Crux interface for one environment, for example a Zephyr provider
(Crux concepts glossary, `docs/framework/README.md` of Crux).

**Profile.** A named choice of what an interface is built on. The Sockets profile is the set of POSIX socket
headers above. The Mbed TLS profile selects Mbed TLS for HTTPS; Crux's other TLS profile uses the wolf projects, which
this repository does not fetch.

**SNTP.** The Simple Network Time Protocol: a client asks a server for the time over UDP (port 123). A
kiss-o'-death answer is one in which the server tells the client to stop or slow down; the framework never sets the
clock from one.

**WDOG1.** The watchdog peripheral of the RT1060 that health supervision arms through Crux System. The base image's
devicetree names it with the alias `crux-watchdog0`; the `base-config` check of CI checks the alias.

**HWINFO.** Zephyr's hardware information API. Crux System reads the reset cause through it.

**RAM disk.** A Zephyr disk that keeps its data in RAM, so nothing survives a reset. The base image uses it as its
medium (`CONFIG_DISK_DRIVER_RAM` in `tests/framework/fixture/image/conf/base.conf`).

**FatFs.** The FAT file system library (ChaN) that the base image's board build uses on the RAM disk.

**SBOM and SPDX.** A software bill of materials lists the components of a build; SPDX is a file format for it. The
release dry run produces SPDX files from `west spdx` and parses them (`RELEASE.md`).

**PHY and MDIO.** The PHY is the Ethernet physical-layer chip on the board. MDIO is the management interface
through which the Ethernet controller configures it. The Crux reference composition applies an "MDIO completion
correction" that `tests/framework/fixture/image/conf/base.conf` does not; the board runs of the `net` image, which used the same
`boards/net.overlay`, show the link coming up without it.

**Friction.** A heading used in findings for a point where using the public Crux interface took extra work, was
unclear or was blocked.

**Mutation run.** A check of a test: change the code on purpose and see whether the test fails. The time
synchronisation note (`docs/framework/findings/s5-time-synchronisation.md`) records five such runs of the time policy.

## Wording that differs between files

These are differences that a reader may trip over. Each is explained here and the files are kept as they are.

- The notes in `docs/framework/findings/` and `docs/framework/history/` name the build configurations of their time (`workload` to
  `management`, step ids S1 to S6) and the files of those configurations. They are records; the current builds are
  `base` and `minimal`.
