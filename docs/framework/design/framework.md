# Framework overview

A product developer who builds a device on Crux gets from the framework a device that starts its platform services in one defined order, offers device management, supervises its own health and recovers from faults.
The product keeps its application, the application's threads and their timing, its output safe state and its board files, and the framework imposes no execution model on the application.
The framework is part of the Zephyr module `crux` of this repository, which the product imports with west.
This repository is not a product: it holds the framework, and as a real downstream consumer of Crux it also shows where Crux's interfaces fall short (D12).
This page explains what the framework gives, who does what and how a product joins it.
The [specification](framework-spec.md) holds the requirements, the application interface, the operating model and the decisions, and the [platform gaps](framework-platform-gaps.md) hold the Crux constraints at the pin and the Crux interface of each service.
The [threat model](framework-threat-model.md) holds the assets, interfaces and threats that the security requirements answer.

## Concepts

- A **product** is a firmware repository outside this repository that imports `crux`, which holds the framework, and adds an application.
- An **application** is the product code that joins the framework: the product's own control software or a third-party application runtime.
- The **base image** is the one image that this repository builds: web management, the serial command line, time synchronisation and health supervision, and no application.
- The **application template** is a folder of this repository that a product team copies once to start a product repository: `main()`, configuration, board files, a west manifest and tests, with no framework logic ([specification section 7.5](framework-spec.md#75-application-template-d20)).
- The application creates its own threads with Zephyr and calls Crux's public APIs directly.

```mermaid
flowchart TB
    app["Product: main() and the application"]
    framework["Framework: startup, supervision, device management"]
    crux["Crux services"]
    zephyr["Zephyr kernel and drivers"]
    board["Board"]
    app -->|descriptor| framework
    app -->|public APIs| crux
    framework --> crux
    crux --> zephyr
    app -->|threads| zephyr
    zephyr --> board
```

The [startup sequence](framework-spec.md#41-startup-steps) shows how the start function, the supervisor, the Crux services and the application interact.

## Responsibilities

- **Crux** is responsible for hardware and OS abstraction and for the reusable platform services: Access, command line, web, configuration, status, logging, time, file, sockets, and system (reset cause and watchdog).
  It is not responsible for the startup order of a device, its health policy or the application contract.
- **The framework** is responsible for the startup and composition of the Crux services, health supervision (watchdog, boot counter, safe mode, diagnostics) and the application integration contract.
  It is not responsible for how an application schedules and executes its work.
- **The application or third-party application runtime** is responsible for its own scheduling and execution model: its threads, their priorities, periods and timing.
  It is not responsible for the startup of the platform services or the hardware watchdog.
- **The product** is responsible for the recovery policy choices that the framework offers (start prerequisites, runtime dependencies and the application's response to them, safe-mode threshold, watchdog policy), the output safe state and output protection during a reset with their hardware, the storage medium, device preparation and its board files.
  It is not responsible for the framework's internal policy.
- **The manufacturer**, the organisation that places the end product on the market, holds the organisational duties of the EU Cyber Resilience Act, such as vulnerability reporting, the risk sign-off and the support period ([specification section 6.6](framework-spec.md#66-organisational-duties)).

## Capabilities

| Capability | What the product gets | Current state | Target |
|---|---|---|---|
| Device management | An HTTPS web UI for status and parameters (no web reboot route is built), and a serial command line with first-account setup, whose `account` commands create further accounts; no web route does ([C21](framework-platform-gaps.md#c21-creating-a-further-account)) | Web management on Crux's Mbed TLS profile, and the serial command line on a second UART, or on the log UART in the template's SSH build for the RT1060-EVKB ([C6](framework-platform-gaps.md#c6-console-and-logging-uart)); as a build option, the SSH command line and SFTP on the Wolf profile, without web management ([C7](framework-platform-gaps.md#c7-ssh-and-tls-profiles)) | HTTPS on the Wolf TLS profile as a build option |
| Configuration | Parameters of the framework and the application, shown and changed through device management | Saved with a Settings File selection, shown on LittleFS on `native_sim` ([C22](framework-platform-gaps.md#c22-settings-file-initialisation-not-public)); not persistent on the FatFs board images ([C4](framework-platform-gaps.md#c4-configuration-saving-needs-a-power-cut-safe-file-system)) | Saved on a power-cut-safe file system, LittleFS on the reference board |
| Health monitoring | Device state, application state, service health, reset cause, last-fault record and watchdog state in the status service | Each started Crux service thread supervised by its progress; Zephyr's threads read indirectly ([C8](framework-platform-gaps.md#c8-crux-service-threads-and-supervision)) | Unchanged |
| Fault recovery | A watchdog reset on a hang, a retained fault record, a boot counter, safe mode and health-gated image confirmation | Watchdog reset, retained fault record, boot counter and safe mode in the framework; images prepared for MCUboot; with the Experimental [update commands](../capabilities.md#update-commands) an operator installs an image, and its confirmation is health-gated, not yet on a board ([C10](framework-platform-gaps.md#c10-image-state)) | Health-gated confirmation through Crux's image state contract |
| Application integration | A descriptor with four entries, watchdog channels, status items, parameters and a data root | In the framework at the lowest stability tier, tested with a fixture application on `native_sim`; no product uses it | Validated by a first real runtime consumer |
| Project start | An application template to copy, whose copy imports Crux, which holds the framework, at a pinned revision | The application template `templates/product/`; a copy builds, runs and tests on `native_sim` in the full tier, which a documentation-only change skips while it is developed ([selection rules](../../ci.md#selection-rules)), and builds for the reference board in the nightly checks | Built and tested in CI from the same commit as the framework |
| Platform integration | The Crux services for time, logging, network, storage, sockets and system, composed in one start order, with per-board values in board files | Composed in the base image; the reference board is the RT1060-EVKB | Further boards when one enters the scope ([C12](framework-platform-gaps.md#c12-soc-gates)) |

The [service mapping](framework-platform-gaps.md#service-mapping) names the Crux interface behind each capability.

## How a product joins

A product is a workspace application whose repository is the west manifest repository (west's T2 topology), the shape that Crux's `templates/product` also uses and that the application template provides:

```text
product/                 the west manifest repository
  west.yml               imports Crux, which holds the framework, at a pinned commit
  app/
    CMakeLists.txt
    prj.conf             build options, including the framework's Kconfig symbol
    src/main.c           main(), which passes the application's descriptor to the start function
    boards/<board>.conf  per-board values
    boards/<board>.overlay
```

The manifest of the application template, [`templates/product/west.yml`](../../../templates/product/west.yml), is the one home of the reference configuration on Crux's Mbed TLS profile: it imports the Crux manifest, which brings in Zephyr, and blocks the three wolf projects.
A product on the Wolf profile needs another manifest ([C7](framework-platform-gaps.md#c7-ssh-and-tls-profiles)).

Enabling configuration:

- One Kconfig symbol in `prj.conf`, `CONFIG_CRUX_FRAMEWORK`, turns the framework module on.
- The build options of [specification section 7.1](framework-spec.md#71-build-options) select the transports, the start prerequisites, the safe-mode threshold and the deadlines.
- The board files set the devicetree roles: the aliases `crux-serial0` and `crux-watchdog0`, the `chosen` node `zephyr,log-uart` and the node label `crux_framework_storage` ([specification section 7.2](framework-spec.md#72-boards-and-variants)).

Build and run commands:

| Command | What it does | Available |
|---|---|---|
| `west twister -p native_sim/native/64 -T tests/framework` | Runs this repository's `native_sim` scenarios of the framework; they need the framework's manifest and the Mbed TLS group, which the Dev Container does not set up ([Tutorial, steps 3 and 4](../tutorial.md#3-switch-the-workspace-to-the-frameworks-manifest)) | Now |
| `bash scripts/framework/build-board.sh base` | Builds the base image for the RT1060-EVKB; it needs the Mbed TLS group too ([board bring-up](../board-bring-up.md)) | Now |
| `west init -l product-x` and `west update` | Fetch Zephyr and Crux, which holds the framework, into a product workspace | Now, in a copy of the [application template](../../../templates/product/README.md) |
| `west build -b <board> app` | Builds the product image | Now, in a copy of the application template |
| `west build -b native_sim/native/64 app -t run` | Builds and runs the product image on `native_sim` | Now, in a copy of the application template |

The [tutorial](../tutorial.md) runs the Twister command in Crux's Dev Container after it has switched the workspace to the framework's manifest, and [board bring-up](../board-bring-up.md) runs `scripts/framework/build-board.sh`.

Integration order:

1. Copy the application template, or create the product workspace from the manifest, and turn the module on.
2. Add the board files with the devicetree roles.
3. Build the product with no descriptor: the framework services that the image selects run, as in the base image, and device management answers.
4. Add the application's descriptor and its entries.
5. Select the start prerequisites, the runtime dependencies, the safe-mode threshold and the deadlines.
6. Prepare the device: the volume and the device identity ([specification section 5.5](framework-spec.md#55-device-preparation-d11)).

The application template's `main()` is the code example of the application interface; CI builds it, so it matches a tested build.

## Base image

The base image is the framework with no application: the base image's `main()` calls the start function with no descriptor, and the framework services that the image selects run.
A test-only fixture application under `tests/` exercises the application interface in a contract test; a product starts from the application template instead.

## Application states

The framework calls the application's entries and tracks its state; a hang resets the device instead of ending in a state, except as in [specification section 4.3](framework-spec.md#43-runtime-supervision).

```mermaid
stateDiagram-v2
    state "Not initialised" as NotInit
    [*] --> Absent: no descriptor
    [*] --> NotInit: descriptor
    NotInit --> Initialised: init succeeds
    NotInit --> Fault: init fails
    NotInit --> Held: safe mode
    Initialised --> Running: start succeeds
    Initialised --> Fault: activation or start fails
    Initialised --> Held: start not called
    Held --> Running: operator start after a prerequisite hold, all prerequisites healthy
    Running --> Stopped: stop succeeds
    Running --> Fault: fault reported, stop succeeds
    Stopped --> Running: operator start
    Held --> [*]: reset
    Fault --> [*]: reset
```

## Health and recovery

A failure that is not a hang degrades the failing service, and the device when the service is required, and is reported; a hang ends in a reset, except as in [specification section 4.3](framework-spec.md#43-runtime-supervision).
Repeated fault resets lead to safe mode, a recovery-oriented service set from which an operator recovers the device.

```mermaid
flowchart TD
    failure["Failure"] --> hang{"Hang?"}
    hang -->|no| degrade["Degrade and report"]
    hang -->|yes| armed{"Hardware watchdog armed?"}
    armed -->|yes| reset["Latch the fault and stop feeding, then write the retained record, best effort: watchdog reset"]
    armed -->|no| soft["Write the retained record, then software reset"]
    fatal["Fatal error"] --> soft
    reset --> classify["Next boot: classify the reset and update the boot counter"]
    soft --> classify
    classify --> limit{"Counter reaches N?"}
    limit -->|no| normal["Normal boot"]
    limit -->|yes| safe["Safe mode: recovery-oriented services, no application"]
    safe --> exit["Operator command clears the counter and resets"]
    exit --> normal
    normal --> stable["Successful boot: the counter clears"]
```

A successful boot is a stable period in which the device is operational and the application is neither in fault nor held ([specification section 5.2](framework-spec.md#52-boot-counter-and-safe-mode-d4)).
