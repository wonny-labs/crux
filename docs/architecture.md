# Crux architecture

This page explains the structure of Crux: its layers, who owns each part of the code, its quality goals and the capabilities it offers.
It is for an application developer who builds a product on Crux and for a platform contributor who extends Crux.
It does not describe one product's architecture.
The public headers, the adopted capability contracts and the recorded validation evidence define supported behaviour; historical proposals do not override them.
For set-up and first builds, start with the [README](../README.md).

## Overview

Crux is a reusable embedded software platform for firmware products, such as controllers.
It provides small, component-owned capabilities, mainly in portable C17, with written contracts, and build tooling.
A capability may instead qualify a standard API, as Sockets does.

```mermaid
flowchart TB
    subgraph PRODUCT["Product repository"]
        direction LR
        DOM["Domain<br/>product behaviour in plain C"]
        ADP["Adapters and platform composition<br/>board configuration, Devicetree, Kconfig, providers"]
        DOM <-->|"ports the product owns"| ADP
    end
    subgraph CRUX["Crux"]
        FW["Framework, optional<br/>start order, health supervision, one application"]
        subgraph CORE["Crux Core"]
            direction LR
            MGT["Management services<br/>access, web, command line, SSH and others"]
            CON["Platform capabilities<br/>Time, File, Logging, System and others"]
            MGT --> CON
        end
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

- **Crux Core** is the set of components under `components/`, with their public headers, usage targets and providers.
- The **[framework](framework/repository-readme.md)** is an optional layer in `framework/`. It starts the Crux services in a fixed order, supervises their health and hosts one application. It uses Crux Core only as a product does: through public headers, usage targets and composition interfaces.
- A **product** lives in its own repository and imports Crux with west at a pinned commit. It always uses Crux Core, directly or through the framework.
- **Zephyr** keeps the kernel, the drivers and board support. Products call it directly for operating system (OS) and hardware facilities ([ADR-0002](decisions/0002-platform-direction-zephyr-execution-crux-services.md)).

To use the framework, copy the [application template](../templates/product/README.md) once as the product repository; it is the only starting point that is copied as one.
Without the framework, the [Core product sample](../samples/core_product/README.md) shows the application structure. It builds in Crux's own west workspace.
[Choose a starting point](../templates/product/README.md#choose-a-starting-point) compares the two, and [Choosing an API](choosing-an-api.md) says where each kind of product code goes.

## Quality goals

These goals guide design choices, in this order of priority.
They are goals, not claims: the contracts state the limits, and [Component readiness](component-readiness.md) states the evidence for each component.

| # | Goal | What it means | How the structure serves it |
| --- | --- | --- | --- |
| 1 | Security of remote management | No remote operation bypasses the access rules, whichever channel it uses. Missing or ambiguous security settings are refused | One access core for all channels, permission checks inside each management service or, for an update, in the command that calls the agent, and no plain HTTP on a product target ([Management services](#management-services)) |
| 2 | Recovery from faults | After a hang or a failed start, the device returns to a state that an operator can reach | System provides the watchdog and the reset cause; the framework adds [supervision, a boot counter and safe mode](framework/capabilities.md#health-supervision). Without the framework, the product adds them |
| 3 | Portability of product code | The domain compiles without Zephyr, and a new board or Zephyr version changes adapters and composition only | The [three layers](#three-layers-for-a-product-adr-0001) and native-free public headers |
| 4 | Testability without a board | A developer runs domain tests on Linux and integration tests on `native_sim` | Ports with fakes, Linux providers and Zephyr's simulated board |
| 5 | Clear limits on what is proven | A reader can tell a test on Linux, a simulation, a build and a board run apart | [Kinds of evidence](#engineering-and-validation-boundaries) that do not imply one another, and limits written beside each result |

## Scope and support boundaries

The supported environments are Linux and Zephyr, including `native_sim` and the documented RT1060-EVKB Rev B QSPI configuration.

- Linux is for development and tests, **not** a qualified Embedded Linux product variant. A Linux product environment is not yet implemented.
- An EVKB cross-build is not proof of physical operation.
- A component is supported in an environment only to the extent that its contract and validation record state. Do not infer that every component has a Zephyr provider or has passed physical qualification.

## Architecture model

**Platform composition** is the board- or project-specific configuration, initialisation and linkage that select OS-specific implementations and bind device resources.
**Native** means an API, resource or implementation specific to an OS, SoC, board or vendor; it is not a separate Crux layer.
The **native-free boundary** applies to portable application logic and common runtime consumers, not to platform composition.

### Three layers for a product (ADR-0001)

[ADR-0001](decisions/0001-application-boundary-and-api-stability.md), Decisions 1 and 2, defines three layers.
The ADR prescribes no directory layout.

| Layer | Owns | May use | Must not use | Tested by |
| --- | --- | --- | --- | --- |
| Domain: portable application logic | Product policy, state and workflows | ISO C, public `<crux/NAME.h>` headers that are not frozen, `crux::` usage targets, qualified standard profiles such as Sockets, and the product's own port headers | Zephyr, board, vendor or Crux private headers; composition interfaces; Devicetree identifiers; provider selection | Linux, with Crux's Linux providers and fakes of its ports |
| Adapters and platform composition, owned by the product | The implementation of each port; board configuration, Devicetree, Kconfig, provider selection, mounting, device initialisation, toolchain requirements and linkage | Any Zephyr API, driver or subsystem; Crux public headers and composition interfaces | Crux private headers and `ports/` include paths | `native_sim`, with Zephyr emulators where they exist, and the board |
| Crux platform services | Public contracts, usage targets, providers and private resource state | Zephyr or Linux, inside providers | Product knowledge, application policy or a generic OS abstraction layer | Crux's own Linux, `native_sim` and board evidence |

Below these layers, the OS and board support own kernel services, drivers and hardware bindings, and define no application policy.
An application declares which of its code is portable and which is platform composition.

A **port** is a header that the product owns, in the domain's tree, written in the product's terms (a temperature, a valve position, a measurement period) and not in a device's terms such as a register or a bus.
It holds no Zephyr type.
An adapter implements it, and a fake implements it in tests.
The Core product sample declares one port in [`product_port.h`](../samples/core_product/common/product_port.h), and its Zephyr application implements it:

```c
/** Read the temperature in millikelvin. Return 0 on success and a negative value on failure. */
int product_port_read_temperature(int32_t *millikelvin);
```

Crux publishes no product ports: a product that needs a Zephyr feature that Crux does not offer writes an adapter.
A port becomes a Crux capability only under [Extending Crux](#extending-crux) and the rule against pass-through wrappers in [AGENTS.md](../AGENTS.md#engineering-approach).

Where Zephyr is allowed (Decision 2):

| Place | Zephyr allowed |
| --- | --- |
| Product domain | No |
| Product adapters and platform composition | Yes. A vendor HAL only where Zephyr has no driver |
| Crux public headers, `components/<c>/include/crux/` | No |
| Crux composition interfaces, `components/<c>/ports/zephyr/include/crux/` | Only where a binding needs a Zephyr type ([rules](composition-interfaces.md)) |
| Crux providers, `components/<c>/ports/zephyr/` | Yes |
| The `zephyr/` folders of Crux samples, and tests | Yes, by role. This does not extend to reusable portable logic |

Users of a Crux API include `<crux/...>` headers and link its public CMake target.
Users of Sockets include the [qualified standard headers](networking-contract.md#socket-profile) and link `crux::sockets`; Crux adds no socket wrapper.

**Checks.** Crux checks its own trees with `scripts/check-native-interfaces.py` and `cmake/CruxConsumerBoundary.cmake`.
For a product, the ADR recommends an include check per zone and a Linux build of the domain, where a Zephyr header does not exist and its include fails to compile.
The product owns both checks and may make them stricter.
The application template carries an example include check (`templates/product/check_domain_includes.py`) and no Linux build script for the domain.
Lexical checks can be bypassed and need review.
The [native-free consumer policy](native-interface-policy.md) defines the permitted standard APIs, the restrictions and the limits of the checks.

### Threads and frozen APIs

Thread, Sync and Serial are frozen for new product code: they gain no features and no real-time extension, and existing users keep working.
Product code uses the facilities of the OS instead ([Choosing an API](choosing-an-api.md#frozen-for-new-product-code-thread-sync-and-serial)).

Crux's own services keep a narrow Crux Thread and Sync, with Zephyr and Linux providers; they do not move to Zephyr kernel objects ([ADR-0003](decisions/0003-p9-result-services-keep-narrow-thread-sync.md)).

## Management services

The management services let an operator manage a device from a browser, a terminal or a file transfer client.
Crux provides the mechanisms; the product owns its user interface, its role policy and its security conclusions.

| Part | Components | Responsibility |
| --- | --- | --- |
| Channels | Web over HTTPS, command line over serial and SSH, SFTP | Translate a protocol, and enforce the access class that a route or command declares before its handler runs |
| Services | Configuration service, status, network settings, file service, TLS certificate, reboot | Do the work, and check the caller's permission |
| Access | Access | Hold accounts, roles and sessions, and decide each permission |
| Records and secrets | Security events, credential store | Record management activity; store accounts, device keys and certificates |

Three rules hold the parts together:

1. **Services decide permission.** An operation takes the caller's session and checks the permission itself, so a new channel cannot widen access. This holds for the six services in the table. The [update agent](update-agent-contract.md#update-commands) and the [image-state contract](image-state-contract.md) check no permission: the command or route that calls them must check it (`update.install`, `update.read`). A product handler whose permission depends on the resource calls `crux_access_check()` itself.
2. **Providers only authenticate and transport.** The types of an SSH or TLS library appear in no public header.
3. **Portable first.** The cores run on Linux with fake providers. Only providers touch Zephyr or a cryptographic library.

Ten of these twelve components use Crux Sync, and four of the ten (network settings, reboot, security events and web) also start Crux Thread workers.
The command line uses Thread and Serial, and SSH uses native threads, a known exception of ADR-0003.
Services call product code on several threads, so share state through the [shared-state pattern](choosing-an-api.md#state-shared-with-crux-service-callbacks).

**Limits.** The credential store is not confidential against a person who can read the medium and the chip ID.
Do not assume that a service is verified on a board: [Component readiness](component-readiness.md) states its evidence.
[Secure management in a product](management-in-a-product.md) gives the steps, options, boot order and limits, and the [review guide](secure-management-review.md) the trust boundaries, threats, assumptions, tested clients and open items.

## Component ownership and source layout

Each component owns its public contract, common code, private helpers, build definitions and optional OS-specific implementations:

```text
components/<capability>/
  include/crux/          # Public C declarations, when needed
  src/                   # Common code and private interfaces
  ports/<os>/            # Optional, genuine OS-specific implementations
  CMakeLists.txt         # Component-owned Linux build integration, where applicable
```

- Public paths in the shared `crux/` include namespace are unique across components.
- Implementation headers and native requirements stay private, except for the usage-profile and toolchain requirements that the [native-free consumer policy](native-interface-policy.md) approves.
- OS-specific ports use the OS name, such as `linux` or `zephyr`. An OS-independent memory implementation is not automatically a Linux port.
- `host` names the development and test role, not an operating system.
- Consistency does not require empty port directories, central backend registries, duplicated public headers or uniform test subdirectories.

**Composition targets.** A new platform-specific composition target is named `crux::<capability>_<os>`, and its implementation target `crux_<capability>_<os>`.
An API-family name such as `posix` needs a separately verified support contract, because POSIX calls alone do not establish cross-OS support.
These names do not imply production qualification.

A composition target is not a portable usage target: the native-free consumer check rejects it, and only platform composition code or a final application executable links it.
`crux::file_zephyr`, which binds a mounted directory to the File provider, is the example: see [File root binding](file-composition-interface.md) and the [composition interface rules](composition-interfaces.md).

### Repository layout

| Path | Purpose |
| --- | --- |
| `components/` | Public interfaces, shared implementations and OS-specific ports |
| `framework/` | The optional [framework](framework/README.md) ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md)); its tests are in `tests/framework/` and its documents in `docs/framework/` |
| `zephyr/` | Out-of-tree Zephyr module integration |
| `samples/` | Capability examples, board-only images and web front ends ([kinds of samples and their file rules](../samples/README.md)). A helper that a sample owns is not automatically public API |
| `templates/` | Copy-and-start skeletons for product, hardware and kit repositories |
| `tests/` | Linux, Zephyr, build-policy and target tests, grouped by capability or purpose, with the [periodic Time scenario](../tests/time_periodic/README.md) and the [board probe images](../tests/board_images/integration_probe/README.md) ([test guide](../tests/README.md)) |
| `web/` | Management API specification and browser examples ([web guide](../web/README.md)) |
| `scripts/`, `tools/` | Set-up, build, analysis and test commands; board test tooling outside the runtime build |
| `cmake/`, `patches/` | Shared build helpers and checks; patches for upstream projects |
| `.devcontainer/` | Development environment |
| `docs/` | Guides, contracts and decision records |

### Applications

No application exists, and no `applications/` folder.
[When an image is an application](../samples/README.md#when-an-image-is-an-application) holds the conditions for a new one, its name and the limit on their number.

These images compose several capabilities:

| Image | Role | Source |
| --- | --- | --- |
| Template application | The single maintained starter image of a product, framework based | `templates/product/app/` |
| Framework base image | The framework without an application, and the `minimal` build check | `tests/framework/fixture/image/`, a test fixture |
| Accepted normal board image | The restore image of the board test tooling | `tests/board_images/integration_probe` |
| [Integrated management image](ssh-integrated-image.md) | The management services on `native_sim` | `tests/native/management_ssh` |

### Current capability integration

This inventory names each capability, its purpose and its contract.
It is not a qualification matrix: [Component readiness](component-readiness.md) holds the providers, compositions, evidence, gaps and stability tier of each component, and the [build guide](build.md#capability-and-provider-selection) its build options.

**Platform capabilities**

| Capability | Purpose | Contract |
| --- | --- | --- |
| Base | Common status declarations and the Crux release version | Headers [status](../components/base/include/crux/status.h) and [version](../components/base/include/crux/version.h) |
| Time | Typed monotonic and real time, authority, calendar and optional CPU busy-wait | [Time](time-contract.md) |
| Thread, Sync (frozen for new product code) | Bounded joinable workers; nonrecursive mutexes and bounded semaphores | [Thread and Sync](thread-sync.md) |
| Netif | Read-only status of the primary network interface | [Networking](networking-contract.md) |
| Sockets | Qualified profile of the standard API for IPv4 clients | [Socket profile](networking-contract.md#socket-profile) |
| Configuration | Validation of scalars and bounded strings, explicit save and load | [Configuration](configuration-contract.md) |
| File | Bounded synchronous file operations | [File](file-contract.md) |
| Logging | Validated bounded text records and filtering, with optional file log and remote syslog | [Logging](logging-contract.md) |
| System | Service observations, reset diagnostics and a single-owner watchdog | [System](system-contract.md) |
| Serial (frozen for new product code) | Bounded synchronous UART and TTY byte transfer | [Serial](serial-contract.md) |
| GPIO (frozen as Experimental) | Synchronous input on one logical line | [GPIO](gpio-contract.md) |
| I2C (frozen as Experimental) | Synchronous 7-bit transfers on one controller | [I2C](i2c-contract.md) |
| SPI (frozen as Experimental) | Synchronous full-duplex byte exchange with one peripheral | [SPI](spi-contract.md) |
| Image state (Experimental) | Query, test request and confirmation for one image in two slots | [Image state](image-state-contract.md) |
| Update agent (Experimental) | Installation of a checked image through image state | [Update agent](update-agent-contract.md) |

**Management services**, all Experimental

| Capability | Purpose | Contract |
| --- | --- | --- |
| Access | Accounts, roles, sessions and permission checks for the management channels | [Access](access-contract.md) |
| Command line | Permission-aware command registry and the login of the serial console | [Command line](cli-contract.md) |
| SSH provider (private) | Keeps SSH library types out of the command line, SFTP and access adapters. A product starts SSH through `<crux/ssh_zephyr.h>` | [Provider](ssh-provider-contract.md), [SSH start](composition-interfaces.md#the-ssh-start) |
| Command line over SSH | Interactive shell and `exec` requests on the command line | [Design](cli-over-ssh.md) |
| SFTP | File transfer over SSH on the file service, with direct writes only and no file times | [Design](sftp-design.md) |
| Web | Project routes with a mandatory access class, over the Zephyr HTTP server | [Web](web-contract.md), [sessions](web-session.md), [management APIs](web-management-apis.md) |
| File service | Declared file areas with permissions, limits and managed uploads; not atomic across power loss | [File service](file-service-contract.md) |
| Configuration service | Permissions per parameter, text forms and a polled lock above Configuration. Accepted is not applied; sensitive is write-only, not encrypted | [Services](status-configuration-services.md) |
| Status service | Permission-filtered status items and their JSON form. A read can delay a control thread, and no bound is stated | [Services](status-configuration-services.md) |
| Network settings | Checked and saved IPv4 settings, decided at boot with a fallback to the defaults; DHCP and a second interface as build options | [Network settings](network-settings-service.md) |
| Reboot | A restart that an authorised user requests and the application can refuse | [Reboot](reboot-service.md) |
| TLS certificate | The device's key and self-signed certificate, requests, and an operator's replacement checked for format and key match only | [TLS certificate](tls-certificate.md) |
| Credential store | One sealed image in two slots for accounts, device keys and certificates | [Credential store](credential-store.md) |
| Security events | Bounded records of management activity with counted loss; kept across a restart only with the optional file store | [Security events](security-event-contract.md) |

## Build and platform composition

The root `CMakeLists.txt` supports the Linux development build.
The `zephyr/` directory integrates Crux as an out-of-tree module, and Kconfig and the application's configuration select the OS facilities.
`west.yml` pins the Zephyr baseline.

Public targets such as `crux::time` are usage contracts for consumers.
Implementation targets, their private include paths and their link dependencies belong to the selected composition.
**A public target is not an installed SDK package, and not every component links its provider in the same way.**
Do not add private provider paths to an application to work around a missing integration; follow the [source-tree consumer contract](build.md#external-linux-application-using-crux-source).

The composition selects each provider explicitly.
For [Time](time-contract.md), it must not fall back silently to a test provider, and a change between Linux and Zephyr providers does not change the portable API.
The [Build and Integration Guide](build.md) gives the build paths, provider selection and troubleshooting. It establishes no general OS, board or toolchain compatibility.

### Static resource bindings

A Zephyr composition binds each logical role below to one resource at build time; this is not general device discovery.
A successful cross-build of a binding shows configuration and linkage only, not operation on a board.

| Role | Selected by | Owner and limits |
| --- | --- | --- |
| Serial port 0 | Devicetree alias `crux-serial0` | One exclusive owner. A missing, unsupported or known conflicting UART fails the build; pin conflicts are the board composition's ([Serial](serial-contract.md)) |
| Logging output | `zephyr,log-uart` | Zephyr's deferred logging owns the output. Unsupported UART modes and known Console, Shell, Serial, management and Bluetooth conflicts fail the build, apart from the documented [Console cases](logging-contract.md) |
| Log files | `CONFIG_CRUX_LOG_FILE` and a File root for them alone; in a framework image File root 5, the directory `logs` | The file log's thread makes every File call ([file log](logging-contract.md#file-log)) |
| Primary network interface | `net_if_get_default()` | Platform composition owns selection and start; Netif only observes ([Networking](networking-contract.md)) |
| GPIO line 0, I2C controller 0, SPI peripheral 0 | Aliases `crux-gpio0`, `crux-i2c0` and `crux-spi0` | One instance each; I2C and SPI have no deadline or Crux lock. The [GPIO](gpio-contract.md), [I2C](i2c-contract.md) and [SPI](spi-contract.md) contracts list what fails the build |
| Storage | No target storage binding here | The simulator-only File provider is neither evidence for a target Flash layout nor permission to enable target storage |

## Engineering and validation boundaries

Crux uses complementary kinds of evidence, and none implies another:

| Validation | What it demonstrates | What it does not prove |
| --- | --- | --- |
| Linux builds, tests and sanitizers | Portable behaviour and selected Linux implementation paths | Zephyr or physical board behaviour |
| Independent C and C++ consumer builds and negative dependency checks | Selected public usage, source and build boundaries | Every possible API or ABI combination, or product integration |
| Zephyr `native_sim` and Twister | Selected Zephyr integration under simulated conditions | Target peripheral timing or physical persistence |
| EVKB firmware cross-builds | A selected target configuration compiles and links | Boot, Flash safety or real peripheral behaviour |
| Identified physical board tests | Only the documented hardware scenario and limits | Broad production readiness, other boards or endurance |

Run tests in proportion to the change, and keep the existing contract and boundary protections, including negative tests.
A documentation change alone does not need unrelated full test suites.
Physical programming, reset and Flash operations need approval for the specific task and a verified target set-up.

Evidence records keep their original source, board and toolchain identity.
The documentation guidelines say [how to state the status of a hypothesis or exit criterion](documentation-guidelines.md#status-of-a-hypothesis-or-exit-criterion).

## Extending Crux

Before you add or significantly change a capability:

1. Identify the real consumer requirement, and check whether an existing capability or a qualified standard API is sufficient.
2. Define the minimum public contract, with its ownership, errors, lifetime, concurrency and execution-context limits.
3. Identify the trust boundary.
   - State whether the capability accepts data or control from outside the image, such as network, serial, storage or inter-process input, and whether a security function depends on it.
   - Scale input validation, negative tests and review depth to that boundary and usage.
   - Security decisions reject missing, invalid or ambiguous values rather than silently replacing them. Operational fault response remains application policy.
   - Keep development-only entry points identifiable, and removable or disabled in production configurations.
4. Keep consumer-facing declarations native-free. Add common logic and optional OS ports only as the contract justifies.
5. Define the public usage target, the explicit platform composition and the supported environments without leaking private dependencies.
6. Add focused Linux, Zephyr and independent consumer evidence for the actual claim. Record unsupported configurations rather than masking missing providers.

[Adding a component](adding-a-component.md) gives the steps.
Use [CONTRIBUTING](../CONTRIBUTING.md) for code, pull request and review requirements and [AGENTS.md](../AGENTS.md) for AI execution boundaries.
Material API and architecture decisions need the applicable review or approval; this page authorises no new capability and no hardware operation.

## Private execution context

`components/interrupt/src/interrupt.h` declares the private query `crux_is_in_isr()`; the build selects its Linux or Zephyr implementation.
No public Interrupt header or `crux::interrupt` usage target exists.
Time, Thread, Sync and System use it and keep their own eligibility rules, including System's refusal before the kernel starts.
A context that is not an interrupt does not by itself make a call eligible or safe in a POSIX signal handler.
Base stays header-only and OS-independent, and Time never depends on Thread or Sync.
