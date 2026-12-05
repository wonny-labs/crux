# Crux documentation map

This page is the one map of the Crux documentation, framework included.
It tells each role which pages to read first, which to read when a task needs them, and which to skip.
Start at the [repository README](../README.md) for what Crux is, the quick start, and the choice between the Zephyr path and the Linux path.
The code and CI at your revision are authoritative.

| You | Your lists |
| --- | --- |
| Build a product on Crux, with or without the framework | [Application developer](#application-developer) |
| Change Crux itself: a component, a check, the framework or a document | [Platform contributor](#platform-contributor) |
| Maintain a product repository, or a family repository that shares boards, drivers or vendor kits across products | [Product repository and family repository](#product-repository-and-family-repository) |

The topic sections after the role lists hold every current page.
Records of single studies, runs and reviews are listed only under [Studies and records: skip unless](#studies-and-records-skip-unless).

## Application developer

You compose a product on Crux.
You build product firmware on Zephyr, and you build and test Crux and your portable product code on Linux.
Today the Linux providers serve development and tests; a Linux product environment is not yet implemented ([Choose a path](../README.md#choose-a-path)).

### Read first

1. [Getting started](getting-started.md): the clone, the folder layout and the Dev Container set-up; start with [the normal path](getting-started.md#the-normal-path).
2. [Tutorial: your first build and sample](tutorial.md): samples on Linux, on `native_sim` and on your board.
   The first success on Linux is [Run Hello Crux on Linux](tutorial.md#2-run-hello-crux-on-linux).
   The first success on Zephyr, without a board, is [Run Hello Crux on `native_sim`](tutorial.md#7-run-hello-crux-on-native_sim).
3. [Choosing an API](choosing-an-api.md): the rule for where each kind of product code goes: the operating system's own API, a Crux service, or plain C in the product's own domain.
4. [Architecture overview](architecture.md): the three layers of a product, component ownership and the capability inventory.
5. [Component readiness](component-readiness.md): for each component, which environments and which evidence exist, its provisional tier, and what is missing.

### Read when

- You build and test Crux with CMake on Linux, or consume it from another CMake project: the [Build and Integration Guide](build.md). Its section [Testing a consumer application](build.md#testing-a-consumer-application) covers the tests of your own code.
- You use a platform service: [Use a platform service](#use-a-platform-service).
- You run samples or images on a board: [Set up and build](#set-up-and-build).
- Your product stores files or settings: the [File composition interface](file-composition-interface.md), the [File contract](file-contract.md) with its [LittleFS mapping](file-contract.md#littlefs-block-device-mapping), and the [eMMC and Reliance Edge composition](emmc-reliance-composition.md).
- You add remote management: [Secure management](#secure-management).
- You add secure boot or firmware update: [Secure boot and firmware update](#secure-boot-and-firmware-update).
- You write a driver or bring up a board: [Add a board or a driver](#add-a-board-or-a-driver).
- You build on the optional framework: [Framework](#framework).

### Skip unless

- [Continuous integration](ci.md) and [Zephyr CI shards](ci-zephyr-shards.md): unless you run or change CI or a Jenkins job.
- The [test suites reference](../tests/suites.md): unless you look up what one suite proves.
- [Studies and records](#studies-and-records-skip-unless): unless a page you read links one for a fact or a decision.

## Platform contributor

You change Crux itself: a component, a check, the framework or a document.

### Read first

1. [CONTRIBUTING.md](../CONTRIBUTING.md): code ownership, public interfaces, the framework rules, Git and pull request conventions, review requirements.
2. The [test guide](../tests/README.md): the checks to run before a pull request and how to run one test.
3. The [composition interface rules](composition-interfaces.md), the [native-free consumer boundary](native-interface-policy.md) and the [coding guidelines](coding-guidelines.md).

### Read when

- You add a component: [Adding a component](adding-a-component.md), a new Core component under `components/`, from the owner's decision to the pull request.
- You change a component: its contract under [Use a platform service](#use-a-platform-service).
- You name something: the [naming registry](naming-registry.md) of family-repository tags.
- You take code or a dependency from upstream: the [dependency review procedure](dependency-review.md).
- You change CI: [Continuous integration](ci.md) and [Zephyr CI shards](ci-zephyr-shards.md).
- You change static analysis or coding rules: [static analysis of target code](coding-guidelines.md#static-analysis-of-target-code) and the [MISRA C position](coding-guidelines.md#misra-c-position).
- You change a documentation page: the [documentation guidelines](documentation-guidelines.md) give the review checklist, one purpose per page and one home per fact.
- You change the framework: [Change the framework](#change-the-framework).
- You need the reason behind a rule: [Decisions](#decisions).
- An AI agent works on the change: [AGENTS.md](../AGENTS.md).

### Skip unless

- The guides for product teams, such as the [Product Composition Guide](product-composition.md): unless your change affects how a product consumes Crux.
- [Studies and records](#studies-and-records-skip-unless): unless a decision or a review asks you to check what a study found.

## Product repository and family repository

You maintain a repository that consumes Crux: a product repository started from the template, or a family repository that shares boards, drivers or vendor kits across products.

### Read first

1. The [Product Composition Guide](product-composition.md) and the [product template](../templates/product/README.md): repository layout, west manifest, versions and release.
2. [Shared boards and drivers across products](shared-hardware-modules.md), when several products share boards or drivers.
3. [Vendor kits across repositories](vendor-kits.md), when products compile vendor kits delivered on more than one line.

### Read when

- You release: [Security, releases and CRA work](#security-releases-and-cra-work).
- You add a board page: [section 6 of the documentation guidelines](documentation-guidelines.md#6-onboarding-and-board-pages) says what a product repository links and what it keeps.
- You write driver code in the product: [Zephyr and driver code in a product repository](coding-guidelines.md#zephyr-and-driver-code-in-a-product-repository), the [driver review checklist](driver-review-checklist.md) and the [contribution guide template](../templates/product/CONTRIBUTING.md).
- You name a family repository or its tags: the [naming registry](naming-registry.md).
- You start a product on the framework: [Framework](#framework).

### Skip unless

- The pages for platform contributors, such as [Adding a component](adding-a-component.md): unless you change Crux itself.
- [Studies and records](#studies-and-records-skip-unless): unless a page you read links one.

## Set up and build

- [Getting started](getting-started.md): the clone, folder layout, Windows with WSL2, proxies, and the Dev Container set-up.
- [Tutorial: your first build and sample](tutorial.md): from the Dev Container to samples on Linux, on `native_sim` and on your board.
- [Samples](../samples/README.md): every sample folder, whether it runs on its own, and how to run it.
- [Boards](boards/README.md): one page per board with its target, switches and jumpers, probe and connection, flash and debug, recovery and limits.
- [J-Link board route on Linux and WSL2](board-jlink-usbipd.md): attach the probe, `scripts/bootstrap.sh board-host`, the J-Link package, then `west flash` and `west debug` from the Dev Container.
- [RTT log and shell in development images](rtt-development-console.md): Zephyr logging and the shell over the J-Link instead of a serial port, never in a release image.
- [Build and Integration Guide](build.md): Linux and Zephyr builds, external CMake applications and provider selection.
- [Test guide](../tests/README.md): the checks to run before a pull request and how to run one test. The [test suites reference](../tests/suites.md) lists every suite and what it proves.
- [Continuous integration](ci.md): the fast, full and nightly tiers, the rules that pick their checks, the entry point that GitHub Actions and Jenkins call, and how to set up a Jenkins job: stages, stage switches, agent pre-check and common errors. [Zephyr CI shards](ci-zephyr-shards.md) gives the layout of the parallel Zephyr jobs.

## Add a board or a driver

- [Porting Crux to a new board](porting-to-a-new-board.md): the test ladder, what to review, a checklist and a first-board-run outline.
- [Writing a product driver](writing-a-product-driver.md): module layout, binding, driver, emulator and `native_sim` tests, and the hardware scenario that stays gated.
- [Zephyr and driver code in a product repository](coding-guidelines.md#zephyr-and-driver-code-in-a-product-repository) and the [driver review checklist](driver-review-checklist.md). A [contribution guide template](../templates/product/CONTRIBUTING.md) is part of the product template.
- [Board image profiles](board-image-profiles.md): the registered images that the board test tooling may program and restore.
- [Boards](boards/README.md): adding a board page once a board runs.
- Physical gates: the procedures for the [microSD](microsd-physical-gate.md) and the [eMMC with Reliance Edge](emmc-reliance-physical-gate.md) board runs. Neither approves a board operation.

## Use a platform service

A contract page defines one component's public behaviour, its limits and its validation.
The records of the tests behind a contract are under [Studies and records](#studies-and-records-skip-unless).

| Area | Pages |
| --- | --- |
| Time | [Time contract](time-contract.md), [CPU busy-wait](time-busy-wait.md) |
| Execution and messaging | [Thread and Sync](thread-sync.md), [messaging](messaging-contract.md) |
| Communication and networking | [Serial](serial-contract.md), [networking](networking-contract.md) |
| Storage and configuration | [File](file-contract.md), [Configuration](configuration-contract.md), [File root binding](file-composition-interface.md), [eMMC on Reliance Edge](emmc-reliance-composition.md) |
| Diagnostics and system | [Logging](logging-contract.md), [system health and reset](design/system-health-design.md) |
| Device I/O (use Zephyr's APIs: see [Choosing an API](choosing-an-api.md)) | [GPIO](gpio-contract.md), [I2C](i2c-contract.md), [SPI](spi-contract.md) |
| Boot and update | [Image state contract](image-state-contract.md), [update agent contract](update-agent-contract.md) |

### Secure management

A product team that consumes Crux as a west module starts with [Secure management in a product](management-in-a-product.md): what to enable, what is not built, limits, tested clients and browsers, and the open decisions.
To judge what is verified before a product relies on it, read the [secure management review guide](secure-management-review.md).

| Topic | Pages |
| --- | --- |
| Terms | [Glossary](management-glossary.md): session channel and access session, provider and adapter, refuse and deny, route, listener, profiles |
| Accounts, roles, sessions and security events | [Access contract](access-contract.md), [credential store](credential-store.md), [security events](security-event-contract.md) |
| Management services | [Status and configuration services](status-configuration-services.md), [file service](file-service-contract.md), [network settings](network-settings-service.md), [reboot](reboot-service.md) |
| HTTPS web management | [HTTPS composition](https-composition.md), [web contract](web-contract.md), [sessions and login](web-session.md), [management APIs](web-management-apis.md), [packaged web assets](web-assets.md), [TLS certificate](tls-certificate.md), [API specification](../web/api/openapi.yaml) |
| Browser examples | [Web guide](../web/README.md) with the Preact and Angular examples, and [end to end on `native_sim`](web-e2e-native.md) |
| Command line over serial and SSH | [Command line contract](cli-contract.md), [SSH provider contract](ssh-provider-contract.md), [wolfSSH provider](ssh-wolf-provider.md), [command line over SSH](cli-over-ssh.md) |
| SFTP | [SFTP design](sftp-design.md) |
| The services together on `native_sim` | [Management composition](native-management-composition.md), [the services image](native-management-services.md) and [one image with HTTPS, SSH and SFTP](ssh-integrated-image.md) |
| Cryptography | [PSA crypto design](psa-crypto-design.md) |

## Secure boot and firmware update

1. The [boot overview](boot-overview.md), then the [secure boot and update review](secure-boot-and-update-review.md).
2. [Boot composition](boot-composition.md) and [taking the composition to an RT1062 product board](boot-porting-rt1062.md) (its eMMC variant is section 4), and the [eMMC boot path](boot-emmc-boot-path.md) design for the first-stage image and the RAM-resident bootloader.
3. Developer tools, not Crux interfaces: the [boot image inspection](boot-image-inspection.md) and the [boot reproducibility check](boot-reproducibility.md).
4. The [verification ladder](secure-boot-verification-ladder.md): which level of test can prove which claim.
5. The [board test procedure](secure-boot-board-test-procedure.md) and the [bench session kit](secure-boot-bench-session.md). Neither approves a board operation.

## Security, releases and CRA work

- SBOM and releases: the [SBOM section](product-composition.md#sbom) and [upgrades and security fixes](product-composition.md#upgrades-and-security-fixes) of the product composition guide, the [product release record](../templates/product/RELEASE.md), the [compatibility table](compatibility-table.md) and the [release bundle checker](release-bundle-checker.md).
- Dependencies and vulnerabilities: the [dependency review procedure](dependency-review.md). Its review records are under [Studies and records](#studies-and-records-skip-unless).
- Static analysis and coding rules: [static analysis of target code](coding-guidelines.md#static-analysis-of-target-code) and the [MISRA C position](coding-guidelines.md#misra-c-position).

- Reporting a vulnerability: the [security policy](framework/security.md) gives the private channels and the response times. It is the framework's policy and the only recorded route until the Crux security policy file (`SECURITY.md`) lands.

## Framework

The framework is the optional layer of Crux in `framework/` that starts the Crux services in a fixed order, supervises their health and hosts one application ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md)).
A product that composes the services itself does not need it.
It has two parts:

- **Framework:** common controller services your application builds on: web management over HTTPS, serial command line, time synchronisation, health supervision.
- **Starter template:** the [application template](../templates/product/README.md), the starting point of a product repository, copied once.

It is part of the Zephyr module `crux`.
It is for developers of device products.
It is not a finished product.
There is no release.
On a board, only boot log lines of the `base` image across resets are recorded ([Status and limits of the framework](#status-and-limits-of-the-framework)).

### What the framework provides

- **Startup:** one start function, `crux_framework_start()`, starts the services in a defined order, and a Kconfig switch leaves a service out.
- **Web management over HTTPS:** status and parameters, with a packaged web page.
- **Serial command line:** first-account setup, and operator commands such as reboot, recovery and factory reset behind a login.
- **Time synchronisation:** sets the Crux Time clock over SNTP (Simple Network Time Protocol).
- **Health supervision:** watchdog, boot counter and safe mode.

[Services of the base image](framework/capabilities.md) gives their policy, settings and limits, the build configurations and the code to read.

### Framework quick start

You do not need a board, and building the board image needs none either.
Supported: x86_64 Linux with Docker Engine, through the Dev Container;
[Set up without the Dev Container](framework/native-setup.md) is the alternative on Ubuntu 24.04.

1. Clone the repository and open it in Crux's Dev Container, as the framework's [Getting started](framework/getting-started.md#set-up-the-dev-container) describes.
2. The first start sets up the workspace, Zephyr and the Zephyr SDK by itself, which downloads several gibibytes (GiB).
   It is done when `scripts/bootstrap.sh status` prints `bootstrap: zephyr  ok`; any other state comes with the command that runs the step again.
3. Follow the [framework Tutorial](framework/tutorial.md): the host tests, one run of the `native_sim` scenarios of the base image with Twister (Zephyr's test runner) and one build of the base image for the NXP RT1060 evaluation board (EVKB).

Look a failure up by its message in [framework troubleshooting](framework/troubleshooting.md).
To run the base image by hand without a board, use [native-sim-interactive.md](framework/native-sim-interactive.md).

### Status and limits of the framework

- The GitHub Actions workflows in `.github/workflows` build the [build configurations](framework/capabilities.md#build-configurations) `minimal` and `base` for the board, run the framework's `native_sim` scenarios and measure static size only, not stack use, heap use or timing. The results are the checks of each commit; this page claims none. The `Jenkinsfile` at the repository root has a stage for each framework job, and no run of them on a Jenkins server is recorded.
- The application interface is at the lowest stability tier.
- It is not evidence for any Crux security claim; that evidence is in Crux.

The [roadmap](framework/roadmap.md) says what is built, which board results are recorded and why each limit stands.

### Boards of the framework

| Board | Board target | Probe | Page |
|---|---|---|---|
| NXP RT1060-EVKB Rev B evaluation board (EVKB for short) | `mimxrt1060_evk@B/mimxrt1062/qspi` | SEGGER J-Link | [Board bring-up](framework/board-bring-up.md) |

CI writes the same board target as `mimxrt1060_evk@B//qspi`, with the default SoC left out; Zephyr resolves both to the same target.
[Other boards](framework/board-bring-up.md#other-boards) says what a second board needs.
Run an image on a board only with the authorisation that the [board page](framework/board-bring-up.md) requires.

### Start a product on the framework

A product is a firmware repository outside this one.
It imports `crux`, the one Zephyr module of this repository, and adds its own application.
Start it from the [application template](../templates/product/README.md), a folder that a product team copies once, with the [framework overview](framework/design/controller-framework.md) for how a product joins the framework.
[`tests/framework/product_integration/west.yml`](../tests/framework/product_integration/west.yml) is the manifest of a fixture product that imports this repository in that way, and `run.sh` in the same folder builds and runs it on `native_sim`.
Read these Crux guides: [Choosing an API](choosing-an-api.md), [Composition interfaces](composition-interfaces.md), the [Product Composition Guide](product-composition.md) with its [product template](../templates/product/README.md), and [Component readiness](component-readiness.md).

### Change the framework

- Make a first change: [first-change.md](framework/first-change.md), then [CONTRIBUTING.md](../CONTRIBUTING.md) and the [framework checks](framework/contributing.md).
  [architecture.md](framework/architecture.md) says which directory holds what, how Crux is consumed and which threads run, with the [glossary](framework/glossary.md) for the terms; [composition-zone.md](framework/composition-zone.md) explains a failed boundary check.
- Add a capability, a service of the base image: [adding-a-capability.md](framework/adding-a-capability.md), with [architecture.md](framework/architecture.md) for the zones and port headers.
- Review: [reviewing.md](framework/reviewing.md), the three verdicts in [CONTRIBUTING.md](../CONTRIBUTING.md#pull-requests-and-review), and the [files that need a reviewed change](framework/adding-a-capability.md#files-that-need-a-reviewed-change).
- Look up how a capability behaves: [capabilities.md](framework/capabilities.md), the reference for the services of the base image, the build configurations and the code to read.
- Know why: the [capabilities](framework/capabilities.md), the [roadmap](framework/roadmap.md), [why a zone](framework/composition-zone.md#why-a-zone) and the [decision records](decisions/README.md).

### Where the framework's decisions are recorded

- **Rules for working here**: [CONTRIBUTING.md](../CONTRIBUTING.md), with the commands and CI jobs in the [framework checks](framework/contributing.md).
  [release.md](framework/release.md) covers tags and releases, and [security.md](framework/security.md) covers vulnerability reports.
- **Boundary rules and the reason for each allow-list entry**: [composition-zone.md](framework/composition-zone.md).
  The lists themselves are in `scripts/framework/check_boundary.py`.
- **Platform-wide decisions**: the decision records in `docs/decisions/` ([index](decisions/README.md)).
- **What exists and which board results are recorded**: the [roadmap](framework/roadmap.md), with the board records in `docs/evidence/framework/` (listed under [Studies and records](#studies-and-records-skip-unless)).
- **Tracking**: the issues and pull requests of the public repository.
- **Ownership**: the repository owner ([glossary](framework/glossary.md#people-and-board-procedures)).
  Licence: Apache-2.0 ([LICENSE](../LICENSE)).
  Ask a question or report a problem as an issue at <https://github.com/wonny-labs/crux/issues>; changes come as pull requests under the rules of [CONTRIBUTING.md](../CONTRIBUTING.md), and release notes per tag record what a release changes.

### Framework pages

Each framework page has one type; the [framework documentation guidelines](framework/documentation-guidelines.md) say how.

| Document | Type | What it is |
|---|---|---|
| [architecture.md](framework/architecture.md) | Explanation | How the repository is built: the source trees, how Crux is consumed, the threads, and why the evidence comes from CI. |
| [capabilities.md](framework/capabilities.md) | Reference | How the services of the base image behave: policy, settings and limits; the build configurations and the code to read. |
| [roadmap.md](framework/roadmap.md) | Reference | What is built on `main`, the static size per build configuration and the recorded board results. |
| [tutorial.md](framework/tutorial.md) | Tutorial | The first build and run: the host tests, the `native_sim` scenarios and the board image. |
| [getting-started.md](framework/getting-started.md) | Entry | Prerequisites, the Dev Container set-up and a first command. |
| [native-sim-interactive.md](framework/native-sim-interactive.md) | How-to guide | Run the base image on `native_sim` and operate it by hand: the serial command line in a terminal, web management in a browser. |
| [native-setup.md](framework/native-setup.md) | How-to guide | Set up on Ubuntu 24.04 without the Dev Container, run the scenarios and checks, and build the base image. |
| [troubleshooting.md](framework/troubleshooting.md) | Reference | A failure looked up by its message: cause, fix and the page that explains more. |
| [first-change.md](framework/first-change.md) | Tutorial | One small host-test change from branch to pull request. |
| [adding-a-capability.md](framework/adding-a-capability.md) | How-to guide | Add a capability (a service of the framework in the base image), with the checklist. |
| [reviewing.md](framework/reviewing.md) | Explanation | A checklist for the reviewer. |
| [composition-zone.md](framework/composition-zone.md) | Reference | The include rules of the composition and adapter zones. |
| [glossary.md](framework/glossary.md) | Reference | The words that this repository uses in a particular sense. |
| [documentation-guidelines.md](framework/documentation-guidelines.md) | Reference | The checklist, page types and homes for every page, and the check that guards them. |
| [dependencies.md](framework/dependencies.md) | Reference | What `west.yml` fetches, why, under which licence, and how the Crux import is narrowed. |
| [board-bring-up.md](framework/board-bring-up.md) | How-to guide | The RT1060-EVKB Rev B board route. |
| [contributing.md](framework/contributing.md) | Reference | The framework checks: the boundary trees, build and test, the CI jobs and tiers, the workspace manifest and the analysis scope. |
| [release.md](framework/release.md) | Reference | The release dry run, what the bundle holds and what a tag needs. |
| [security.md](framework/security.md) | Reference | How to report a vulnerability, the response times, and what the repository promises about support. |
| [security-advisory-template.md](framework/security-advisory-template.md) | Reference | The text of a private security advisory, or of the restricted Jira issue. |
| [design/controller-framework.md](framework/design/controller-framework.md) | Explanation | The framework: what it is, who does what, its services and how a product joins it. |
| [design/controller-framework-spec.md](framework/design/controller-framework-spec.md) | Reference | The framework's requirements, application interface, operating model, verification and decisions. |
| [design/controller-framework-platform-gaps.md](framework/design/controller-framework-platform-gaps.md) | Reference | The Crux constraints on the framework, with the Crux change that lifts each one. |
| [design/controller-framework-threat-model.md](framework/design/controller-framework-threat-model.md) | Reference | The framework's assets, interfaces, threats and Annex I applicability. |
| [templates/product/README.md](../templates/product/README.md) | How-to guide | Start a product repository from a copy of the application template. |

`docs/framework/README.md` and `docs/framework/repository-readme.md` only point to this section.

## Decisions

Platform-wide decisions are recorded as ADRs in [`decisions/`](decisions/README.md).
The research notes behind them are under [Studies and records](#studies-and-records-skip-unless).

Four approved designs live under `design/`.
They are current contracts: [Time design](design/time-design.md), [Logging design](design/logging-design.md), [Serial design](design/serial-design.md) and [System health design](design/system-health-design.md).

## Stability and terms

[Component readiness](component-readiness.md) gives each component's stability tier.
The [glossary](glossary.md) defines the terms and decision codes that the pages use.

## Studies and records: skip unless

Skip these pages unless a current page links one for a fact, or you review what a study found.
Each record states what one investigation, run, qualification or review found, and opens with its dated status line.
A record is not the home of current rules. Where a current page cites a record's decision, that decision applies.

- **Boot and update studies:** [boot and update](boot-update-investigation.md), [eMMC boot](boot-emmc-investigation.md), [bootloader update](boot-bootloader-update-investigation.md), the [eMMC backend prototype](boot-emmc-backend-prototype.md) and the [HAB status page](boot-hab-status.md), which says what exists for HAB.
- **Validation records of the contracts:** [configuration](configuration-validation.md), [configuration on `native_sim`](configuration-native-validation.md), [file](file-validation.md), [file on `native_sim`](file-native-validation.md), [logging](logging-validation.md), [messaging](messaging-validation.md), [serial](serial-validation.md) and [system health and reset](system-validation.md).
- **Storage studies:** [microSD composition](microsd-composition.md), [file service and credential store on Reliance Edge](emmc-reliance-file-service-assessment.md), [storage configuration assessment](storage-configuration-assessment.md), [settings error investigation](settings-error-investigation.md), [Flash safety proof of concept](flash-safety-poc.md), [Flash safety acceptance](flash-safety-acceptance.md) and [Flash XIP evidence](flash-xip-evidence.md).
- **RT1060-EVKB management image:** the [feasibility report](rt1060-management-image-feasibility.md), the [bench image plan](rt1060-bench-image-plan.md), the [bench freeze and capture design](rt1060-bench-freeze-and-capture-design.md), the [file backend](rt1060-bench-file-backend.md), the [first account](rt1060-bench-first-account.md), the [network buffers](rt1060-bench-network-buffers.md), [RSA trimmed from the image](rt1060-bench-trim-rsa.md), [Wolf profile entropy](rt1060-wolf-entropy.md), the [TCP initial sequence number that fails closed](rt1060-isn-fail-closed.md) and the [Mbed management image](rt1060-mbed-management-image.md).
- **Other boards and physical work:** [RT1170-EVK feasibility](rt1170-evk-a1-feasibility.md) (software only), the [networking physical preparation](networking-physical-preparation.md) and the [physical verification plan](physical-verification-plan.md).
- **Security and dependencies:** [PSA crypto qualification](psa-crypto-qualification.md), the dependency review records for [Mbed TLS](dependency-review-mbed-tls-4.1.1.md), [the wolf projects](dependency-review-wolf-pins.md) and [FatFs](dependency-review-fatfs-r0.16.md), and the [static-analysis coverage](static-analysis-coverage.md).
- **Tests, tools and web examples:** the [test foundation decisions](test-foundation-proposal.md), [upstream reuse](upstream-reuse.md), the web [configuration flow](web-config-flow.md) and [advanced flows](web-advanced-flows.md).
- **Research, plans and history:** the [research notes](research/platform-direction-review.md) behind the decisions, the proposals in [`plans/`](plans/README.md), and the drafting and approval records of five decision records, indexed in [history/README.md](history/README.md). Earlier wording of a page, superseded proposals and run notes are in Git history.
- **Evidence:** the [implementation status](implementation-status.md) and the [baseline](baseline.md) of the initial milestones, and the [framework board records](evidence/framework/README.md), the two board records of the framework's images, kept unchanged.

## Status and limits

Crux is not production-qualified, not an installable SDK, and has no release or tag: products pin a source revision. Per-component evidence is in [Component readiness](component-readiness.md).
