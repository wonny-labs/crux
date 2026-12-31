# Glossary

This page defines the terms and decision codes that the Crux documentation uses, the framework pages under `docs/framework/` included.
It is for every reader of those pages.
Each entry says how the repository uses the word, with the file where the use can be checked; where files differ, the entry says so.
The lifecycle of Thread, Sync and Serial is explained in the [Thread and Sync contract](thread-sync.md#freeze-for-new-product-code), each component's tier and removal in [Component readiness](component-readiness.md), and the stability tiers in [ADR-0001 Decision 4](decisions/0001-application-boundary-and-api-stability.md#decision-4-api-stability-and-change-policy).
The terms of the management services are in the [management glossary](management-glossary.md).

The sections are: product, platform and composition; framework and build configurations; boundary and zones; environments, builds and evidence; decisions; time; people and board procedures; terms from outside Crux; and wording that differs between files.

## Product, platform and composition

**Platform.** Crux, the embedded software platform in the repository [`crux`](https://github.com/wonny-labs/crux): "the platform" and "a platform milestone" mean Crux and its work, never Zephyr (the RTOS that Crux integrates) or a product's firmware.

**Portable component.** A Crux component, under `components/`, written in C17 and independent of Zephyr, board and vendor headers.
OS-specific code usually sits in its `ports/` directory.

**Public header.** A header under a component's `include/crux/`, included as `<crux/NAME.h>`.
It is the interface a product uses.

**Usage target.** The CMake target a consumer links to use a component, such as `crux::time`.
A usage target is not an installed package or a binary SDK.

**Provider.** The implementation behind a Crux interface for one environment, for example a Linux provider or a Zephyr provider.

**Zephyr-direct.** Product code that uses Zephyr's own APIs for OS and hardware facilities, such as threads, locks, queues, devices and buses, instead of going through a Crux wrapper.
The [developer rule](choosing-an-api.md) makes this the default for those facilities.

**Crux Core** (Core). The Crux components under `components/`, with their public headers, usage targets and Zephyr module selections, without the optional framework.
A product uses Core directly, as the [Core product sample](../samples/core_product/README.md) shows, or through the framework.
No Core component depends on the framework ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md#decisions) M4, F3).

**Execution shell** (shell). The product's environment code that owns the threads, queues and locks and is the only caller of the domain.
In a Zephyr product it is the product's Zephyr application, such as `zephyr/` of the [Core product sample](../samples/core_product/README.md), which calls it the Zephyr shell.
It is not the Zephyr Shell subsystem (`CONFIG_SHELL`), the interactive command line that `samples/time/shell` uses.
The split is close to the "functional core, imperative shell" pattern (documented but optional: the screencast [Functional Core, Imperative Shell](https://www.destroyallsoftware.com/screencasts/catalog/functional-core-imperative-shell), Destroy All Software, 2012).

**Composition.** The word has four meanings. The context says which one is meant:

1. Platform composition: the board- or project-specific configuration and initialisation that choose OS
   implementations and bind hardware resources, such as Kconfig, providers and device bindings
   ([architecture](architecture.md#architecture-model)).
2. The [composition zone](#boundary-and-zones), the directory `framework/compose`, where the framework holds the
   code that does that for File, for HTTPS management, for SSH and for the serial command line.
3. A [composition interface](#boundary-and-zones), a Crux header such as `<crux/file_zephyr.h>` that only
   composition code may include.
4. `tests/framework/fixture/image/src/composition.c`, with `composition_start()`: the clock check of `minimal`. It is not the composition zone
   and it includes no composition interface.

**Product.** Crux's sense: a firmware repository outside this repository that is built on Crux, imports
`crux`, with its [framework](#framework-and-build-configurations), and adds its application, as the
[product composition guide](product-composition.md) describes. This
repository is not a product. In the framework's source comments and build files, "product code", a "product-owned" header (one
that the framework's code declares), the "product's" Kconfig symbols (`CRUX_FRAMEWORK_`) and the "product's"
policy mean the framework's own code, as opposed to the Crux platform code.

**Application template.** The folder `templates/product` that a product team copies once to start a product repository: the west manifest, the template application, the release record and the driver and style kits.
See [templates/product/README.md](../templates/product/README.md).

**Template application.** The application of the application template, the folder `templates/product/app`.
It is the single maintained starter image of a product ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md) M2).

**Profile.** A named choice of what an interface is built on.
The [Sockets profile](#boundary-and-zones) is the set of POSIX socket headers of Crux's networking contract.
The Mbed TLS profile selects Mbed TLS for HTTPS.
The Mbed profile and the Wolf profile are the two TLS and PSA profiles; the framework's `native_sim` scenarios use the Mbed TLS modules.

**Mbed profile, Wolf profile.** The two sets of TLS and PSA libraries a composition can select: Mbed TLS with TF-PSA-Crypto, or wolfSSL with wolfPSA.
SSH needs the Wolf profile, or the Experimental pairing of Mbed TLS with wolfCrypt for SSH ([ADR-0034](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)).
See the [management glossary](management-glossary.md) and [Secure management in a product](management-in-a-product.md).

## Framework and build configurations

**Framework.** The optional layer of Crux in `framework/` above the components, part of the Zephyr module `crux` (`zephyr/module.yml`).
It starts the Crux services of a device in a fixed order, supervises their health and hosts one application.
Its start function is `crux_framework_start()` of `<crux/framework.h>`.
One Kconfig symbol, `CRUX_FRAMEWORK`, turns it on, and each service has a switch under it (`framework/Kconfig`).
Its sources are in `framework/` and its interface headers in `framework/include/`.
Its public headers form the framework interface category ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md), M4).

**Area words `framework` and `app`.** The framework's names inside the Crux namespace. A public function whose
first parameter is the application context (`crux_app_context_t *`) and a type that exists only for the hosted
application start with `crux_app_` (macros and enumerators `CRUX_APP_`), in `<crux/app.h>` and
`<crux/app_management.h>`; the [naming registry](naming-registry.md#registered-exceptions) lists the one exception, `crux_app_restart()`. Every other name, internal names included, starts with `crux_framework_` or
`CRUX_FRAMEWORK_`: the start function `crux_framework_start()` of `<crux/framework.h>`, the Kconfig symbols
(`CRUX_FRAMEWORK`), the CMake alias target `crux::framework` (a CMake target name, not a C++ namespace) and the
Twister ids `crux.framework.*`. Static functions need no prefix. The names that the former separate framework repository used, with the
prefix that check B-4 refuses, map to these in `scripts/framework/rename-map.tsv`.

**Service.** One part of the framework that a product can leave out with its Kconfig switch: health supervision, web
management over HTTPS, the serial command line, SSH and SFTP, time synchronisation over SNTP, network settings and the
operator reboot (`CRUX_FRAMEWORK_*` in `framework/Kconfig`). A service composes one or more Crux components.

**Build configuration.** A named set of Kconfig fragments and devicetree overlays that builds one image of `tests/framework/fixture/image/`.
The framework has two, each with a CI build job named after it, its own row in the `Budget` matrix and in
`tests/framework/fixture/image/budgets/limits.json`, and a row in the [capabilities](framework/capabilities.md#build-configurations) table:

- `base`: the image with web management, the serial command line, time synchronisation and health supervision, and no
  application. It has no SSH, which cannot share an image with web management at the pinned Zephyr. Products build on it
  and testers run it.
- `minimal`: a build check of Crux and Zephyr alone, with no framework service, and the first build a new board must pass (specification 8.1, D13).

`base` is built from `tests/framework/fixture/image/prj.conf` with the fragment `tests/framework/fixture/image/conf/base.conf`, which turns on the framework's symbol,
and the overlays `boards/net.overlay`, `boards/management.overlay` and `boards/retained.overlay`; `minimal` is
`tests/framework/fixture/image/prj.conf` alone. `scripts/framework/build-board.sh` builds either. The [framework roadmap](framework/roadmap.md) says
where each one runs, and how a service is added is in [adding-a-capability.md](framework/adding-a-capability.md).

**Base image.** The image of the build configuration `base`.

**Capability.** A service as the recipe [adding-a-capability.md](framework/adding-a-capability.md) adds it: one thing that the
base image shows a product how to do with Crux. Earlier records use the word for the build configurations from
`workload` to `management`, which `main` does not build.

**Step.** In a CI workflow, one entry of a job (`framework.yml`). In the framework's [release.md](framework/release.md) the table "Step, Tool,
What fails the run" lists the actions of the release dry run. The [board records](evidence/framework/README.md)
also use step ids for the build configurations of that time: S2 is `net` and S3 is `file`.

**Stage.** A planning label that earlier records use for phases of the repository's own work. It is not a property of the code, and no current
document defines it. The board record of the `net` image (`docs/evidence/framework/s2-first-board-run.md`) says "an earlier platform stage", which means a phase
of Crux. The delivery stages of
the framework are a different thing, defined in the [specification](framework/design/framework-spec.md#82-delivery-stages).

## Boundary and zones

**Boundary.** The include rules of the framework's source trees, enforced by `scripts/framework/check_boundary.py` in the CI
job `Boundary check`. There is no exception, waiver or per-file opt-out.

**Product include check.** The second include check of the `Boundary check` job: the script
`templates/product/check_domain_includes.py` of Crux, run in product mode. The framework pages call it "the
product include check". In product mode it fails on an include of one of the three headers that `FROZEN_CRUX_HEADERS` lists, or of the removed
`<crux/queue.h>`, in any C or C++ source under the repository, tests included. CI runs it twice: from a downloaded copy of the script, and through
the wrapper `check-includes.sh` of Crux, which calls the same script. The first check, `scripts/framework/check_boundary.py`,
belongs to the framework. See [composition-zone.md](framework/composition-zone.md#running-the-check).

**Adapter zone.** The directory `framework/ports/zephyr`, the place that creates the framework's threads, sleeps, queries an
SNTP server and carries out the health supervision, using Zephyr calls directly. It implements port headers of
`framework/src`, such as `framework/src/time_sync_port.h`. It may include the Zephyr headers of
`FRAMEWORK_OS_ZEPHYR_HEADERS` in `scripts/framework/check_boundary.py` (`zephyr/kernel.h`, `zephyr/net/sntp.h` and the
supervision headers), and no Sockets profile, POSIX or composition header. `framework/ports/zephyr/time_sync_zephyr.c` includes
the SNTP header. See [composition-zone.md](framework/composition-zone.md#the-adapter-zone).

**Composition zone.** The directory `framework/compose`. The one place that mounts a file system and binds it
to Crux File with the composition interface `<crux/file_zephyr.h>`, the place that starts HTTPS management with
the Web composition interface `<crux/web_zephyr.h>`, the place that starts SSH and SFTP with
`<crux/ssh_zephyr.h>`, and the place that starts the serial command line with `<crux/cli_zephyr.h>`. It may include three Zephyr headers, `zephyr/fs/fs.h`, `zephyr/devicetree.h` and
`zephyr/net/tls_credentials.h`. It implements port headers such as `framework/src/storage_port.h`,
`framework/src/management_port.h` and `framework/src/cli_port.h`.
"Composition" has [four meanings](#product-platform-and-composition). Here the composition zone holds the
framework code that does what Crux calls composition (meaning 1). Do not confuse `tests/framework/fixture/image/src/composition.c`, the clock
check of `minimal`, with the zone.

**Composition interface.** A Crux header that names a provider and is meant for composition code only,
for example `<crux/file_zephyr.h>` with the CMake target `crux::file_zephyr`, or `<crux/web_zephyr.h>`
with `crux::web_zephyr`. It is the one formal way composition code reaches a provider that must be bound to Zephyr resources ([rules](composition-interfaces.md)).
Crux publishes these
under `components/*/ports/*/include/crux/`, apart from the public headers. In the framework, only the composition zone may include
one.

**Port header.** A header that the framework core `framework/src` declares and a zone implements: for example
`framework/src/time_sync_port.h` (implemented in `framework/ports/zephyr`), and `framework/src/storage_port.h` and
`framework/src/management_port.h` (both implemented in `framework/compose`). It includes ISO C only, so it stays inside the rules of its tree. The declaring code calls
it; the linker joins the two sides.

**Frozen headers.** The three public Crux headers `<crux/thread.h>`, `<crux/sync.h>` and `<crux/serial.h>`
(`FROZEN_CRUX_HEADERS` in `scripts/framework/check_boundary.py`). Every framework tree but the composition zone fails on them although
they are public, because the framework uses Zephyr directly for threads. Crux marks these headers
`frozen for new product code`: no new features, existing users keep working, and any deprecation waits for a
separate decision ([Choosing an API](choosing-an-api.md)). The
framework's rule goes further and refuses them in every tree but the composition zone. Crux publishes no `<crux/queue.h>`, so it is not on the list; the check refuses it with `--crux-root` as a name that Crux does not
publish.

**Sockets profile.** The set of standard POSIX socket headers that Crux's networking contract lists
(`SOCKET_PROFILE` in `scripts/framework/check_boundary.py`: `sys/socket.h`, `netinet/in.h`, `arpa/inet.h`,
`poll.h`, `fcntl.h`, `unistd.h`, `errno.h`, `time.h`). No framework tree may include the ones that are not
ISO C headers; `errno.h` and `time.h` are also ISO C headers, so they are allowed in every tree. The base image
turns on the Crux targets `crux::sockets` and `crux::netif` (`tests/framework/fixture/image/conf/base.conf`), which the Crux services use.

## Environments, builds and evidence

**Linux.** The environment of the Linux providers: a developer machine or CI, for development and tests.
No Linux product environment exists.
The identifiers of this role keep the name `host`: the `host` and `host-sanitize` presets, `scripts/check-host.sh`, and directories such as `tests/framework/host` ([architecture](architecture.md#component-ownership-and-source-layout)).

**`native_sim`.** Zephyr's simulated board, which runs a Zephyr image as an ordinary process on the build machine, with emulated devices
instead of hardware: no Ethernet PHY, no microSD card, no hardware watchdog and no RT1060 is involved. The `base` job of
CI runs the scenarios in `tests/framework`, which need the Mbed TLS modules of the Crux manifest, with Twister for
`native_sim/native/64`. Each scenario builds the framework from the module; none boots the board image. A
`native_sim` result does not prove behaviour on a board: the reset cause and the retained region of the board are
facts that no board check has shown.

**EVKB.** The NXP i.MX RT1060 evaluation kit, revision B, the first board of the project, written "NXP RT1060-EVKB Rev B" in prose and
"RT1060-EVKB" in CI job names. It has QSPI NOR and a microSD slot and no eMMC.
CI passes it to `west build` as `mimxrt1060_evk@B//qspi`. In Zephyr's board naming that is the board
`mimxrt1060_evk`, its revision `B` (`@B`) and the variant `qspi`, with the default SoC left out between the two
slashes. An "EVKB build" means a cross-compile in CI. It never means a run.

**Evidence levels.** E1 Host test, E2 `native_sim`, E3 EVKB build, E4 physical board, as defined in [Component readiness](component-readiness.md#definitions).
None implies another.

**Bench image.** The management image built for the RT1060 EVKB board (`tests/zephyr/management_rt1060_compile`), described in [the bench image plan](rt1060-bench-image-plan.md).
Not a product image.

**west groups `crux-boot`, `crux-reliance`, `crux-secure-management`, `crux-serial-recovery`.** Optional groups of projects in `west.yml`, all off by default: MCUboot (`crux-boot`); zcbor for MCUboot's serial recovery (`crux-serial-recovery`); the Reliance Edge file system, GPLv2 (`crux-reliance`); and the TLS, PSA and SSH stacks of the management services, Mbed TLS, TF-PSA-Crypto, wolfSSL, wolfSSH and wolfPSA (`crux-secure-management`, off by default so that an ordinary workspace fetches no GPLv3 source).

**RAM load, trailer.** The MCUboot mode that copies the signed application to RAM and starts it there.
The trailer is the state area at the end of an image slot (magic, `image_ok`, `copy_done`) that MCUboot and the image-state contract read and write.

**Rollback protection.** A bootloader's refusal to start a firmware image older than a minimum stored on the device.
Rollback protection is not enabled in the bootloader. The update agent's experimental security counter check (gate G8, off by default) refuses an older image before it is staged ([update agent contract](update-agent-contract.md#security-counter-check-g8)).
Label: not verified.

**Security counter.** An integer in a signed firmware image, separate from its version number, that a device can compare with a stored minimum for rollback protection.
Label: not verified.

**Stored minimum.** The lowest security counter that a device accepts, kept in non-volatile storage and never lowered. "Stored minimum" is Crux's term; RFC 9124 (SUIT information model, section 3.2) calls the standard concept a monotonic sequence number, and a device rejects a number smaller than the one it holds. The update agent raises it after a confirmed trial boot ([update agent contract](update-agent-contract.md#security-counter-check-g8)).
Label: standard (RFC 9124, 3.2 "Monotonic Sequence Number").

**HAB.** The i.MX RT boot ROM's check of the first-stage image.
See the [HAB status page](boot-hab-status.md).

**Baseline gate.** The CMake option `-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON`, which every CI build of the
framework's board image passes. It makes the Crux module refuse a Zephyr that is not the verified baseline
([release.md](framework/release.md), the Build row). The gate is in the Crux module, not in the framework. One quirk: CMake prints that
the variable was "not used by the project" even when the gate passes.

**Workspace.** The west workspace: the parent folder that holds the clone `crux` next to `.west/` and
the projects that the manifest fetches (`zephyr/`, `modules/`). The Dev Container mounts it at
`/workspace`, as [Getting started](getting-started.md#2-folder-layout) describes.

**Dev Container.** Crux's development container, `.devcontainer/`: an Ubuntu 24.04 image with the build tools, and
`scripts/bootstrap.sh`, which sets up the workspace and the Zephyr SDK. VS Code opens it with **Dev Containers:
Reopen in Container**. The framework has no container of its own ([framework Getting started](framework/getting-started.md#dev-container)).

**Host tests.** The plain C tests of `tests/framework/host`, built with CMake and run with CTest on the build machine, with no
Zephyr. They run on Linux, and also on macOS.

**Pin.** A full commit in a west manifest that fixes the revision of a project, never a branch or a tag. Crux's
`west.yml` pins Zephyr and the modules. The framework pins no Crux commit; a product pins Crux in its own
manifest. `west crux-pins` checks the pins in CI ([framework checks](framework/contributing.md#the-workspace-manifest)).

**Hashes and numbers.** Short hashes, pull request numbers and issue numbers (for example "pull request 50",
"#44") name the history of the public repository `wonny-labs/crux` on GitHub, or of the former separate
framework repository in older framework records. The facts that matter are stated in the text next to them, and the documents do not depend on the content
of an issue.

**Finding.** A point that a review raises (see PASS, REVISE and ESCALATE). The two
[board records](evidence/framework/README.md) label each statement: Measured and Not shown (the `net` record), and
Recorded and Not shown (the `base` record, where "Recorded" means stated in the issue that reported the run). A record
is kept as written, so each names the revision it was read at.

**Budget.** The static resource check. The `Budget` job in `.github/workflows/framework.yml` builds `minimal` and
`base`, reads the memory region table and the ROM and RAM reports, and `scripts/framework/budgets/check.py` compares them
with `tests/framework/fixture/image/budgets/limits.json`, which declares a minimum percentage of free space per region for each
configuration (25 percent, confirmed by the owner). `scripts/framework/budgets/delta.py` then compares the same
numbers with `tests/framework/fixture/image/budgets/baseline.json` and warns, without failing the job, when one grows by
2 percent or more. It measures size only, not stack use, heap use or timing. A new
configuration needs a row in the limits file first, because the checker fails one that has none.

**Scenario.** One Zephyr test application under `tests/framework/<name>`, with a `testcase.yaml` for Twister. A
scenario is a ztest application or runs on Twister's console or pytest harness, and some build one image per case
(`storage_port` has two). `tests/framework/fixture` and `tests/framework/common` are shared sources, not scenarios.

## Decisions

**ADR.** Architecture decision record: one platform-wide decision with its context, options, trade-offs and the recorded decision ([index](decisions/README.md)).

**Decision codes.** Codes such as P3, R4, O4, D10, I5 and Q2: a letter and a number name a row in one decision record or proposal. The letter depends on the document.
**P1 to P10** are the platform decisions of [ADR-0002](decisions/0002-platform-direction-zephyr-execution-crux-services.md).
**R1 to R6** are the results of [ADR-0003](decisions/0003-p9-result-services-keep-narrow-thread-sync.md).
**D1 to D10** are the owner decisions at the end of [ADR-0001](decisions/0001-application-boundary-and-api-stability.md#owner-decisions) (other pages, such as the secure boot development plan, have their own D rows: read the document that is linked beside the code).
**I1 to I9** and **Q1 to Q9** are the decisions and open questions of the [image state contract proposal](plans/image-state-contract-proposal.md).
**Q1 to Q8** in ADR-0006 are its own questions.
**O1 to O5** (with O4a) are the options of the [platform direction review](research/platform-direction-review.md#4-options): O1 is ADR-0001 as it is, O2 Zephyr only, O3 a full portable layer, O4a ADR-0001 with a real-time carve-out, O4 Zephyr for execution and Crux for services, O5 a documented POSIX subset.
ADR-0003 later reuses O2 and O4 for the internals of the services.
**C1 to C9** are the choices of ADR-0004 and **S1 to S9** those of ADR-0005.
**R1 to R8** and **O1 to O8** are also used for case identifiers inside the [image state contract](image-state-contract.md); those are local to that page.
A code that is local to one document is defined in that document.
Follow the link next to a code to find its row; a bare code does not decide anything by itself.

## Time

**Time Authority.** The part of a product that owns the realtime clock of Crux Time. Crux's Time contract
([time contract](time-contract.md)) says that the designated product Time Authority
coordinates native clock changes with any external time manager and owns source selection and stale
synchronisation callbacks, and that the authority header is not a runtime permission mechanism. That is why
Crux provides no SNTP client: the product chooses the time source ([composition-zone.md](framework/composition-zone.md)).
In code, `framework/src/time_sync.c` is the one file that calls the Crux Time authority
(`<crux/time_authority.h>`, with `crux_realtime_set()`).

## People and board procedures

**Owner.** The repository maintainer: whoever owns this repository on GitHub, the person who approves platform decisions and the merge of every pull request.
A team that works on its own copy names its own maintainer for that role.
The documents reserve to the owner: merging a pull request, tags,
GitHub Releases and forks (`CONTRIBUTING.md`), the release approval in the framework's [release.md](framework/release.md), filing a request in
Crux, and any board run ([board page](framework/board-bring-up.md)). A review `PASS` or a green CI result informs these
decisions and does not make them. "The project owner" and "the repository owner" (the wording of
[release.md](framework/release.md) and [security.md](framework/security.md)) mean the same role.

**Maintainer.** Not a separate role. The board record of the `net` image (`docs/evidence/framework/s2-first-board-run.md`) says "the repository maintainer" and means the owner.
No document gives rights to a "maintainer".

**Reviewer.** Someone who did not write the change and who reads the actual files and the check results, as
`CONTRIBUTING.md`, section "Pull requests and review", describes. The framework's checklist is in [reviewing.md](framework/reviewing.md).

**PASS, REVISE and ESCALATE.** The three results of an independent review, defined in `AGENTS.md`, section
"Independent review and historical decisions", which `CONTRIBUTING.md`, section "Pull requests and review", links. A
blocking finding is an unmet acceptance criterion, a broken rule of `AGENTS.md` or a factual error.

- `PASS`: there is no blocking finding.
- `REVISE`: there are blocking findings that the author can fix. The author fixes them and gets one re-check.
- `ESCALATE`: the owner has to decide.

Other findings go in the pull request. A `PASS` does not grant merge, scope, hardware or release authority:
merging a pull request needs the owner's approval.

**Files that need a reviewed change.** The framework pages' term for the files whose change a reviewer must look at
with care, because they hold the checks, the boundary lists, the manifests, the limits or the rules. The list is in
[adding-a-capability.md](framework/adding-a-capability.md#files-that-need-a-reviewed-change). `CONTRIBUTING.md` is the authority for
that list, and it states a rule for some of the files and none for the others.
The protected paths of the whole repository, which need the owner's explicit approval to change, are a separate list in `AGENTS.md`.

**AGENTS.md and CLAUDE.md.** Instructions for AI agents that work in this repository: what they may do on their own, what needs the owner's approval, which paths are protected, and which checks to run.
A human contributor reads [CONTRIBUTING.md](../CONTRIBUTING.md).

**Operator.** The person who runs a board procedure on a bench, under the owner's approval for that task. The
`net` board-run note uses the word for the person who ran the reviewed driver.
The [framework specification](framework/design/framework-spec.md#10-terms) uses the word in another sense: a person who uses device management after an Access login.

**Bench.** The physical setup of a board run: the board, its probe and UART adapter, the Ethernet cable and the
host peer. "Two runs on one bench" means the same board and the same setup both times.

**Gated procedure.** The fixed sequence of the `net` board runs: identify the board, program it, run the host checks,
restore. Its approvals and guard checks are recorded in `docs/evidence/framework/s2-first-board-run.md`, "Method". The
procedure and its driver are
not in this repository: the driver is the Crux target test driver, and the run records are kept privately.

**Accepted normal image.** The firmware that was on the board before a run and that the procedure puts back and
verifies afterwards. It is not part of this repository. The `net` note records its SHA-256 and size.

## Terms from outside Crux

**west.** Zephyr's tool for workspaces, builds and tests. A west manifest (`west.yml`) lists the projects of a
workspace and their revisions; a manifest group filter switches optional groups of projects on or off. This
repository uses `west init -l`, `west update`, `west build` and `west twister`.

**Twister.** Zephyr's test runner (`west twister`). It builds and runs the scenarios that `testcase.yaml` files
describe.

**ztest.** Zephyr's test framework. Each `native_sim` scenario is a ztest application.

**Sysbuild.** Zephyr's way to build several images, here MCUboot and the application, in one build.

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
framework's release dry run produces SPDX files from `west spdx` and parses them ([release.md](framework/release.md)).

**PHY and MDIO.** The PHY is the Ethernet physical-layer chip on the board. MDIO is the management interface
through which the Ethernet controller configures it. The Crux reference composition applies an "MDIO completion
correction" that `tests/framework/fixture/image/conf/base.conf` does not; the board runs of the `net` image, which used the same
`boards/net.overlay`, show the link coming up without it.

**Friction.** A heading used in the `net` board record for a point where using the public Crux interface took extra work, was
unclear or was blocked.

**Mutation run.** A check of a test: change the code on purpose and see whether the test fails.

## Wording that differs between files

These are differences that a reader may trip over. Each is explained here and the files are kept as they are.

- The [board records](evidence/framework/README.md) and earlier records name the build configurations of their time (`workload` to
  `management`, step ids S1 to S6) and the files of those configurations. They are records; the current builds are
  `base` and `minimal`.
- Some pages and the evidence level E1 name the Linux development and test environment "Host" or "Linux Host"; it is the [Linux](#environments-builds-and-evidence) environment.
