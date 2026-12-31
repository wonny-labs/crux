# Crux architecture

This page is for an application developer who needs the layers of a product, the owner of each part of the code and what each Crux capability offers, and for a platform contributor who extends Crux. It explains the structure of Crux; it does not describe one product's architecture and does not replace the API contracts.

For setup and initial builds, start with the [README](../README.md). For contribution rules, use [CONTRIBUTING](../CONTRIBUTING.md). Current supported behaviour is defined by the public headers, adopted capability contracts, and recorded validation evidence. Historical proposals do not override implemented contracts.

## Overview

Crux is a reusable embedded software platform for firmware products, such as controllers. It provides portable C components and platform services with written contracts, and build tooling.

Crux Core is the set of components under `components/`, with their public headers, usage targets and providers. The [framework](framework/repository-readme.md) is an optional layer in `framework/` above the components: it starts the Crux services in a fixed order, supervises their health and hosts one application. The framework uses Crux Core through public headers, usage targets and composition interfaces only, as a product does. So a product always uses Crux Core, either directly or through the framework. To use the framework, copy the [application template](../templates/product/README.md) once as the product repository; it is the only starting point that is copied as a product repository. Without the framework, the [Core product sample](../samples/core_product/README.md) shows the application structure: it is a folder of `crux` that builds in Crux's own west workspace, not a product repository. [Choose a starting point](../templates/product/README.md#choose-a-starting-point) compares the two.

A product lives in its own repository and imports Crux with west at a pinned commit. The product owns its behaviour, as plain C in its domain, and the adapters that call Zephyr directly for threads, queues, devices and buses. It also owns the platform composition: board configuration, Devicetree, Kconfig and provider selection. Crux owns the public contracts, the usage targets and the providers. Zephyr keeps the kernel, the drivers and board support. [Choosing an API](choosing-an-api.md) says where each kind of product code goes.

Product firmware is built on Zephyr. Zephyr's simulated board, `native_sim`, runs the Zephyr samples without hardware. Linux is for development and tests: Crux and the product's portable code are built and tested there. A Linux product environment is not yet implemented.

```mermaid
flowchart TB
    subgraph PRODUCT["Product repository"]
        direction LR
        DOM["Domain<br/>product behaviour in plain C"]
        ADP["Adapters and platform composition<br/>board configuration, Devicetree, Kconfig, providers"]
    end
    subgraph CRUX["Crux"]
        FW["Framework, optional<br/>start order, health supervision, one application"]
        CORE["Crux Core<br/>public contracts, usage targets, providers"]
        FW -->|"public headers, usage targets, composition interfaces"| CORE
    end
    ZEP["Zephyr<br/>kernel, drivers, board support"]
    LIN["Linux<br/>development and tests"]
    PRODUCT -.->|"optional: passes its descriptor"| FW
    DOM -->|"public headers and usage targets"| CORE
    ADP -->|"public headers and composition interfaces"| CORE
    ADP -->|"direct calls"| ZEP
    CORE -->|"Zephyr providers"| ZEP
    CORE -.->|"Linux providers"| LIN
    DOM -.->|"tests with fakes of its ports"| LIN
```

The sections below give the detail: [Scope and support boundaries](#scope-and-support-boundaries), the [Architecture model](#architecture-model) with the three layers of a product, [Component ownership and source layout](#component-ownership-and-source-layout) with the repository layout and each capability's integration, [Build and platform composition](#build-and-platform-composition) and [Extending Crux](#extending-crux).

## Scope and support boundaries

Crux is a reusable embedded software platform organised around small, component-owned capabilities, primarily using C17. A capability may instead qualify a standard API where that is the more appropriate boundary. The operating system keeps responsibility for kernels, drivers and board support.

The current development environments are a Linux Host build and Zephyr, including `native_sim` and the documented RT1060-EVKB Rev B QSPI configuration. Linux Host is a development and test environment, **not** a qualified Embedded Linux product variant. An EVKB cross-build is not proof of physical operation. A component is supported on a given environment only to the extent stated by its contract and validation record. Do not infer that every component has a Zephyr provider or has passed physical qualification.

## Architecture model

```mermaid
flowchart TB
    subgraph Product["Product application"]
        P["Portable application logic / common runtime consumer"]
        X["Platform composition: board, Kconfig, providers, resource setup"]
    end
    A["Crux-owned public APIs"]
    C["Component implementations: portable code and optional OS-specific ports"]
    S["Qualified standard APIs: Sockets profile"]
    N["Selected OS and device services"]
    P -->|"Crux public headers and usage targets"| A
    A --> C
    C -->|"When OS services are needed"| N
    P -->|"Approved standard headers and crux::sockets"| S
    S -->|"Direct standard API calls; no Crux socket wrapper"| N
    X -.->|"Selects implementations"| C
    X -.->|"Configures and initializes"| N
```

**Platform composition** is the board/project-specific configuration, initialisation and linkage that select OS-specific implementations and bind device resources. An application may contain both portable logic and platform composition code. These are responsibilities, not mandatory directories or additional abstraction layers. Here, **native** refers to OS-, SoC-, board- or vendor-specific APIs, resources and implementations, not a separate Crux architecture layer. The **native-free boundary** applies to portable application logic and common runtime consumers, not to platform composition.

Neither consumer path in the diagram authorises arbitrary native APIs in portable logic.

| Role | Owns | Boundary |
| --- | --- | --- |
| Product application | Application policy and assembly of portable logic with platform composition | Declare which code is portable and which belongs to platform composition |
| Portable application logic / common runtime consumer | Policy, state, workflows and calls to supported public contracts | No Crux private headers, provider selection, board identifiers or unqualified native OS APIs |
| Public capability | Crux-owned declarations or an approved standard API profile, usage target, semantics and errors | No OS-, SoC-, board- or vendor-specific declarations in Crux-owned public headers. Approved standard API use stays within its qualified profile |
| Component implementation | Shared mechanisms, private resource state and optional OS-specific ports | No application-specific policy or generic OSAL |
| Platform composition | Board/project configuration, provider selection, OS and device initialisation, toolchain requirements and linkage | Keep unqualified native requirements and private implementation paths out of portable consumer usage |
| OS and board support | Kernel services, drivers and hardware resource bindings | Does not define portable application policy |

Consumers of Crux-owned APIs include `<crux/...>` headers and use their public CMake targets. Sockets consumers instead include the [qualified standard headers](networking-contract.md#socket-profile) and link `crux::sockets`. The [native-free consumer policy](native-interface-policy.md) defines the permitted standard APIs, native restrictions and enforcement limits. Platform-specific samples, test fixtures and product composition code may use OS APIs where their roles require them; that permission does not extend to reusable portable logic.

### Three layers for a product (ADR-0001)

[ADR-0001](decisions/0001-application-boundary-and-api-stability.md), Decisions 1 and 2: the domain is the "portable application logic", adapters are part of "platform composition", and the native-free boundary is unchanged. It refines the roles above and replaces none of the roles. It prescribes no directory layout and adds no check. The two existing checks stay (`scripts/check-native-interfaces.py` and `cmake/CruxConsumerBoundary.cmake`). The application template carries an example include check for its domain (`templates/product/check_domain_includes.py`). A Host build of the domain is exercised by Crux's template test and is not yet a script that a product copies.

| Layer | Owns | May use | Must not use | Tested by |
| --- | --- | --- | --- | --- |
| Domain | Product policy, state, workflows | ISO C. Public `<crux/NAME.h>` headers and `crux::` usage targets. Qualified standard profiles such as Sockets. The product's own port headers | Zephyr, board, vendor or Crux private headers. Crux composition interfaces. Devicetree identifiers | Linux Host, with Crux Host providers and product fakes of its ports |
| Adapters and platform composition (product-owned) | The implementation of each port. Mounting, Devicetree, Kconfig, device initialisation | Any Zephyr API, Devicetree, drivers and subsystems. Crux public headers. Crux composition interfaces | Crux private headers and `ports/` include paths | `native_sim` with Zephyr emulators where they exist, and the board |
| Crux platform services | Public contracts, usage targets, providers | Inside providers, Zephyr, as today | Product knowledge | Crux's own Host, `native_sim` and board evidence |

A **port** is a header that the product owns, in the domain's tree, written in the product's terms (a temperature, a valve position, a measurement period) and not in a device's terms such as a register or a bus. It holds no Zephyr type. An adapter implements it, and a Host fake implements it in tests. Crux publishes no product ports. A port becomes a Crux capability only under [Extending Crux](#extending-crux) and the rule against pass-through wrappers of native APIs in [AGENTS.md](../AGENTS.md#engineering-approach). A product that needs a Zephyr feature that Crux does not offer writes an adapter.

**Which API to use.** Follow the [developer rule in Choosing an API](choosing-an-api.md). Thread, Sync and Serial are frozen for new product code: no new features, no real-time extension, existing users keep working, and the deprecation decision waits. In the layer table above, the domain's "public `<crux/NAME.h>` headers" therefore means the non-frozen ones. The application template's include check rejects the three frozen headers in the domain. It also rejects `<crux/queue.h>`, which Crux does not publish.

Where Zephyr is allowed (Decision 2):

| Place | Zephyr allowed |
| --- | --- |
| Product domain | No |
| Product adapters and platform composition | Yes: any Zephyr API, Devicetree, driver or subsystem. A vendor HAL only where Zephyr has no driver |
| Crux public headers, `components/<c>/include/crux/` | No, as today |
| Crux composition interfaces, `components/<c>/ports/zephyr/include/crux/` | Only where a binding needs a Zephyr type, under the [composition interface rules](composition-interfaces.md) |
| Crux providers, `components/<c>/ports/zephyr/` | Yes, as today |
| Crux samples' `zephyr/` folders, and tests | Yes, by role, as today |

In a product, the ADR recommends two checks: a lexical include check per zone, and a Host build of the domain. A Zephyr header does not exist in a Linux Host build, so a Zephyr include in the domain then fails to compile. The product owns both checks and may make them stricter. Lexical checks can be bypassed and need review, as the [native-free consumer policy](native-interface-policy.md#three-layers-and-ports-adr-0001) states.

### Current platform structure (ADR-0002)

[ADR-0002](decisions/0002-platform-direction-zephyr-execution-crux-services.md) records this structure.

```mermaid
flowchart TB
    subgraph PRODUCT["Product software"]
        direction LR
        DOM["Product domain<br/>plain C, host-tested"]
        ADP["Adapters<br/>call Zephyr directly"]
        DOM <-->|"ports the product owns"| ADP
    end
    subgraph CRUX["Crux platform software"]
        direction LR
        CON["Public contracts<br/>Time, Logging, File, Config, System, Sockets"]
        MGT["12 management services<br/>10 use Crux Sync"]
        FRZ["Frozen API<br/>Thread, Sync, Serial"]
        MGT -->|"10 use Sync, 4 of them also Thread; cli uses Thread and Serial"| FRZ
    end
    subgraph VAR["Platform variants"]
        direction LR
        LIN["Linux providers<br/>host test runs, not a product target"]
        ZEP["Zephyr<br/>kernel, drivers, BSP, vendor HALs"]
    end
    HW["Target hardware"]
    DOM -->|"uses"| CON
    DOM -->|"uses service APIs"| MGT
    ADP -.->|"bypasses Crux"| ZEP
    CON --> ZEP
    MGT -->|"ssh: native threads"| ZEP
    FRZ --> ZEP
    CRUX -->|"Host tests"| LIN
    ZEP --> HW
```

The domain reaches the platform only through Crux's public contracts and service APIs, never Zephyr. The adapters use Zephyr threads, locks, queues, devices and buses directly (dashed). Of the 12 management services, 10 use Crux Sync, and 4 of these, `network_settings`, `reboot`, `security_event` and `web`, also start Crux Thread workers; `cli` uses Thread and Serial and not Sync, and `ssh` uses native threads and none of the three frozen APIs. The Linux providers serve the services' Host tests. Sockets has no Crux Linux provider, as it uses the standard socket API of the C library.

Zephyr is the execution layer: products use it directly for OS and hardware facilities, and Crux keeps its services and public contracts. Embedded Linux has no provider: the Linux providers are test providers.

Crux's own services keep a narrow Crux Thread and Sync, with Zephyr and Linux providers, and do not move to Zephyr kernel objects ([ADR-0003](decisions/0003-p9-result-services-keep-narrow-thread-sync.md)). They stay frozen for new product code, and product code uses the OS natively. R3: they are to become internal to Crux in a separate change that needs the owner's approval; until then the freeze stays.

## Component ownership and source layout

Each component owns its applicable public contract, common code, private helpers, build definitions and optional OS-specific implementations:

```text
components/<capability>/
  include/crux/          # Public C declarations, when needed
  src/                   # Common code and private interfaces
  ports/<os>/            # Optional, genuine OS-specific implementations
  CMakeLists.txt         # Component-owned Host build integration, where applicable
```

Public paths in the shared `crux/` include namespace must remain unique across components. Implementation headers and native requirements remain private, except for the narrowly approved usage-profile/toolchain requirements described by the native-free consumer policy.

Use actual OS names such as `linux` and `zephyr` for OS-specific ports. The term **Host** describes a development or test composition, not an operating system. An OS-independent memory implementation is not automatically a Linux port. Empty port directories, central backend registries, duplicated public headers and uniform test subdirectories are not required for consistency.

New platform-specific composition targets use `crux::<capability>_<os>` (for example,
`crux::file_zephyr`); their implementation targets use `crux_<capability>_<os>`.
Reserve `host` for the development/test role. An API-family name such as `posix`
requires a separately verified support contract; POSIX calls alone do not establish
cross-OS support. These names do not imply production qualification.

A composition target is not a portable usage target: the native-free consumer check rejects it, and only platform
composition code or a final application executable links it. `crux::file_zephyr` is the Zephyr example, the binding of a mounted directory to the File
provider; see [File root binding](file-composition-interface.md). The general rules for composition interfaces, adopted with
[ADR-0001](decisions/0001-application-boundary-and-api-stability.md), are in [Composition interface rules](composition-interfaces.md).

The final composition of [Time](time-contract.md) must select an appropriate implementation rather than silently falling back to a test provider. A difference between Host and Zephyr providers must not change the portable Time API.

Thread and Sync are separate capabilities, frozen for new product code (see [Choosing an API](choosing-an-api.md)); the [Thread/Sync contract](thread-sync.md) defines usage, timeout, ownership, lifetime and provider limits.

Tests remain under top-level `tests/`, grouped by capability or validation purpose. Samples are under `samples/` ([which ones run](../samples/README.md)); the periodic Time scenario and the EVKB probe images are under `tests/`. A sample-owned helper is not automatically part of the Crux public API.

### Repository layout

| Path | Purpose |
| --- | --- |
| `components/` | Public interfaces, shared implementations and OS-specific ports |
| `samples/` | Capability examples, board-only images and web front ends ([which ones run](../samples/README.md)) |
| `zephyr/` | Out-of-tree Zephyr module integration |
| `framework/` | The optional [framework](framework/README.md) above the components ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md)); its tests are in `tests/framework/` and its documents in `docs/framework/` |
| `templates/` | Copy-and-start skeletons for product, hardware and kit repositories |
| `tests/` | Host, Zephyr, build-policy and target tests |
| `web/` | Management API specification and browser examples ([web guide](../web/README.md)) |
| `scripts/`, `tools/` | Setup, build, analysis and test commands; board test tooling outside the runtime build |
| `.devcontainer/` | Development environment |
| `docs/` | Guides, contracts and decision records |

### Layout of samples

[Samples](../samples/README.md#files-inside-a-sample) holds the rule for the files inside a sample and the classification of each sample folder.

### Applications

No application exists, and no `applications/` folder. One is added only when a second image with a purpose name is needed ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md), M2 and M8). The conditions and the limit below are working rules that no decision record has adopted.

An application is a maintained, integrated image that composes several capabilities. It is built in CI on every code change. Its `README.md` states its supported configurations, its Host, `native_sim` and physical evidence each on its own, and what it does not show. A named person or team maintains it. A sample shows one capability, framework or scenario and makes none of these promises; a run of either does not replace the tests under `tests/`.

**A new application is admitted only when all three conditions hold:**

| # | Condition | Why |
| --- | --- | --- |
| 1 | Its purpose is one that no existing application can serve. A different configuration of an existing application is preferred to a new application. | Each application is a promise that someone keeps |
| 2 | It meets the definition above: CI on every code change, the README with its separate evidence and its limits, and a named maintenance responsibility | An image without the promise is a sample |
| 3 | It stays within the limit of three applications. A fourth needs the owner's decision to raise the limit. | The CI and the evidence of each application cost upkeep |

What exists today:

| Image | What it is | Source |
| --- | --- | --- |
| Template application | The application of the [application template](../templates/product/README.md) and the single maintained starter image of a product ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md) M2): framework based, with `src/main.c` and `src/app.c`. The [Core product sample](../samples/core_product/README.md) shows a product without the framework | `templates/product/app/` |
| Framework base image | The framework with web management, the serial command line, time synchronisation and health supervision, and no application, and the `minimal` build check | `tests/framework/fixture/image/`, a test fixture. Its convergence into the template application ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md) follow-up 3) is open |
| Accepted normal board image | The restore image of the board test tooling | `tests/board_images/integration_probe` |
| Integrated management image | A `native_sim` image of the management services ([integrated image](ssh-integrated-image.md)) | `tests/native/management_ssh` |

The names `io_controller` and `managed_controller` of the earlier `applications/` layout name no folder and no image. ADR-0032 M8 left their fate undecided; it rejected `managed_controller` as the name of the template application.

A name says what the application is for. It is lowercase `snake_case` and never `reference`, `minimal`, `poc`, `demo`, `example` or `sample`. Boot and update are configurations of an application, as the probe configurations of `tests/board_images/integration_probe` are today, and do not count towards the limit.

The folder name is `applications/`, not `apps/`, because the nRF Connect SDK, which documents [applications](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/applications.html) apart from samples, uses that name, and Crux documents already say "reference applications" ([CONTRIBUTING](../CONTRIBUTING.md#testing-and-validation)). The link to the nRF Connect SDK page was not re-checked.

### Current capability integration

This is a source/integration inventory, not a qualification matrix. “Host” means the Linux development configuration; Zephyr support is limited to the selected native_sim/board profiles in the linked records. Presence of portable code does not imply an adopted production backend or physical qualification. For each component's Host provider, Zephyr composition, strongest recorded evidence, gaps and provisional stability tier in one table, see [Component readiness](component-readiness.md).

| Capability | Purpose | Current integration and limits | Reference |
| --- | --- | --- | --- |
| Base | Common status declarations and the Crux release version | Header-only usage in Host and Zephyr; no OS provider | Public headers [status](../components/base/include/crux/status.h) and [version](../components/base/include/crux/version.h) |
| Time | Typed monotonic/realtime, authority, calendar and optional CPU Busy-wait | Explicit Memory or Linux system realtime; Zephyr system realtime without RTC, optional RTC storage; no implicit fallback | [Contract](time-contract.md) |
| Thread | Bounded joinable workers (frozen for new product code) | Independent Linux pthread and Zephyr providers | [Current headers/targets](#build-and-platform-composition), [contract](thread-sync.md) |
| Sync | Nonrecursive mutexes and bounded semaphores (frozen for new product code) | Independent Linux and Zephyr providers; no Crux Thread dependency | [Current headers/targets](#build-and-platform-composition), [contract](thread-sync.md) |
| Netif | Read-only primary-interface status | Linux selected-interface and Zephyr network integration | [Networking contract](networking-contract.md) |
| Sockets | Qualified IPv4 client standard-API profile | Linux libc and selected Zephyr POSIX facilities; no Crux wrapper or separate stack | [Qualified profile](networking-contract.md#socket-profile) |
| Configuration | Scalar and bounded string validation, explicit save/load and encoding | Portable core with deterministic Host test provider, a selectable no-provider port, a Zephyr Settings/NVS integration on simulated Flash (simulator only) and a Settings File backend on Reliance Edge (`CONFIG_CRUX_CONFIGURATION_SETTINGS_FILE`, GPLv2 west group): simulator tests and a link check for the RT1060 EVKB, no board run and no EVKB persistence qualification | [Host contract and validation](configuration-validation.md), [simulator validation](configuration-native-validation.md) |
| File | Bounded synchronous file operations | Linux Host provider, simulator-only Zephyr VFS/LittleFS provider, a Zephyr VFS/FatFs provider for the EVKB microSD slot (earlier revisions run on one board with one card), a LittleFS provider on a block device (simulator tests, RT1060 link only) or on a partition of a flash disk (simulator tests only) and an optional Reliance Edge provider (GPLv2 west group, simulator tests, RT1060 link only); no EVKB writable-storage qualification | [Contract](file-contract.md), [Host validation](file-validation.md), [simulator validation](file-native-validation.md), [microSD composition](microsd-composition.md), [eMMC composition](emmc-reliance-composition.md) |
| Serial | Bounded synchronous UART/TTY byte transfer (frozen for new product code) | Linux PTY/TTY and selected Zephyr UART emulator/EVKB compositions; explicit binding and exclusive UART ownership; no physical qualification | [Contract](serial-contract.md), [validation](serial-validation.md) |
| GPIO (frozen as Experimental) | Synchronous input on one statically composed logical line | Host simulation and Zephyr native GPIO driver; no output or interrupt API, no physical qualification | [Contract](gpio-contract.md) |
| Logging | Validated bounded text records and filtering | Linux stderr and selected Zephyr deferred UART logger compositions; explicit UART ownership/configuration checks; an optional [file log](logging-contract.md#file-log) and [remote syslog](logging-contract.md#remote-syslog) output on Zephyr; no physical qualification | [Contract](logging-contract.md), [validation](logging-validation.md) |
| System | Service observations, reset diagnostics and single-owner watchdog | Linux watchdog simulation and selected Zephyr HWINFO/watchdog/reset composition; normal Host reset/cause unsupported; physical acceptance pending | [Approved contract](design/system-health-design.md), [validation](system-validation.md) |
| I2C (frozen as Experimental) | Synchronous 7-bit transfers with one statically composed controller | Host loopback fixture and Zephyr native I2C driver; no bus handle, deadline or Crux lock; no physical qualification | [Contract](i2c-contract.md) |
| SPI (frozen as Experimental) | Synchronous full-duplex byte exchange with one statically composed peripheral | Host loopback fixture and Zephyr native SPI driver; no handle, deadline or Crux lock; held chip select rejected at build time; no physical qualification | [Contract](spi-contract.md) |
| Image state | Experimental contract for one image in two slots: query, test request and confirm, with pure version-compare and outcome functions (`CRUX_BUILD_IMAGE_STATE`) | Portable core, a Host test double and a Zephyr provider over bootutil; Host tests and a `native_sim` suite, with a model in place of the bootloader. No real-bootloader or board run. The framework composes it with the [update commands](framework/capabilities.md#update-commands), and a test image with them is built for the RT1060-EVKB. The [update agent](update-agent-contract.md) has a portable core and Zephyr providers, tested the same way, with no board result ([readiness](component-readiness.md)) | [Contract](image-state-contract.md) |
| Access | Accounts, roles, sessions and permission checks for management channels | Portable core with Host fake ports. PSA ports for derivation, random and keyed hash, which a composition lists, run on Host and `native_sim` in the [management composition](native-management-composition.md). The root build has no PSA and `crux::access` links no port provider, so an image links only through a composition. Outside `tests/`, the framework and the Mbed management image compose it ([readiness](component-readiness.md#readiness-table)) | [Contract](access-contract.md), [proposal](plans/access-contract-proposal.md) |
| Command line | Permission-aware command registry and the serial console's login, over a narrow session transport | Portable core with Host fakes and a Linux pseudo-terminal; RT1060-EVKB LPUART3 wiring is compile only. Its event provider and its core run in the [`native_sim` services image](native-management-services.md) of Issue #242 over a test transport, and the serial console is not composed there. The framework composes the serial console through `<crux/cli_zephyr.h>` (Experimental), with the built-in [account commands](cli-contract.md#account-commands) and the [commands that modules register](cli-contract.md#registering-module-commands-at-build-time). The [update commands](update-agent-contract.md#update-commands) are a separate option. Over SSH it runs on `native_sim` in the [integrated image](ssh-integrated-image.md) (see the row below) | [Contract](cli-contract.md) |
| File service | Declared file areas with permissions, limits, direct writes and managed uploads for management channels | Portable core with the Host fake File provider, and on FatFs with its event provider in the [`native_sim` services image](native-management-services.md) of Issue #242; not atomic across power loss. The framework composes it for its [file area](framework/capabilities.md#file-area), with or without SFTP | [Contract](file-service-contract.md) |
| Credential store | One sealed image in two slots for accounts, device keys and certificates, with its protection basis declared | Portable core over File, with test-only fake ports and a device-ID PSA provider that a composition lists. The provider runs on Host and `native_sim` on libraries qualified under Issue #142 ([management composition](native-management-composition.md)). The root build has no PSA, `CONFIG_CRUX_ACCESS` builds the store into an image ([readiness](component-readiness.md#readiness-table)), and the store is not confidential on the planned basis | [Contract and design](credential-store.md) |
| Security events | Bounded records of management activity with stable identifiers and counted loss, through Logging | Portable core and Access provider on Host; on `native_sim` in the [management composition](native-management-composition.md) and the [services image](native-management-services.md); persistence only with the optional [file store](security-event-contract.md#file-store) | [Contract](security-event-contract.md) |
| Configuration service | Per-parameter permissions, one parser for text forms and a polled lock, above Configuration | Portable core on Host fakes and `native_sim` Sync; its event provider runs in the `native_sim` [management composition](native-management-composition.md) and the [services image](native-management-services.md). The framework and the Mbed management image also compose it. A save needs a Settings File selection of Configuration (`CONFIG_CRUX_CONFIGURATION_SETTINGS_FILE` or `_ANY_FS`), off by default; without one it returns an error and values stay in memory. Accepted is not applied, and sensitive is write-only and not encrypted | [Services contract](status-configuration-services.md) |
| Status service | Permission-filtered status items and their JSON form, with a rate-limited snapshot of System and clock sources | Portable core with thin System, Time and Netif providers, on Host and `native_sim`; timing and its effect on control threads unmeasured | [Services contract](status-configuration-services.md) |
| Network settings service | IPv4 address, prefix length and optional gateway, static by default, with DHCP and a second interface as build options; checked, saved through the Configuration service (the first interface behind a check key and a `use_saved` flag) and decided at boot with a fallback to the defaults | Portable core with a public apply port (`<crux/network_settings_apply_port.h>`, Experimental) and Host fakes, with the `GET` and `PUT /api/v1/network` routes and the commands `network show`, `network set` and `network recover` (the routes set neither DHCP nor the second interface); composed with its routes and the no-op apply port in the `native_sim` [services image](native-management-services.md) and the Mbed management image, which apply nothing to an interface and select no Configuration save provider, so nothing is saved there. An optional Zephyr apply port exists; the framework composes it with its network settings, which only test images build | [Service design](network-settings-service.md) |
| Reboot service | A restart that an authorised user requests and the application can refuse: `system.reboot`, a policy that the composition must state and that is asked again before the reset, and a bounded wait for events and saves | Portable core with private ports for the reset, the sleep, the event record and the pending events, Host fakes, and `GET` and `POST /api/v1/system/reboot`; the framework and the Mbed management image compose it, the [services image](native-management-services.md) does not; a planned reboot ran in the [template board run](component-readiness.md#template-board-run) | [Service design](reboot-service.md) |
| Web | Project routes with a mandatory access class, enforced before a handler runs, on a private adapter over the Zephyr HTTP server | Portable core on Host fakes, and the adapter on `native_sim`: over HTTPS on both TLS profiles with real login and sessions, the status, configuration and network routes and a packaged folder in the [services image](native-management-services.md), and over plain HTTP in test images. Entropy there is test-only, and it has no published board record | [Contract](web-contract.md), [sessions](web-session.md), [status, configuration and account APIs](web-management-apis.md), [web examples' configuration flow](web-config-flow.md), [every management service on `native_sim`](native-management-services.md), [the web examples end to end on `native_sim`](web-e2e-native.md) |
| TLS certificate | The device's ECDSA P-256 key and self-signed certificate at first boot, certificate requests, and an operator's replacement checked for format and key match only, behind `tls.manage` | Portable core on Host fakes and the real credential store, and its PSA ports on TF-PSA-Crypto on Host with OpenSSL checking the output. Runs on `native_sim` in the [services image](native-management-services.md), with `psa_sign_hash` on TF-PSA-Crypto and wolfPSA. No route. The framework's images and the two board images register the generated certificate with Zephyr's TLS credentials; the `native_sim` test compositions under `tests/native/` serve the declared test certificate; no published board record | [Design](tls-certificate.md) |
| SSH provider (private) | The interface that keeps SSH library types out of the CLI, SFTP and access adapters; not a public capability | Host fake provider, and the provider's checks on client input fuzzed and mutated on the Host. wolfSSH provider for Issue #192: OpenSSH and the conformance cases on `native_sim` with test Access ports, and a host key generated and kept by the credential store on its PSA ports across restarts; compiled for RT1060-EVKB; it ran in the [template board run](component-readiness.md#template-board-run), which has no published record. A product reaches the server through `<crux/ssh_zephyr.h>` (Experimental, [the SSH start](composition-interfaces.md#the-ssh-start)), which the framework uses | [Contract](ssh-provider-contract.md), [provider](ssh-wolf-provider.md) |
| Command line over SSH | The shell and `exec` entry points of the command line on the SSH provider, with the session's access adapter | Host through a fake provider, and OpenSSH on `native_sim`. The [integrated image](ssh-integrated-image.md) of #313 composes it with HTTPS and SFTP on real PSA providers and the real Access core, selected by `CONFIG_CRUX_SSH` and `CONFIG_CRUX_SSH_CLI`. The framework composes it through `<crux/ssh_zephyr.h>` ([readiness](component-readiness.md#readiness-table)). The access adapter emits `ssh.auth_limit` and `ssh.host_key_missing`, tested on the Host (Issue #317); `ssh.auth_limit` was also seen in the [template board run](component-readiness.md#template-board-run). The commands `account key add` and `account key remove` register a user key, with no web route; apart from `account key add`, only test code calls `crux_access_account_add_key` (Issue #318). Its own test image compiles for RT1060-EVKB and the integrated image is not built for a board; neither ran on one. The command line over SSH ran in the [template board run](component-readiness.md#template-board-run) | [Design](cli-over-ssh.md), [integrated image](ssh-integrated-image.md) |
| SFTP | File transfer over SSH on the file service, with direct writes only and no times | Host, OpenSSH on `native_sim`, two recorded WinSCP 6.7 runs (#303, #308) against a `native_sim` image, and the [integrated image](ssh-integrated-image.md) of #313 with `CONFIG_CRUX_SSH_SFTP`. The framework composes SFTP with its area `files` (`CONFIG_CRUX_FRAMEWORK_SSH`). The SFTP compile checks cover RT1060-EVKB; the integrated image is not built for a board and did not run on one. SFTP ran in the [template board run](component-readiness.md#template-board-run) | [Design](sftp-design.md), [integrated image](ssh-integrated-image.md) |

A product team that consumes the secure management components as a west module finds the steps, the Kconfig symbols, the boot order, the limits, the tested clients and browsers, what CI covers and the owner decisions in [Secure management in a product](management-in-a-product.md).

## Build and platform composition

The root `CMakeLists.txt` supports the Linux Host development build. The `zephyr/` directory provides out-of-tree module integration, with Zephyr Kconfig and application/project configuration selecting supported OS facilities. The `west.yml` manifest pins the relevant Zephyr dependency baseline.

Public targets such as `crux::time`, `crux::thread` and `crux::sync` are consumer-facing usage contracts. OS-specific implementation targets, their private include paths and link dependencies belong to the selected composition. **A public target is not an installed SDK package, nor does every component use an identical provider-linkage pattern.** Follow the [supported source-tree consumer contract](build.md#external-linux-application-using-crux-source). Do not manually add private provider paths to an application to bypass a missing integration capability.

Thread and Sync are independently selectable in Host and Zephyr builds. Thread depends on Time for typed monotonic sleep; Host compositions explicitly select Time and its provider, while Zephyr Thread selects Time without an RTC requirement. The [contract's build selection and provider limits](thread-sync.md#build-selection-and-provider-limits) document their component-owned switches and resource settings. Consumer code depends only on the capabilities it uses.

See the [Build and Integration Guide](build.md) for supported Linux Host and Zephyr build paths, external application examples, provider selection and troubleshooting. These workflows do not establish an installed SDK or general OS, board or toolchain compatibility.

### Representative static resource bindings

The following bindings describe the current software composition, not universal
device discovery or physical qualification:

| Logical role | Composition selection | Ownership and limits |
| --- | --- | --- |
| Serial port 0 | Zephyr `crux-serial0` Devicetree alias; the current provider admits the `native_sim` UART emulator and any enabled `nxp,lpuart` node, on any board | One exclusive owner. Missing, unsupported, or known conflicting UART selections fail during configuration/build; pin conflicts are the board composition's, such as the EVKB LPUART3/CSI check of its Serial composition. See the [Serial contract](serial-contract.md) and [composition validation](evidence/m5-serial/composition-validation.md). |
| Logging output | One UART selected by Zephyr `zephyr,log-uart`; the current provider admits the `native_sim` UART emulator and native PTY UART, and any enabled `nxp,lpuart` node, on any board, at 115200 8N1 | Native deferred Logging owns output. Unsupported UART modes and known Console, Shell, Serial, management, and Bluetooth conflicts fail during configuration/build, subject to the documented Logging-only Console prerequisite. See the [Logging contract](logging-contract.md). |
| Log files | `CONFIG_CRUX_LOG_FILE`: a File root that the composition binds for the log files alone; in a framework image File root 5, the directory `logs` of its volume | The file log's thread makes every File call and holds a file open only while it writes. See the [file log contract](logging-contract.md#file-log) and [the framework's log files](framework/capabilities.md#log-files). |
| Primary network interface | Zephyr's configured `net_if_get_default()` selection | NetIf observes this interface; Zephyr composition owns interface/device selection and startup. Crux does not select a physical Ethernet device or provide a network service registry. See the [networking contract](networking-contract.md). |
| GPIO line 0 | Zephyr `crux-gpio0` Devicetree alias to a node with a `gpios` property; compositions today are the `native_sim` GPIO emulator and RT1060-EVKB (the user button, or Arduino header D2 through an overlay) | One statically selected input. Missing, disabled or malformed selections fail the provider build. See the [GPIO contract](gpio-contract.md). Compile and link evidence only on the board |
| I2C controller 0 | Zephyr `crux-i2c0` Devicetree alias to the controller node; the target address is supplied per call | One controller; no handle, deadline or Crux lock. Composition is checked on `native_sim` only. See the [I2C contract](i2c-contract.md) |
| SPI peripheral 0 | Zephyr `crux-spi0` Devicetree alias to the peripheral node (frequency, mode, bit order and chip select come from the node) | One peripheral; held chip select, half-duplex and TI frame format are rejected at build time. Composition is checked on `native_sim` only. See the [SPI contract](spi-contract.md) |
| Storage | No target-storage binding is added by this section | The current target-storage decision is recorded in [Issue #14](https://github.com/wonny-labs/crux/issues/14) and is unchanged here. The simulator-only `native_sim` File provider is not evidence for a target Flash layout or permission to enable target storage. |

The Serial consumer composition uses the same runtime consumer sources with
separate `native_sim/native/64` and `mimxrt1060_evk@B//qspi` overlays; its runner
also builds the Host consumer. `scripts/test-serial.sh` runs these software
checks, including the build-time composition rejection cases, as a cross-build
only, with no hardware operation. The Logging runner similarly
builds its Host consumer, tests the native_sim provider, and cross-builds the
RT1060-EVKB consumer (`scripts/test-logging.sh`). A successful cross-build
demonstrates configuration and linkage only; it does not establish peripheral
operation on a board. These are bounded examples of static composition, not a
claim that every component supports every listed environment. Roles not listed in the table have no representative binding in this section.

## Engineering and validation boundaries

Crux uses complementary forms of evidence:

| Validation | What it demonstrates | What it does not prove |
| --- | --- | --- |
| Linux Host builds, tests and sanitizers | Portable behaviour and selected Host implementation paths | Zephyr or physical board behaviour |
| Independent C/C++ consumer builds and negative dependency checks | Selected public usage, source and build boundaries | Every possible API/ABI combination or product integration |
| Zephyr `native_sim` and Twister | Selected Zephyr integration under simulated conditions | Target peripheral timing or physical persistence |
| EVKB firmware cross-builds | A selected target configuration compiles and links | Boot, Flash safety or real peripheral behaviour |
| Identified physical board tests | Only the documented hardware scenario and limits | Broad production readiness, other boards or endurance |

Run tests proportionate to the change. Preserve existing contract and boundary protections, including negative tests. Avoid repeating unrelated full test suites solely for a documentation change. Physical programming, reset and Flash operations require task-specific approval and verified target setup.

Evidence and historical qualification records must retain their original source, board and toolchain identity. The initial implementation records in [implementation status](implementation-status.md) do **not** describe the current platform roadmap.

### Status of a hypothesis or exit criterion

This applies to a hypothesis, such as H1 to H4 of [ADR-0001](decisions/0001-application-boundary-and-api-stability.md#decision-5-crux-value-and-the-evidence-that-would-show-it), and to an exit criterion of a milestone, an issue or a decision record. It governs how new or edited records state a status. It does not restate any existing record, and it adds no approval: the gates in [AGENTS.md](../AGENTS.md#scope-and-authorisation) are unchanged.

A criterion has one of four statuses: **Validated**, **Open**, **Blocked** or **Failed**.

- **Open**: no result yet, or results that cover only part of what the criterion says.
- **Blocked**: a recorded limitation stops the central claim from being tested or shown. The status names the limitation.
- **Failed**: a result tested the central claim and contradicted it.
- **Validated**: a result covers the criterion as worded, and no recorded limitation blocks its central claim.

The rule:

1. **A result that proves only a narrow slice stays labelled as that slice.** The label names the slice: the component, environment, configuration, board, client and revision. It travels with the result when another document cites it.
2. **A recorded limitation that blocks the central hypothesis keeps the criterion Open, Blocked or Failed.** It is not counted as validated, whatever else passed.
3. **A narrow success never closes a broader criterion.** A result for one environment does not close a criterion worded for another, and the [evidence kinds above](#engineering-and-validation-boundaries) do not imply one another. For example, a `native_sim` run of a management service is a `native_sim` result, and a criterion worded for a board stays Open or Blocked.
4. **Limits are written next to the result they limit**: in the same row, paragraph or status line, not only in another document or a later section.

The [component readiness table](component-readiness.md) applies the same reading to each component's evidence.

## Extending Crux

Before adding or significantly changing a capability:

1. Identify the real consumer requirement and check whether an existing capability or qualified standard API is sufficient.
2. Define the minimum public contract and clarify ownership, errors, lifetime, concurrency and execution-context limits.
3. Identify the trust boundary. State whether the capability accepts data or control from outside the image, such as network, serial, storage or inter-process input, and whether a security function depends on it. Scale input validation, negative tests and review depth to that boundary and usage. Security decisions reject missing, invalid or ambiguous values rather than silently replacing them. Operational fault response remains application policy. Keep development-only entry points identifiable and removable or disabled in production configurations.
4. Keep consumer-facing declarations native-free. Add common implementation logic and optional OS ports only as justified by the contract.
5. Define the public usage target, explicit platform composition, and supported environment selection without leaking private dependencies.
6. Add focused Host/Zephyr and independent consumer evidence for the actual claim. Record unsupported configurations rather than masking missing providers.

Use [CONTRIBUTING](../CONTRIBUTING.md) for code, PR and review requirements and [AGENTS.md](../AGENTS.md) for AI execution boundaries. Material API and architecture decisions require the applicable review or approval. This overview does not authorise a new capability or a hardware operation.

## Further reading

- [Test organisation and commands](../tests/README.md)
- Periodic scenario and EVKB probe images: [`tests/time_periodic/README.md`](../tests/time_periodic/README.md) and [`tests/board_images/integration_probe/README.md`](../tests/board_images/integration_probe/README.md)

## Private execution context

`components/interrupt/src/interrupt.h` declares the shared private
`crux_is_in_isr()` query. Linux and Zephyr implementations are selected internally;
there is no public Interrupt header or `crux::interrupt` usage target. Time,
Thread, Sync and System use this mechanism while retaining their own
eligibility policy (including System's pre-kernel rejection). Non-ISR context
alone is not a general API eligibility or POSIX signal-safety guarantee. Base
remains header-only and OS-independent; Time never depends on Thread or Sync.
