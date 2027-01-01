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

The topic sections after the role lists hold every current Crux page; the framework pages have their own list, linked under [Framework](#framework).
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

### Read when

- You have run Hello Crux and want to operate a full image without a board: [Run the base image on your PC](framework/native-sim-interactive.md), with its serial command line and web management on `native_sim`. It is for development only. It first needs the framework's west manifest and the west group `crux-secure-management` ([steps 3 and 4 of the framework tutorial](framework/tutorial.md#3-switch-the-workspace-to-the-frameworks-manifest)).
- You need the layers of a product, component ownership or the capability inventory: the [Architecture overview](architecture.md).
- You check what a component offers in each environment, its evidence and its provisional tier: [Component readiness](component-readiness.md).
- You build and test Crux with CMake on Linux, or consume it from another CMake project: the [Build and Integration Guide](build.md). Its section [Testing a consumer application](build.md#testing-a-consumer-application) covers the tests of your own code.
- You use a platform service: [Use a platform service](#use-a-platform-service).
- You run samples or images on a board: [Set up and build](#set-up-and-build).
- Your product stores files or settings: the [File composition interface](file-composition-interface.md), the [File contract](file-contract.md) with its LittleFS mappings on a [block device](file-contract.md#littlefs-block-device-mapping) and on a [flash disk partition](file-contract.md#littlefs-on-a-flash-disk-partition), and the [eMMC and Reliance Edge composition](emmc-reliance-composition.md).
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
- You choose a term, or write a comment, a log line, a Kconfig option, a script or a test: [Terms, names, comments and messages](terms-names-and-messages.md).
- You take code or a dependency from upstream: the [dependency review procedure](dependency-review.md).
- You change CI: [Continuous integration](ci.md) and [Zephyr CI shards](ci-zephyr-shards.md).
- You change static analysis or coding rules: [static analysis of target code](coding-guidelines.md#static-analysis-of-target-code) and the [MISRA C position](coding-guidelines.md#misra-c-position).
- You change a documentation page: the [documentation guidelines](documentation-guidelines.md) give the review checklist, one purpose per page and one home per fact.
- You change the framework: [I want to change code](framework/README.md#i-want-to-change-code) in the framework page list.
- You need the reason behind a rule: [Decisions](#decisions).
- An AI agent works on the change: [AGENTS.md](../AGENTS.md).

### Skip unless

- The guides for product teams, such as the [Product Composition Guide](product-composition.md): unless your change affects how a product consumes Crux.
- [Studies and records](#studies-and-records-skip-unless): unless a decision or a review asks you to check what a study found.

## Product repository and family repository

You maintain a repository that consumes Crux: a product repository started from the template, or a family repository that shares boards, drivers or vendor kits across products.

### Read first

1. The [Product Composition Guide](product-composition.md): repository layout, west manifest and versions.
   An application can use Crux Core directly or use the optional framework: start a product with the framework from the [application template](../templates/product/README.md); the [Core product sample](../samples/core_product/README.md) shows a product that uses Crux Core without the framework. [Choose a starting point](../templates/product/README.md#choose-a-starting-point) compares what each provides.
2. [Shared boards and drivers across products](shared-hardware-modules.md), when several products share boards or drivers.
3. [Vendor kits across repositories](vendor-kits.md), when products compile vendor kits delivered on more than one line.

### Read when

- You add, pin or upgrade a dependency, or move the Crux pin: [Managing a product's dependencies](product-dependencies.md).
- You must change code you do not own, such as Zephyr, a module or a vendor delivery: [Modifying third-party code in a product](third-party-code.md).
- You release: [Releasing a product](product-release.md), and [Security, releases and CRA work](#security-releases-and-cra-work).
- You add a board page: [section 6 of the documentation guidelines](documentation-guidelines.md#6-onboarding-and-board-pages) says what a product repository links and what it keeps.
- You write driver code in the product: [Zephyr and driver code in a product repository](coding-guidelines.md#zephyr-and-driver-code-in-a-product-repository), the [driver review checklist](driver-review-checklist.md) and the [contribution guide template](../templates/product/CONTRIBUTING.md).
- You name a family repository or its tags: the [naming registry](naming-registry.md).
- You word log lines, Kconfig options or test names in the product: [Terms, names, comments and messages](terms-names-and-messages.md).
- You start a product on the framework: [Framework](#framework).

### Skip unless

- The pages for platform contributors, such as [Adding a component](adding-a-component.md): unless you change Crux itself.
- [Studies and records](#studies-and-records-skip-unless): unless a page you read links one.

## Set up and build

- [Getting started](getting-started.md): the clone, folder layout, Windows with WSL2, proxies, and the Dev Container set-up.
- [Tutorial: your first build and sample](tutorial.md): from the Dev Container to samples on Linux, on `native_sim` and on your board.
- [Maintain the Dev Container](dev-container.md): rebuild it, fetch the full history of the west projects, set up a second workspace, and use or publish a prebuilt image.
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
- [Zephyr and driver code in a product repository](coding-guidelines.md#zephyr-and-driver-code-in-a-product-repository) and the [driver review checklist](driver-review-checklist.md). A [contribution guide template](../templates/product/CONTRIBUTING.md) is part of the application template.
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
| Diagnostics and system | [Logging](logging-contract.md), [log files](logging-contract.md#file-log), [remote syslog](logging-contract.md#remote-syslog), [system health and reset](design/system-health-design.md) |
| Device I/O (use Zephyr's APIs: see [Choosing an API](choosing-an-api.md)) | [GPIO](gpio-contract.md), [I2C](i2c-contract.md), [SPI](spi-contract.md) |
| Boot and update | [Image state contract](image-state-contract.md), [update agent contract](update-agent-contract.md) |

### Secure management

A product team that consumes Crux as a west module starts with [Secure management in a product](management-in-a-product.md): what to enable, what is not built, and limits.
To judge what is verified before a product relies on it, read the [secure management review guide](secure-management-review.md): the evidence for each part, tested clients and browsers, what CI covers, and the open decisions.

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

1. The [boot overview](boot-overview.md), then the [secure boot and update review](secure-boot-and-update-review.md). A product team builds an image for MCUboot and signs it with its own key by following [secure boot and update in a product](boot-in-a-product.md). That how-to does not validate the image on a board and does not cover field update: board validation follows the [board test procedure](secure-boot-board-test-procedure.md) in step 5, and the parts a product needs for field update are listed in [What your product builds itself](boot-in-a-product.md#what-your-product-builds-itself).
2. [Boot composition](boot-composition.md) and [taking the composition to an RT1062 product board](boot-porting-rt1062.md) (its eMMC variant is section 4), and the [eMMC boot path](boot-emmc-boot-path.md) design for the first-stage image and the RAM-resident bootloader.
3. Developer tools, not Crux interfaces: the [boot image inspection](boot-image-inspection.md), the [boot reproducibility check](boot-reproducibility.md) and [HAB signing of MCUboot offline](boot-hab-signing.md).
4. The [verification ladder](secure-boot-verification-ladder.md): which level of test can prove which claim.
5. The [board test procedure](secure-boot-board-test-procedure.md) and the [bench session kit](secure-boot-bench-session.md). Neither approves a board operation.

## Security, releases and CRA work

- SBOM and releases: the [SBOM section](product-composition.md#sbom) of the product composition guide, [upgrades and security fixes](product-dependencies.md#upgrades-and-security-fixes), [Releasing a product](product-release.md) with its [Before you ship](product-release.md#before-you-ship) checklist of development defaults, the [product release record](../templates/product/RELEASE.md), the [compatibility table](compatibility-table.md) and the [release bundle checker](release-bundle-checker.md).
- Dependencies and vulnerabilities: the [dependency review procedure](dependency-review.md). Its review records are under [Studies and records](#studies-and-records-skip-unless).
- Static analysis and coding rules: [static analysis of target code](coding-guidelines.md#static-analysis-of-target-code) and the [MISRA C position](coding-guidelines.md#misra-c-position).

- Reporting a vulnerability: the [security policy](framework/security.md) gives the private channels and the response times. It is the framework's policy and the only recorded route until the Crux security policy file (`SECURITY.md`) lands. A private reporting route is not yet confirmed: the policy offers GitHub private reporting only when the Security tab shows it, and it publishes no contact address.

## Framework

The framework is the optional layer of Crux in `framework/` that starts the Crux services in a fixed order, supervises their health and hosts one application ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md)).
A product that composes the services itself does not need it.

- [Framework](framework/repository-readme.md): what the framework provides, its quick start, its status and limits, and its boards.
- [Framework page list](framework/README.md): every framework page by task, with its type, and where the framework's decisions are recorded.
- [Framework tutorial](framework/tutorial.md): the first build and run: tests, the `native_sim` scenarios and a build of the board image, with no board needed.

## Decisions

Platform-wide decisions are recorded as ADRs in [`decisions/`](decisions/README.md).
The research notes behind them are under [Studies and records](#studies-and-records-skip-unless).

Four approved designs live under `design/`.
The [Time design](design/time-design.md) gives the reasons for the Time API; some of its names differ from the code, and the [Time contract](time-contract.md) is the current contract.
The other three are current contracts: [Logging design](design/logging-design.md), [Serial design](design/serial-design.md) and [System health design](design/system-health-design.md).

## Stability and terms

[Component readiness](component-readiness.md) gives each component's stability tier.
The [glossary](glossary.md) defines the terms and decision codes that the pages use.

## Studies and records: skip unless

Skip these pages unless a current page links one for a fact, or you review what a study found.
Each record states what one investigation, run, qualification or review found, and opens with its dated status line.
A record is not the home of current rules. Where a current page cites a record's decision, that decision applies.

- **Boot and update studies:** [boot and update](boot-update-investigation.md), [eMMC boot](boot-emmc-investigation.md), [bootloader update](boot-bootloader-update-investigation.md), the [eMMC backend prototype](boot-emmc-backend-prototype.md) and the [HAB status page](boot-hab-status.md), which says what exists for HAB.
- **Validation records of the contracts:** [configuration](configuration-validation.md), [configuration on `native_sim`](configuration-native-validation.md), [file](file-validation.md), [file on `native_sim`](file-native-validation.md), [logging](logging-validation.md), [messaging](messaging-validation.md), [serial](serial-validation.md), [system health and reset](system-validation.md), [command line](cli-validation.md), [security events](security-event-validation.md), [SSH](ssh-validation.md), [SFTP](sftp-validation.md) and [TLS certificate](tls-certificate-validation.md).
- **Storage studies:** [microSD composition](microsd-composition.md), [file service and credential store on Reliance Edge](emmc-reliance-file-service-assessment.md), [storage configuration assessment](storage-configuration-assessment.md), [settings error investigation](settings-error-investigation.md), [Flash safety proof of concept](flash-safety-poc.md), [Flash safety acceptance](flash-safety-acceptance.md) and [Flash XIP evidence](flash-xip-evidence.md).
- **RT1060-EVKB management image:** the [feasibility report](rt1060-management-image-feasibility.md), the [bench image plan](rt1060-bench-image-plan.md), the [bench freeze and capture design](rt1060-bench-freeze-and-capture-design.md), the [file backend](rt1060-bench-file-backend.md), the [first account](rt1060-bench-first-account.md), the [network buffers](rt1060-bench-network-buffers.md), [RSA trimmed from the image](rt1060-bench-trim-rsa.md), [Wolf profile entropy](rt1060-wolf-entropy.md), the [TCP initial sequence number that fails closed](rt1060-isn-fail-closed.md) and the [Mbed management image](rt1060-mbed-management-image.md).
- **Other boards and physical work:** [RT1170-EVK feasibility](rt1170-evk-a1-feasibility.md) (software only), the [networking physical preparation](networking-physical-preparation.md) and the [physical verification plan](physical-verification-plan.md).
- **Security and dependencies:** [PSA crypto qualification](psa-crypto-qualification.md), the dependency review records for [Mbed TLS 4.1.1](dependency-review-mbed-tls-4.1.1.md) and [4.1.2](dependency-review-mbed-tls-4.1.2.md), [the wolf projects](dependency-review-wolf-pins.md), [wolfSSL 5.9.6](dependency-review-wolfssl-5.9.6.md) and [FatFs](dependency-review-fatfs-r0.16.md), and the [static-analysis coverage](static-analysis-coverage.md).
- **Tests, tools and web examples:** the [test foundation decisions](test-foundation-proposal.md), [upstream reuse](upstream-reuse.md), the web [configuration flow](web-config-flow.md) and [advanced flows](web-advanced-flows.md).
- **HTTPS and web management on `native_sim`:** the records of the [HTTPS composition](https-composition-validation.md), the [web contract](web-contract-validation.md), [packaged web assets](web-assets-validation.md), the [management composition](native-management-composition-validation.md), the [services image](native-management-services-validation.md) and the [web examples end to end](web-e2e-native-validation.md).
- **Research, plans and history:** the [research notes](research/platform-direction-review.md) behind the decisions, the proposals in [`plans/`](plans/README.md), and the drafting and approval records of five decision records, indexed in [history/README.md](history/README.md). Earlier wording of a page, superseded proposals and run notes are in Git history.
- **Evidence:** the [implementation status](implementation-status.md) and the [baseline](baseline.md) of the initial milestones, and the [framework board records](evidence/framework/README.md), the two board records of the framework's images, kept unchanged.

## Status and limits

Crux is not production-qualified, not an installable SDK, and has no release or tag: products pin a source revision. Per-component evidence is in [Component readiness](component-readiness.md).
