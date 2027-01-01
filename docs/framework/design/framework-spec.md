# Framework specification

This page specifies the framework: its requirements, application interface, operating model, recovery, build options, application template, verification and decisions.
The page changes no source code; the [architecture](../architecture.md) and the [capabilities](../capabilities.md) describe the current images.

## 1. Scope and conventions

"The pin" is the Crux revision that these pages describe; the framework pins no Crux commit, and Crux's own [`west.yml`](../../../west.yml) pins Zephyr v4.5.0.
Every Crux reference in these pages is to the pin unless it names Crux `main`, and the [platform gaps](framework-platform-gaps.md) are checked at the pin.
A Crux line reference gives the line at the pin, so the line can differ at another revision; a Zephyr line reference belongs to the Zephyr release that its text names.
A Crux fact holds at the pin unless it carries one of these status words:

| Status word | Meaning |
|---|---|
| Resolved | The Crux change is at the pin; the gap keeps its entry and number for the references to it, and its interim state stays in force until the framework adopts the change (section 8.5) |
| Crux `main` | Holds on Crux `main`, not at the pin |
| Planned in Crux | Crux has decided the change; it is on neither the pin nor `main` |
| Crux change needed | The framework needs the change; Crux has not decided it |
| Deferred by Crux | Crux has decided to postpone the change |

A Crux change is named by its subject.
Each rule carries one label:

| Label | Meaning |
|---|---|
| Established mechanism | A documented mechanism of Zephyr, west or Crux, used as its documentation describes or recommends |
| Decision (Dn) | A choice of this framework among valid options; [section 9](#9-decision-register) holds decision Dn |
| Platform constraint or interim | Forced by Crux or Zephyr at the pin, or a state accepted until a planned or needed platform change exists; the [platform gaps](framework-platform-gaps.md) name the change |
| Reference configuration | Values for the RT1060-EVKB reference board, which a product tunes |
| Product decision | A choice that the framework leaves to each product |

A heading's label applies to every rule under it that carries no label of its own.
Where a decision lets a product choose differently, the text says so.
Requirements use the indicative mood throughout instead of the "shall" of ISO/IEC/IEEE 29148 (not read), and each traces to verifiable criteria.
Each security, vulnerability handling and quality requirement carries a practice label in [section 6.4](#64-practice-basis), and each rule of the application template carries a practice label or its decision in [section 7.5](#75-application-template-d20); each versioning rule in [section 7.6](#76-versioning-d21) carries a practice label or is a decision (D21):

| Practice label | Meaning |
|---|---|
| Standard | Required or recommended by a standard, regulation or upstream project for this kind of product |
| Documented but optional | A mechanism that upstream documents and leaves to the integrator |
| Project-specific workaround | A choice of these pages that fills a gap of a tool or platform |

A practice label rests only on a source whose text was read for these pages.
These labels mark the other sources and statements:

| Source label | Meaning |
|---|---|
| not read | A source cited by name or number whose text was not read |
| unofficial text | Text of the EU Cyber Resilience Act, Regulation (EU) 2024/2847, read from an unofficial reproduction, not checked against the Official Journal |
| assumption | A statement of fact that no read source or check confirms |

[Section 10](#10-terms) defines the terms of these pages; the [glossary](../../glossary.md) defines the others.

## 2. Requirements

The criteria are in [section 8.4](#84-criteria).

| # | Functional requirement | Criteria |
|---|---|---|
| F1 | The framework composes the Crux services of the [service mapping](framework-platform-gaps.md#service-mapping) and starts them in a defined order from one start function. | 1, 6 |
| F2 | The base image runs the framework services that criterion 1 names, with no application. | 1, 2, 3, 15 |
| F3 | An application joins only through the interface of section 3, and the framework imposes no execution model on it. | 4, 5, 8, 14, 20, 21, 22, RDY6 |
| F4 | Device management offers HTTPS web management and a serial command line, and SSH in builds that carry its licensed stack. | 26 |
| F5 | The framework and the application register configuration parameters and status items, which device management shows. | 4 |
| F6 | The product selects the build options of section 7.1 with Kconfig. | 27 |
| F7 | The repository holds an application template that a product team copies to start a product repository; the template holds no framework logic, and its copy imports Crux, which holds the framework module, at a pinned revision (section 7.5). | 47, 48, 49 |

| # | Reliability requirement | Criteria |
|---|---|---|
| R1 | The hardware watchdog supervises the device from startup step 2 of the start function on, through startup and runtime (section 4). | 6, 7, 9, 19, 20, 21, RDY1 |
| R2 | A hang ends in a reset, except a hang of time synchronisation or SSH, which raises an alarm only (approval pending: D4), or resets later when the product asks for it (section 4.3, decided: D4). After a reset the next boot reports the reset cause as far as the hardware reports it and a detailed fault record only when one could be written before the reset, while a failure that is not a hang degrades the failing service, and the device when the service is required, and is reported. | 7, 8, 9, 16, 18, RDY1 |
| R3 | Repeated fault resets lead to safe mode, a recovery-oriented service set from which an operator can recover the device, and a fault in safe mode's own services is recovered by the boot loader or the product's recovery path (section 5.2). | 10, 11, 17 |
| R4 | The product declares start prerequisites, which the framework checks before every application start, and runtime dependencies, which the framework reports while the application runs (section 4.7). | 6, 10, 23 |
| R5 | In product builds, the application does not start when the hardware watchdog cannot be armed. | 10, 19 |
| R6 | Every startup step of a normal boot has a measured duration; steps 3 to 12 have a software deadline, and steps 1 and 2 have none, because the supervisor that enforces the deadlines starts in step 2, so they are bounded by their content (section 4.1), and first-boot key generation belongs to device preparation. | 31, RDY4 |
| R7 | Configuration that the framework or the application saves survives a reset and a power cut, and the application data cannot fill the space of the settings file and the credential store (section 5.4). | 12, 24, RDY1, RDY2 |

| # | Security requirement | Criteria |
|---|---|---|
| SEC1 | No default password exists, and the first account is created over a trusted path (IEC 62443-4-2 CR 1.5 (not read); ETSI EN 303 645 provision 5.1 (not read)). | 28 |
| SEC2 | A factory reset needs an authorised operator or a physical presence that the product defines, and no unauthenticated serial command erases the device. | 29, RDY4 |
| SEC3 | The items of section 6.2 are decided before the Product Ready level. | RDY5 |
| SEC4 | Every web route and serial command needs an Access login, except the login, its sign-in assets and first-account setup (section 6.2). | 34 |
| SEC5 | Failed logins on every interface are delayed and recorded as security events (section 6.2). | 43 |
| SEC6 | A product build refuses the development and test options and has the stack hardening options (section 6.2). | 38 |
| SEC7 | Web management uses at least TLS 1.2, only forward-secret cipher suites with authenticated encryption, and a stated key type (section 6.2). | 39 |
| SEC8 | A factory reset removes credentials, configuration, application data and persisted security events, keeps the device identity, and uses the erase method that the product records (section 5.3). | 42, RDY4 |
| SEC9 | The product records how the credential store's confidentiality and device binding are protected (section 6.2). | RDY5 |
| U1 | The update path refuses an image whose security counter is below the running image's (section 6.1). | RDY7 |
| L1 | The framework records the security events of section 6.2, and a product option turns their persistence off. | 44 |
| A1 | Connection, session, request size and request rate limits are build options with defaults, and overload degrades device management without affecting supervision (section 6.2). | 45 |
| MIN1 | The threat model states the data that the framework holds and the outbound traffic of the base image. | 46 |

| # | Vulnerability handling and quality requirement | Criteria |
|---|---|---|
| V1 | Every nightly and release build of the base image and of the product integration image produces an SPDX 2.3 SBOM of the application, Zephyr and every module, kept with the internal release record (section 6.3). | 35 |
| V2 | The SBOM is matched against a public vulnerability database nightly and at release, and a release needs a triage record for each match and fails while a match has the status affected with no fix, or under investigation (section 6.3). | 36 |
| V3 | The repository states a coordinated vulnerability disclosure policy, an advisory template and a Security section in its release notes (section 6.3). | 40 |
| V4 | The release manifest is signed and comes with a build provenance attestation (section 6.3). | RDY8 |
| H1 | The [threat model](framework-threat-model.md) covers each delivery stage, and products extend it. | 37 |
| H2 | A product security documentation template covers the user information that the framework affects (section 6.3). | RDY9 |
| Q1 | CI reports host-test coverage, analyses the Zephyr sources, fuzzes the portable parsers and scans for secrets (section 6.3). | 41 |

[Section 6.5](#65-cra-annex-i-traceability) traces these requirements to Annex I of the EU Cyber Resilience Act; these pages claim compliance with no standard or regulation.

| # | Portability requirement | Criteria |
|---|---|---|
| PORT1 | Nothing in the framework or the interface names a board or SoC, and per-board values live in board files (section 7.2). | 30 |
| PORT2 | The framework core (states, supervision policy, boot counter, application contract) is portable C with host tests, and OS-specific code lives in the adapter and composition zones (section 7.3). | 10, 13 |
| PORT3 | Linux functions are a later delivery stage, coordinated with Crux, in which the framework runs natively on Linux through Crux's Linux providers and not through `native_sim` (section 7.3). | A later specification |

## 3. Application interface

The application interface holds only what the framework owns (D1).
Its names are in the headers `framework/include/crux/app.h`, `app_management.h` and `framework.h`, and can still change (section 3.4).

### 3.1 Descriptor

The product's `main()` passes the descriptor to the start function.
Each entry is specified by the results it guarantees and the time it may take; how the application reaches them, including threads or work items of its own, is the application's choice.

- `init(ctx)` is mandatory and returns within its step deadline.
  - On success, every channel requirement, status item and parameter table that the application needs is registered, and none is registered later in the boot.
  - It may read its data root within the deadline; it does not depend on configuration, time, web management or the command line, which start after it.
  - On failure, nothing that `init` started is still running.
- `start(ctx)` is mandatory and returns within its step deadline.
  - On success, the threads that feed the activated channels run and feed within their reload periods.
  - On failure, every thread that `start` created has ended before it returns.
- `stop(ctx, reason)` is mandatory and returns within its deadline; the reason is an operator stop, a planned reset or an application fault.
  - On success, every thread of the application has ended, so the framework can release its channels.
  - An error return or a missed deadline is a hang (section 4.8).
- `safe_state(ctx)` is mandatory, puts outputs into the product's defined safe state and never blocks.
- `user_data` is a pointer of the product that the framework does not read; the descriptor stays valid for the program's life.

### 3.2 Context

The framework gives through `ctx` what it owns:

- registration of task watchdog channel requirements, and the handle that feeds each channel, with the lifecycle of section 4.4;
- registration of status items, which the framework adds to the status service;
- registration of a parameter table, which the framework adds to the configuration service;
- the assigned application data root of Crux File;
- read-only device state and service health;
- `crux_app_user_data()`, which returns the descriptor's `user_data`;
- a call that reports an application fault, which the framework handles on its own thread (section 4.8).

One call needs no `ctx`: `crux_app_restart()` restarts the device on purpose and names the reason, for example when the supply fails (section 5.1).
It works from any thread, before `init` and in safe mode, because the reason for a restart can come at any time.
It does not call `stop` and waits for no save and no update; an application that needs them ends its work before the call.

The application calls Crux's public APIs directly for logging, time, sockets, file access under its data root and configuration reads, and Zephyr directly for threads and synchronisation.
The framework does not wrap them, following the repository rule against pass-through wrappers.

An application adds commands to the command line at build time and not through `ctx`.
A module of the application states its command table with one record, `CRUX_CLI_MODULE()` of `<crux/cli_zephyr.h>`, the linker collects the records, and step 9 of the startup (section 4.1) passes the tables to Crux.
No call adds or removes a command at run time.
The records are an established mechanism (Zephyr iterable sections and the Crux command line contract); the rules below are project-specific workarounds with no external source.

| Rule | Detail |
|---|---|
| Module id | An id that starts with `crux_` belongs to a platform module, of Crux or of the framework; every other id is an application module |
| Place of the record | A source of the target `app` or of a library of a Zephyr module; Zephyr does not link a library that the application makes itself whole, so a record there is lost |
| Permission | Each command needs `app.read` when it only shows something and `app.write` when it changes something (`<crux/app_management.h>`); the framework gives `app.read` to both of its roles and `app.write` to the administrator, only in an image with a record of an application module |
| When `app.read` runs | `init` succeeded in this boot, the registrations are not released, the boot is not in safe mode and no fault is latched |
| When `app.write` runs | As `app.read`, and the application is running and no stop has begun |
| Otherwise | The command answers "service unavailable", and `help` still lists it |
| Handler | It runs on the thread of its session, so it stores a request for an application thread and never drives an output itself; `stop` ends that thread, and `start` clears waiting requests before the thread runs. The check is made once, before the handler: a command that passed it before a stop began still runs to its end. So the handler stores its request before anything that waits, such as a prompt or output |
| SSH | A command has the SSH channel only with `CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH`, in an image with the command line over SSH |
| Forced password change | No command runs during one |
| Refused module | The build fails on a module that Crux would refuse or that breaks a rule above. The start checks again: platform modules join first, so an application module never displaces a platform command; a module that Crux would refuse or that breaks a rule above is left out alone, the log names it, and the command line is degraded |

Code that is loaded at run time, such as a program of a programmable logic controller (PLC), cannot add a command; the module that runs it can.

With the Crux console on and `CRUX_FRAMEWORK_CLI_SERIAL` off, the framework starts no command line: a product's module record is then listed on a board but does not run, and `native_sim` refuses the image unless the product reads the records itself ([command line contract](../../cli-contract.md#limits-of-the-list-and-the-check)).

### 3.3 Call order and concurrency

| Rule | Detail |
|---|---|
| One caller | The framework calls `init`, `start` and `stop` from one framework thread, in that order, never concurrently with each other |
| Once | `init` runs once per boot; `start` runs once per transition to running; `stop` runs only in the running state |
| `safe_state` callers | The framework thread, after `stop` succeeded (an operator stop, a planned reset or a reported application fault) and after a failed `init`, activation or `start`; the supervisor, on a deadline overrun, a `stop` that returns an error or a channel expiry, when the application has been initialised (section 4.8); the thread that calls `crux_app_restart()`, when the application has been initialised (section 5.1) |
| `safe_state` and running threads | When the framework thread calls it, no application thread runs, because `stop` succeeded or no thread was started, so no application thread writes outputs after it; when the supervisor or a caller of `crux_app_restart()` calls it, application threads may still run and overwrite outputs until the reset; the framework thread, the supervisor and one caller of `crux_app_restart()` can call it at the same time as each other |
| `safe_state` constraints | It may run concurrently with the application's threads, so it is idempotent, takes no lock, allocates nothing and logs nothing |
| Partial `init` failure | The framework calls `safe_state`, releases the registrations (requirements dropped, status items marked unavailable, parameters not passed on to the configuration service), enters fault and calls neither `start` nor `stop` |
| Partial `start` failure | When activation or `start` fails, the framework calls `safe_state`, deletes the channels it activated, releases the registrations and enters fault; threads that `start` created are the application's to end before it returns its error |
| Reported application fault | The framework calls `stop` with the reason application fault and its deadline, then `safe_state`, then deletes the active channels and releases the registrations, and enters fault (section 4.8) |
| Released parameters | A parameter that has already reached the configuration service when the registrations are released, after a failed activation or `start` or a reported fault, is withdrawn with `crux_config_service_disable()`. The withdrawal follows the release on the application thread. While the configuration service is busy, for example with a save, the supervisor retries it once per period until it succeeds. A read then answers it as missing until the next reset, and the table stays borrowed for the program's life ([C20](framework-platform-gaps.md#c20-removing-a-configuration-parameter)) |
| Thread clean-up | The framework never aborts an application thread; `stop` ends them, and the framework then releases their channels (section 4.4); a `stop` that returns an error or passes its deadline is a hang (section 4.8) |
| Restart during startup | The framework's Crux Reboot policy refuses a restart, with the reason "Application startup has not ended", until the startup steps of an image with an application have returned, so that such a restart never skips the `stop` of a `start` that step 12 runs; the refusal is documented but optional (Crux `components/reboot/include/crux/reboot.h`), and the rule is a project-specific workaround |
| Second start function call | Refused, as is a descriptor without a mandatory entry |
| Framework boundaries | The application may not block framework threads, take framework locks or call device management |

Safe state is best effort.
The framework calls `safe_state` in the cases above, but not from the fatal error handler and not after a CPU lockup.
Once a reset is decided, the time until it is at most the watchdog timeout T; in a build without an armed watchdog, the software reset request has no hard bound, because it needs the supervisor thread to run (section 4.3).
The reset of the fatal error handler needs no thread and no watchdog.
During and across a reset, outputs keep a safe state only through the board's hardware default, which the product designs and documents.
IEC 61508-4 defines "safe state" for functional safety; these pages use the word in that sense and claim no safety integrity.

### 3.4 Stability

- The interface starts at the lowest stability tier, because no consumer exists to confirm its shape.
- It is validated against a first real runtime consumer (a product's control software or a third-party application runtime, not the fixture application or the application template) before its tier is raised.
- The tiers are those of [ADR-0001 section 4.1](../../decisions/0001-application-boundary-and-api-stability.md#41-tiers). [ADR-0032](../../decisions/0032-one-repository-for-crux-and-its-framework.md#decisions) M4 makes the framework headers a framework interface and sets its tier rule (F5); the framework [roadmap](../roadmap.md) records the status. No framework header carries a `Status:` line yet.
- A framework-owned periodic task that calls an application entry point is not part of the first version of this interface.

## 4. Operating model

This section defines the startup steps, the supervision periods, runtime supervision, the channel lifecycle, the application and device states, service health and the reactions to faults.
[Section 5](#5-recovery-storage-and-device-preparation) holds the mechanisms of recovery.

### 4.1 Startup steps

The product's `main()`, or the base image's, calls the start function once; the start function runs these steps in order, logs each step's name and result, and returns.

| # | Step | On failure |
|---|---|---|
| 1 | Read the Crux monotonic clock; read the reset cause once, keep the copy and clear the flags ([C2](framework-platform-gaps.md#c2-one-reset-cause-owner)); read and check the retained record; update the boot counter and decide normal boot or safe mode (section 5.2). | A missing clock stops startup; otherwise log, continue without the copy, and count a bad record as empty. |
| 2 | Start the supervisor thread, which arms the hardware watchdog with the one timeout T ([C3](framework-platform-gaps.md#c3-one-watchdog-activation-per-boot)) and supervises the startup steps. | The watchdog is "not armed"; startup continues, and the application does not start unless the build allows it (D14). |
| 3 | Mount the volume once with the keep policy and bind the application data root and the credential store roots. | Storage failed, and step 4 fails with it. |
| 4 | Start security events, the realtime clock, the credential store and Access, then start the TLS certificate module, which checks that the device identity exists; the framework sets Crux's option `require_existing_identity` only with `CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY`, off by default, so without it the step does not check it (interim state of section 5.5). Then, with `CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS`, apply the saved or the default IPv4 address, or start the DHCP client when DHCP is saved (section 5.4). Last, with `CONFIG_CRUX_FRAMEWORK_LOG_FILE`, start the file log, in safe mode too ([log files](../capabilities.md#log-files)). | Access failed; no saved address is then applied, and the default address stays; device management that needs accounts stays off (section 5.3). A missing device identity on a prepared volume, or one whose presence the step could not establish, sets safe mode for this boot, unless the build has the TLS identity option (section 5.5); in the interim state of section 5.5, no identity result sets safe mode, and `CRUX_TLS_CERTIFICATE_ERR_KEY_MISMATCH` keeps web management off. |
| 5 | Unless in safe mode or with no application: call the application's `init`, which registers the application's requirements (section 3.1). | Application fault, with the clean-up of a partial `init` (section 3.3). |
| 6 | Start the configuration service with the framework and application parameter tables, among them the five of the network settings; the network settings service and its worker start after step 7 and before step 10. | Configuration failed. |
| 7 | Start the status service with the copy from step 1 and the framework and application items. | Status failed. |
| 8 | Start time synchronisation, outside safe mode. | Time stays unsynchronised. |
| 9 | Collect the command modules of the image (section 3.2), pass their tables to `crux_cli_init()` with the guard of the application commands, and start the configured command line transports; `crux_cli_serial_start()` refuses a registry that is not ready (`components/cli/ports/zephyr/include/crux/cli_zephyr.h`, the preconditions of the start). | Command line failed. A module that is refused is left out alone, and the command line is degraded. |
| 10 | Register the TLS key and certificate written by device preparation, from the TLS certificate module, then start sessions, web management and the listener. | Web management failed; without a device identity, web management stays off (step 4). |
| 11 | Check the start prerequisites (section 4.7). | A start prerequisite is not healthy: the application is held, and the device is degraded. |
| 12 | Unless in safe mode, with an application fault, with a start prerequisite that is not healthy, without an armed watchdog in a build that refuses it, or with no application: activate the application's registered channels and call the application's `start` (section 4.4). | Application fault, with the clean-up of a partial start (section 3.3). |

Known deviation (project-specific workaround; no external source): the code runs steps 6, 7 and 10 as one step, "web management", with the deadline `CONFIG_CRUX_FRAMEWORK_DEADLINE_MANAGEMENT_MS`, so a retained record names that step (`framework/src/framework.c`, table `steps`).
A start of the TLS certificate module in step 4 that fails, for example with `CRUX_TLS_CERTIFICATE_ERR_KEY_MISMATCH`, has only the effect that step 4 states: web management stays off and reports failed (section 4.7).
The boot does not enter safe mode, except with `CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY` when the start finds the identity missing or cannot establish its presence (section 5.5).
The configuration and status services, which the step "web management" starts, stay started and healthy, and the reboot thread, the command line and the start prerequisites behave as after a successful start.
The device state changes only when the product selects web management as a required service (section 4.6).
The command line stays available because it is the operator's path to install or regenerate the certificate (no serial command does this yet: [recovery](../../tls-certificate.md#recovery)); documented but optional (Crux `components/tls_certificate/include/crux/tls_certificate_start.h`: after a refused start, only an install or a regeneration, for example from the serial console, makes a certificate active).

Known deviation (project-specific workaround; no external source), which no delivery stage removes: the code starts the command line (step 9) before time synchronisation (step 8), each with its own deadline and failure result (`framework/src/framework.c`, table `steps`).
With `CONFIG_CRUX_FRAMEWORK_SSH`, the SSH transport of step 9 is a separate step, `ssh`, with the deadline `CONFIG_CRUX_FRAMEWORK_DEADLINE_SSH_MS`.
With `CONFIG_CRUX_FRAMEWORK_FILE_AREA`, a separate step, `file area`, starts the [file area](../capabilities.md#file-area) before the command line; in an image with SFTP and without `CONFIG_CRUX_FRAMEWORK_UPDATE`, the `ssh` step starts it instead. The step `file area` runs with the deadline `CONFIG_CRUX_FRAMEWORK_DEADLINE_MANAGEMENT_MS`.

With the partition of the [reset record](#57-reset-record), the step `reset record` runs between steps 2 and 3, and step 3 mounts nothing unless that check allows it.
With `CONFIG_CRUX_FRAMEWORK_RESET_INPUT`, the step `reset input` follows it, with a deadline 12 s longer than the hold time, and step 4 carries out the reset that the input asked for, before Access starts (section 5.3).
Both steps run in safe mode too.
In every image the credential store starts before the saved settings are read, so that the reset removes the settings file before anything uses it.

```mermaid
sequenceDiagram
    participant M as main()
    participant F as Start function
    participant S as Supervisor
    participant C as Crux services
    participant A as Application
    M->>F: descriptor
    F->>F: Step 1 reset cause, retained record, boot counter
    F->>S: Step 2 start the supervisor
    S->>S: Arm the hardware watchdog
    F->>C: Steps 3 and 4 storage, credential store, Access, TLS certificate
    F->>A: Step 5 init
    F->>C: Steps 6 to 10 configuration, status, time, command line, web
    F->>F: Step 11 check the start prerequisites
    F->>A: Step 12 activate channels, start
    F-->>M: return
    Note over S,A: Runtime supervision
```

Startup watchdog rules (established mechanism for the parts that Crux and Zephyr provide; D4 for the step deadlines):

- The hardware watchdog is armed in step 2, before the first step that touches a medium or the network, so a hang in steps 3 to 12 ends in a reset.
- Step 1 only reads and writes registers and retained RAM, touches no storage medium or network, and is bounded.
- Each step from 3 on has a software deadline (Kconfig, reference values from board measurement); the deadlines of steps 5 and 12 bound `init` and `start`.
- While the current step is within its deadline, the supervisor feeds the watchdog at a period shorter than T.
- When a step passes its deadline, the supervisor first latches the fault and stops feeding, then writes the retained record with the step name, best effort, and the watchdog resets the device; in a build without an armed watchdog, the supervisor requests a software reset instead (section 4.3).
- The supervisor thread has a higher priority than the thread that runs the start function, so a long step cannot starve it (section 7.4).
- Zephyr's default main thread priority (`CONFIG_MAIN_THREAD_PRIORITY`, 0) is above the supervisor, so the base image and each product set it into the startup band.
- T is one value for the whole boot (C3): it covers the supervisor's feed period plus a scheduling margin, inside the provider's supported range; the step deadlines are independent of T.
- Comparable practice: MCUboot's Zephyr port feeds the watchdog during long boot loader operations (`CONFIG_BOOT_WATCHDOG_FEED`).

Key generation is part of device preparation (D11), so a normal boot has no long step.
Only a development or reference build with the TLS identity option generates a missing key and certificate in step 4, with its own deadline set from a measurement on the board for the key type; the status service then reports that the certificate was made at boot.
Interim (platform constraint or interim): Crux makes a missing key and certificate at the start of the TLS certificate module in every build without `CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY` (section 5.5), so the deadline of the step that starts the module covers key generation in those builds; the Product readiness stage (RDY4) makes a product build set the option.

### 4.2 Supervision periods (D4)

| Period | From | Until | What the supervisor feeds by |
|---|---|---|---|
| Before framework startup | Reset | The start function | Outside R1: boot ROM, boot loader and kernel initialisation; the watchdog policy from the boot loader to the application is coordinated with Crux's secure boot work (D7) |
| Not armed | The start function | Step 2 arms the hardware watchdog | Nothing; step 1 only reads and writes registers and retained RAM and touches no storage medium or network |
| Startup supervision | Step 2 | `start` returns, or step 12 decides not to call `start` | Each startup step within its deadline (section 4.1), and every active channel |
| Runtime supervision | The end of startup supervision | A reset | Every active channel has made progress and none has expired |
| Feeding stopped | A step passes its deadline, `stop` returns an error or passes its deadline, or a channel expires | The hardware watchdog resets the device | Nothing |

When step 2 cannot arm the watchdog, Crux System reports it as unavailable or faulted, the status service shows "not armed", and no period above applies; the application then starts only in a build that allows it (D14); in any build, the supervisor then ends a hang of the framework's own steps or channels with a software reset (section 4.3).

### 4.3 Runtime supervision

The pattern is Crux's documented one for supervising several activities (Crux at the pin, `docs/design/system-health-design.md`, section "Supervising several activities", current page [System contract](../../system-contract.md#supervising-several-activities); the System build at the pin refuses the option that the Crux section forbids).

| Rule | What the framework does | Label |
|---|---|---|
| One supervisor | One supervisor thread holds the single `crux_watchdog_t` token from `crux_watchdog_start()` and calls `crux_watchdog_feed()` only while every supervised activity has made progress | Established mechanism (Crux System contract) |
| Task watchdog without hardware | `task_wdt_init(NULL)`; one channel per supervised thread, with the lifecycle of section 4.4; each channel callback only records the expiry and the channel identifier; the supervisor stops feeding when it sees one | Established mechanism (Zephyr task watchdog; Crux pattern) |
| No hardware fallback | `CONFIG_TASK_WDT_HW_FALLBACK=n`; the Crux System build stops when it is set (`components/system/ports/zephyr/CMakeLists.txt:19-20`) | Platform constraint or interim |
| No callback-less channel | A channel without a callback resets through `sys_reboot(SYS_REBOOT_COLD)`, which latches a software reset cause and loses the watchdog evidence; every channel has a callback | Established mechanism |
| What is supervised | The framework's threads (supervisor inputs, storage worker, reboot thread of section 5.1) and each application thread that registers a channel (section 3.2) | D4 |
| Alarm only | A hang of time synchronisation or of SSH, SFTP included, does not reset the device, unless the product turns on the next row. These threads have no task watchdog channel. They report their progress, and the supervisor writes one warning when a service makes no progress for its limit and one information line when progress returns (`framework/src/service_alarm.c`). `device.health.time` or `device.health.ssh` is degraded meanwhile; the boot counter and safe mode do not change. The limits are starting values, not measured: for time synchronisation the query timeout plus 5.6 s, for SSH 60 s. One SSH connection that hangs is enough, and it keeps its connection until a restart. A call of the update agent prevents the alarm of SSH, because an update over SSH holds its connection for longer, but it does not end one: only progress of SSH does. Without the progress hook of Crux there is no alarm of SSH | The device's function comes before these services. A monitor that finds missing progress and only warns: standard (Linux `kernel/hung_task.c`, where `hung_task_panic` is 0 by default; the ESP-IDF task watchdog, where a panic is an option). The limits: project-specific workaround |
| Reset after a lasting alarm | `CONFIG_CRUX_FRAMEWORK_ALARM_RESET`, off by default, one setting for both services: when an alarm has lasted for `CONFIG_CRUX_FRAMEWORK_ALARM_RESET_DELAY_S`, the reboot thread carries out a planned reset (section 3.3), so the application stops first. The rules are below | The reaction: documented but optional (AUTOSAR Watchdog Manager R22-11, section 1.5, graded reactions up to a global reset; systemd `StartLimitAction=`, default `none`). The time and the rules below: project-specific workaround |
| Crux service threads | Each Crux service thread that the framework starts (security event drain, web session and web management workers, serial console, network settings worker) has a task watchdog channel, activated after the thread started and fed from Crux's progress hook (`crux_service_progress_register()`, [C8](framework-platform-gaps.md#c8-crux-service-threads-and-supervision)); when Crux refuses the hook, no channel is added and those threads are read indirectly as in the next row; the framework does not start Crux's reboot worker (section 5.1) | Documented but optional (Crux `<crux/service_priority_zephyr.h>`: one task watchdog channel per started thread) |
| File log thread | The thread of the [log files](../capabilities.md#log-files) has no task watchdog channel, so a volume that hangs under it does not reset the device: logging is not worth a restart. `log status` shows the age of its last progress. A volume that hangs still expires the channel of the storage worker, in an image with an application, or of another thread that waits for it | Project-specific workaround (no external source): the device's function comes before its log |
| Indirect health | Zephyr's threads (HTTP server, network RX and TX, deferred log processing), which no Crux hook covers, are not fed from inside; their health is read from link state, network buffer counters, log drop counters and a periodic local probe | Platform constraint or interim |
| Watchdog not armed | When the watchdog is not armed, the supervisor ends a deadline overrun, a `stop` that returns an error or a channel expiry by writing the retained record, calling `safe_state` when the application has been initialised, and requesting a software reset with `crux_system_reset()` (Crux `components/system/include/crux/system.h:90-97`); on `native_sim`, the simulated watchdog counts as an armed watchdog, and the supervisor stops feeding as on a board ([C11](framework-platform-gaps.md#c11-simulated-watchdog-on-native_sim)); a product build holds the application in that case (D14), so the software reset covers only the framework's own steps and channels; a build that allows operation without a hardware watchdog (development, bench and `native_sim` builds) also runs the application, and a hang of the supervisor itself is not detected, which is why a product build refuses that option | D14 |
| Policy | Degrade and report for a failure that is not a hang (SNTP rounds fail, a save fails, the link is down); reset for a hang (a channel expires, a deadline passes, `stop` returns an error, a fatal error), except for the services in the row "Alarm only"; the reactions are in section 4.8 | D4 |
| Retained record | Once it has latched the fault and stopped feeding, the supervisor writes the failing channel or step, the uptime and the reason into a retained RAM record with a checksum (Zephyr retention subsystem over `retained_mem`), best effort before the reset; the latch comes first, so a slow write or `safe_state` cannot delay the reset beyond T | Established mechanism (Zephyr retention); D4 for the order |
| Fatal path record | The fatal error handler writes a minimal record; the fatal path and code in interrupt context must not block, so the image builds the retention and retained memory drivers without their mutexes (`CONFIG_RETENTION_MUTEX_FORCE_DISABLE`, `CONFIG_RETAINED_MEM_MUTEX_FORCE_DISABLE`) and the framework masks interrupts around each update | Established mechanism (Zephyr retention) |
| Fatal error reset | After the record, the fatal error handler resets the device at once with Zephyr's `sys_reboot()`, in thread and in interrupt context, with or without an armed watchdog. `crux_system_reset()` cannot serve here, because it takes a lock and refuses interrupt context, and a halt would leave the device down when no watchdog is armed. `CONFIG_CRUX_FRAMEWORK_FATAL_RESET=n` keeps the halt for work with a debugger. Zephyr's default handler first flushes the log with `LOG_PANIC()`; this one does not, because that runs every log backend, with polled output, in a system that has just failed and holds the reset back. Queued lines are lost; the next boot logs the record | Established mechanism (Zephyr's default handler resets in the same way with `CONFIG_RESET_ON_FATAL_ERROR`, `kernel/fatal.c`) |
| Crash record | With `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP` (off by default) the framework is the backend of Zephyr's core dump, which Zephyr calls before the fatal error handler. It stores the registers, the fault status and the failed thread's structure and stack in retained RAM of its own, and then the handler resets. The dump covers one thread, so that it is short and holds little data. The rules are in section 5.1 | Documented but optional (Zephyr `DEBUG_COREDUMP_BACKEND_OTHER`); saving to RAM and handling after the reset is established practice (Linux ramoops) |
| Record use | The next boot reads the record once; placement and validity rules are in section 5.1 | D4 |
| Reporting | The status service shows the device state, the application state, each service's health, the reset cause, the boot counter, the last-fault record and the watchdog state; liveness from outside is ping, link state and a light status endpoint | D4 |

Rationale: a per-thread restart is a process-manager pattern that Zephyr threads do not support.
`k_thread_abort` leaves locks and sockets behind, Crux Access cannot reopen after an unusable store ([C9](framework-platform-gaps.md#c9-access-and-an-unusable-store)), and the watchdog has one activation per boot (C3), so a hang resets the device (D4).
Where the device can do its work without the service, the framework only raises an alarm and leaves the hung thread as it is.

Rules of the reset after a lasting alarm (`framework/src/alarm_reset.h`):

- **Time**: from the alarm on, and again from zero when progress returns. The range starts at 600 s, ten times the limit of SSH, so that a slow connection that goes on in the end does not restart a device that works.
- **No wait for the hung thread**: the reset neither stops nor joins it. Only a factory reset stops SSH, and that stop waits without a bound. The application's `stop` has its deadline, and the reboot thread has its task watchdog channel, so a step that hangs ends in a fault reset.
- **What holds it back**: a running update, by the rules for an operator's restart, so not one that itself hangs; an image on trial, because any reset ends the trial (section 6.1); an installed image that waits for its restart; an update state that cannot be read or an update agent that did not start, because the image can then be on trial (such a device never resets after an alarm while that lasts); a network settings save under way; a latched fault; startup; and an application that is stopped, or whose stop by an operator runs or waits, because the restart would start it again. A planned reset that did not happen leaves the application stopped too, and so holds this reset back until an operator starts it. A save of the web configuration, a file transfer and an account change do not hold it back; the reset cuts what is left of them after a wait of at most 15 s for the security events and the network settings. The framework logs each reason once and tries again every 10 s. Once the application has been stopped for the reset, only an update, a save or a fault still holds it back. The application is not asked: it gets `stop` with the reason planned reset. A product whose process does not allow a restart at any time leaves the option off.
- **Cause**: the retained record of a restart with the name `alarm time` or `alarm ssh`, which the next boot logs and `device.last_fault` shows. The format of the region does not change. The restart takes the next number in a row of the application restarts (section 5.1), so without a successful boot before it, it uses up one restart of their limit.
- **Boot counter and safe mode**: the reset sets the operator reset marker, so it does not count and never leads to safe mode, which would take the application away because of a service that the device can do without. A fault during the stop is recorded and counts.
- **No reset loop**: the boot counter cannot bound one, because each boot runs long enough to be a successful boot. So a boot that follows a fault reset or a restart that no operator asked for resets after an alarm only once it has run for 24 hours, and so does a boot that cannot tell: one with neither a valid region nor a cause that can show a software reset, or with a latched POR next to a valid region or to another cause of such a reset, because that POR may be older. A hang that comes back causes about one reset a day. A limit on how often a reaction may run is documented but optional (systemd `StartLimitIntervalSec=` and `StartLimitBurst=`); the 24 hours are a judgement, not a measurement.

### 4.4 Task watchdog channel lifecycle (established mechanism for the Zephyr calls; D1 for the rules)

A **channel requirement** is a name and a reload period that `init` registers through `ctx`; an **active channel** is a Zephyr task watchdog channel that `task_wdt_add()` returned.

| Step | Rule |
|---|---|
| Register (`init`) | The framework records the requirement and creates no Zephyr channel. A requirement with a reload period of zero, a name already registered, or one more than the free capacity is refused, and `init` sees the error. |
| Capacity | `CONFIG_TASK_WDT_CHANNELS` (Zephyr default 5, range 2 to 100) bounds the framework's own channels and the application's requirements together; the framework reserves its own channels, including one per started Crux service thread (C8), and the product raises the value when its application needs more. The framework keeps a fixed table and has no resource manager. |
| Activate (step 12, and each operator start) | The framework calls `task_wdt_add()` for every requirement immediately before it calls `start`. `task_wdt_add()` feeds the new channel at once, so timing starts at activation, and each application thread feeds its channel within the reload period from then on. |
| Partial activation | When `task_wdt_add()` fails for one requirement, the framework does not call `start`, calls `safe_state`, deletes the channels it activated in this step with `task_wdt_delete()`, releases the registrations, and the application enters fault. |
| Feed | An application thread feeds its own channel through the handle that its registration returned in `ctx`, because the Zephyr channel identifier may change at each activation; the supervisor feeds the hardware watchdog only while no channel has expired. |
| Release (operator stop, planned reset) | After `stop` succeeds, every application thread has ended (section 3.1), and the framework calls `safe_state` and deletes every active application channel. The requirements stay registered for a later operator start. |
| Release (application fault) | After `stop` succeeds for a reported fault, or after a failed activation or `start`, the framework calls `safe_state`, deletes every active application channel and releases the registrations, because a fault leaves only through a reset. |
| Re-activate (operator start) | The framework checks the start prerequisites, activates the registered requirements again and calls `start`; `init` does not run again in the same boot. |
| Expire | The channel callback records the channel identifier; the supervisor first latches the fault and stops feeding, then writes the retained record and calls `safe_state` when the application has been initialised, both best effort; in a build without an armed watchdog, it requests a software reset (section 4.3). |
| After an expiry | Zephyr's task watchdog re-arms its timer only on the next feed or add of a channel, so the callback can repeat; recording is idempotent, the framework does not depend on further callbacks, and it neither feeds, deletes nor reuses the expired channel before the reset. |

The framework's own channels follow the same rules, activated in the step that starts the supervised thread.

### 4.5 Application lifecycle and state (D1)

The states compare with the nRF Connect SDK CAF module states and the systemd unit states.

| State | Entered when | Leaves to |
|---|---|---|
| Absent | No descriptor (the base image) | — |
| Not initialised | A descriptor, before step 5 | Initialised when `init` succeeds; fault when it fails; held when the boot is in safe mode |
| Initialised | `init` succeeded | Running when `start` succeeds; fault when activation or `start` fails; held when step 12 decides not to call `start` |
| Held | The framework decided not to start the application: safe mode, a start prerequisite that is not healthy, or a watchdog that is not armed in a build that refuses it | Running on an operator start when the reason was a start prerequisite and every start prerequisite is healthy; otherwise only a reset |
| Running | `start` succeeded | Stopped when an operator stop's or a planned reset's `stop` succeeds; fault when the application reports a fault and its `stop` succeeds |
| Stopped | An operator stop, or a planned reset, after `stop` succeeded | Running on an operator start, outside safe mode, when every start prerequisite is healthy |
| Fault | `init`, activation or `start` failed, or the application reported a fault and `stop` succeeded (section 3.3) | Only a reset |

A hang (a channel expiry, or a `stop` that returns an error or passes its deadline) does not end in a reported fault state: the device resets (D4).

### 4.6 Device state (D4)

The states follow the common embedded usage of "degraded mode" and "recovery mode".

| State | Meaning |
|---|---|
| Starting | From the start function until startup supervision ends |
| Operational | A normal boot after startup supervision in which every required service is healthy, and the hardware watchdog is armed or its absence is allowed by the build; the device then provides its defined functions whatever the application state is, so an operator stop or an application fault leaves it operational and is reported as the application state |
| Degraded | A normal boot after startup supervision in which at least one required service is degraded or failed, or the watchdog is not armed in a build that refuses it; device management runs where its services allow |
| Recovery | A boot in safe mode (section 5.2), entered when the boot counter reaches N, or when a prepared device has no device identity or its presence is not established (section 5.5); it lasts until the next reset |

A service that is not required reports its own health, and its failure does not change the device state.
Three conditions build on the device state and stay separate:

- **Device operational**: the state above.
- **Successful boot**: the condition that clears the boot counter (section 5.2).
- **Healthy image**: the health verdict that leads to the confirmation of a test image (section 6.1).

### 4.7 Service health and required services

Each framework service has one health value: **healthy**, **degraded** (running with a reported failure), **failed** (start failed or stopped), or **absent** (left out at build time).

| Service | Healthy | Degraded | Failed |
|---|---|---|---|
| Network | Link up and an address assigned (static or a DHCP lease) | Link down, or no address, after the interface came up; with network settings, also when the saved address could not be used and the default one applies, when DHCP has no lease, or when the service that saves a change did not start. A second interface does not count | The interface did not come up; with network settings, also when no address could be applied |
| Storage | Volume mounted and roots bound | A write or save answers an error, or a size limit is reached (section 5.4) | Mount or bind failed |
| Access | Credential store usable | — | Store unusable (C9) or start failed |
| Configuration | Service started with its tables; an image without a save provider reports "not persistent" as a status item (section 5.4) | The last save failed | Start failed |
| Status | Service started | — | Start failed |
| Time | Wall time synchronised and younger than the stale age | Not yet synchronised, stale, or the thread makes no progress (section 4.3). The thread publishes this after each query, so a stale time shows up to one interval late | Synchronisation could not start |
| Web management | Listener accepts TLS connections | — | Start failed, or no device identity |
| Command line | Every configured transport started and no command module left out | Some configured transports started, or a command module was left out | No transport started |

SSH is not one of these services, so a product cannot require it. In an image with SSH the status shows it as `device.health.ssh`: healthy, degraded while it makes no progress (section 4.3), failed when it did not start, or absent before its start and after its stop.

Reachability of a remote peer is not part of any service's health, because it depends on the network outside the device; an application that needs it reports it as its own status item.

The product's required services are of two kinds:

- **Start prerequisites**: the framework checks them in step 11 and before every operator start, and holds the application while one of them is not healthy; by default there are none, and the product selects them explicitly (section 7.1).
  Degraded is not healthy: with the network as a start prerequisite, a damaged saved address holds the application until an operator replaces it and restarts, and with the command line as a start prerequisite (`CONFIG_CRUX_FRAMEWORK_PREREQUISITE_CLI`), one command module that is left out (section 3.2) holds the application.
- **Runtime dependencies**: the framework reports a change of their health through the status service and the read-only service health in `ctx`; the application decides its response, and the framework neither stops nor restarts the application because of it.

### 4.8 Faults and reactions (D4)

| Event | Framework reaction | `safe_state` | Afterwards |
|---|---|---|---|
| Operator stop | Calls `stop`, then `safe_state`, then deletes the application's channels | After `stop` succeeds | Application stopped; device state unchanged |
| `init`, activation or `start` fails | Calls `safe_state`, then deletes the activated channels and releases the registrations | Yes, with no application thread running (section 3.3) | Application fault; device state unchanged |
| Recoverable runtime application fault: the running application reports a fault through `ctx` | Calls `stop` with the reason application fault and its deadline; once every application thread has ended, calls `safe_state`, then deletes the channels and releases the registrations | After `stop` succeeds | Application fault; device state unchanged |
| A service fails without a hang | Degrade and report; a start prerequisite holds the application before a start; a runtime dependency is reported to the application | No | Device degraded when the service is required |
| A startup step, `init`, `start` or `stop` passes its deadline, `stop` returns an error, or a channel expires | Latches the fault and stops feeding, then writes the retained record, best effort; in a build without an armed watchdog, requests a software reset (section 4.3) | When the application has been initialised, from the supervisor, best effort, while application threads may still run (section 3.3) | Reset by the hardware watchdog, or the software reset; a fault reset for the boot counter |
| Fatal error (`k_sys_fatal_error_handler`) | Calls no application entry; writes a minimal retained record when the retained region is usable, unless this boot has written one, and resets at once (section 4.3); with the crash record, stores that first | No | A fault reset for the boot counter |
| The application asks for a restart (`crux_app_restart()`) | Writes the retained record, calls `safe_state`, logs the reason and requests a software reset, all on the calling thread; does not call `stop` | When the application has been initialised, while application threads may still run (section 3.3) | An application restart, which counts as a fault reset only above the limit (section 5.1); when the reset is refused, the call returns and the record is withdrawn |
| An alarm lasts, with `CONFIG_CRUX_FRAMEWORK_ALARM_RESET` (section 4.3) | A planned reset: calls `stop` with the reason planned reset, writes the retained record and requests a software reset | After `stop` succeeds, and again just before the reset | A restart that does not count for the boot counter |
| CPU lockup, or a handler that cannot run | Nothing runs; the unfed hardware watchdog resets the device | No | Reset cause as the SoC reports it; no record |
| N consecutive fault resets | Safe mode (section 5.2) | — | Device in recovery |
| A hang or fatal error in safe mode's own services | The same reset; safe mode cannot escape a fault in its own services | — | Safe mode repeats; the final recovery is the boot loader or the product's recovery path (section 5.2) |

Outputs keep a safe state during and across a reset only through the board's hardware design (section 3.3).

## 5. Recovery, storage and device preparation

### 5.1 Retained region and reset classification (D4)

- **Retained region**: the boot counter and the last-fault record share one retained region with a prefix and a checksum (Zephyr retention subsystem).
  By default it sits in on-chip RAM that neither the boot ROM nor Zephyr's startup initialises, named by the board overlay; external SDRAM is not assumed to retain data, because the boot ROM initialises the SDRAM controller again at every boot.
  On a core with a data cache the image needs `CONFIG_CACHE_MANAGEMENT` (the default on the i.MX RT10xx), so that Zephyr's retained RAM driver writes each update back to RAM before a reset; the build checks it.
- **Fault reset**: any one of these conditions makes a reset a fault reset, and Crux reports zero, one or several latched cause bits (`crux_reset_cause_t`):
  - the captured cause includes WATCHDOG, or a valid record names a deadline, a channel expiry or a fatal error;
  - without a valid operator reset marker, a SOFTWARE reset, or a reset whose captured cause includes CPU_LOCKUP.
- **Application restart**: `crux_app_restart()` writes a record with the reason `restart`, the caller's name, the uptime and the number of such restarts in a row.
  Up to `CONFIG_CRUX_FRAMEWORK_APP_RESTART_LIMIT` in a row they are no fault resets, unless WATCHDOG, or CPU_LOCKUP without SOFTWARE, is latched; each further one is a fault reset, unless the operator reset marker is set.
  So a deliberate restart does not lead to safe mode, and a device that restarts without end still reaches it.
  - *In a row*: every other fault reset starts the number again, also one that a watchdog or a lockup causes after the restart record, and so does everything that clears the boot counter (section 5.2).
  - *Bound*: with the limit L and the threshold N, restarts alone reach safe mode at restart L + N, and any mix of restarts and faults after at most N × (L + 1) resets, 33 at the defaults.
  - *A fault wins*: a fault between the record and the reset replaces the record, and a fault that this boot recorded before stays.
    A fault that still waits for the supervisor's next pass, a failed `stop`, a channel expiry or an overdue step, is recorded before the reset, also when it comes up while the reset writes out the waiting log lines.
  - *One at a time*: a second caller waits until the reset comes or the first call is refused, so two calls never run `safe_state` at the same time.
  - *Refused*: in an interrupt handler and before startup step 1 has read the region, the call changes nothing; when the reset itself is refused, the region goes back to the record before.
  - *Limit, last moment*: a kernel timer looks for such a fault every 10 ms until the reset, so one that comes up in the last 10 ms, or once the reset has locked the interrupts, still passes as the restart.
  - *Limit, calling context*: the call needs interrupts enabled, and a thread that is in it must not be aborted, because every later caller would then wait for ever.
  - *Limit, lockup*: a CPU lockup between the record and the reset cannot be told from the restart on an SoC that reports both from one bit, so it uses up one restart of the limit.
  - *Limit, early faults*: a fault before the region is ready leaves no record, so after an application restart the next boot takes it for that restart (section 5.2).
  - *Limit, other image*: an image without this rule, as after a rollback, reads the record as a damaged region. It loses the counter and the reason, and counts one fault reset.
  - *Limit, no retained region*: nothing is kept, so each restart counts as a first fault reset, and the counter never passes one.
  - *Limit, log files*: the call does not write the [log files](../capabilities.md#log-files) first, unlike a planned reset, because the caller can have only milliseconds left; the record keeps the reason, and the next boot logs it.
  - Practice label: a limit that also covers deliberate restarts is documented but optional (systemd `StartLimitBurst=`, which counts manual starts too); the number of restarts that do not count is a project-specific workaround, because U-Boot's boot count limit, the model of the boot counter, names no exception for a deliberate reboot.
- **CPU_LOCKUP with SOFTWARE**: treated as a SOFTWARE reset, because some SoCs report both from one status bit; on the RT1060-EVKB one SRC status bit serves lockup and SYSRESETREQ, and Zephyr's `drivers/hwinfo/hwinfo_mcux_src.c` reports it as both.
- **Not a fault reset**: the counter keeps its value for
  - a reset with a valid operator reset marker, unless WATCHDOG is latched or a valid record names a deadline, a channel expiry or a fatal error;
  - a PIN reset or a DEBUG reset that meets no fault reset condition.
- **Operator reset marker**: the framework writes it before its own operator resets (safe-mode exit and factory reset), before a reset that an operator requests through Crux Reboot, and before the reset after a lasting alarm (section 4.3).
  For Crux Reboot, the framework starts no Crux reboot worker; its own reboot thread calls `crux_reboot_work_once()`, which carries out an accepted request on the calling thread: the delay, the wait for events and saves, the second policy check, then the reset ([C14](framework-platform-gaps.md#c14-operator-reset-marker-and-crux-reboot)).
  The framework states its Crux Reboot policy as a callback, because Crux calls no callback with the always-allow policy.
  The callback writes the marker only when it allows the restart on the reboot thread during `crux_reboot_work_once()`, because that call is the last step before the reset; when it allows a request before that, on any thread, it writes no marker.
  When `crux_reboot_work_once()` returns, no reset happened, so the reboot thread clears a marker that the call left.
  The reboot thread feeds its channel before and after each call, and the channel's reload period is longer than the bound of one call: Crux Reboot's lock wait, delay and settle wait (1 s, 1 s and 15 s at their defaults), plus the time of its polls, the policy call and its event, with a margin. It adds the deadlines of the planned stop and the waits of a factory reset: the SSH stop in an image with SSH, up to 5 s for the end of a write in an image with the log files, and the end of saving (section 5.3). With the log files it also adds the wait before every planned reset, up to 500 ms, for the last lines, and with the crash records as files up to 5 s for the end of a write.
  Practice label: documented but optional (Crux `components/reboot/include/crux/reboot.h`: a composition with no worker thread calls `crux_reboot_work_once()` itself).
- **Power cycle**: a captured POR cause, or a region whose prefix or checksum is invalid, means that the region did not survive: the counter starts at zero and no record is reported, whatever other cause bits are latched.
  On the RT1062 a POR cause is expected never to be captured and a power-on to read as PIN, which the board check of section 5.6 shows, so detection of a power cycle there relies on the invalid-region rule.
- **Interrupted write**: the record and counter are written with their checksum last; a write that a reset interrupts fails the checksum on the next boot and counts as an empty region, while the captured reset cause still decides whether the reset was a fault reset.
- **Stale record**: each record carries a sequence number; the next boot reads it once, passes it to the status service and marks it consumed, so a later reset does not count or report it again.
- **First cause**: the first record of a fault in a boot stays; a fatal error that follows a latched hang, or a second fatal error, does not replace it, because the first fault explains the reset.
- **Fault before startup step 1**: a driver or an init function can fail before step 1 has read the region.
  The fatal error handler then loads the region once and counts the record that the last boot left, by the rules above, before it writes its own record; so each early fault counts once, and the first boot that reaches step 1 can enter safe mode.
  The handler knows the reset cause only once step 1 has captured it: a watchdog or power-on reset before an earlier fault is not seen by the handler, and a POR cause that is still latched at step 1 clears the count.
  When the handler's own read of the region faults, it leaves the region as it was, so the history stays for the next boot, but this fault leaves no record.
  The retention device starts at `POST_KERNEL` priority 41 instead of Zephyr's 86, so that it is ready before the Ethernet (60) and SD host (85) drivers.
  41 is the first value above the default of the retained memory drivers (40), which Zephyr requires (`subsys/retention/Kconfig`); an image with the RV3028 driver, which starts at 52, keeps 86.
  Practice label: project-specific workaround, because Zephyr has no boot counter; the priority is documented but optional.
- **Crash record**: a second area of retained RAM, the node label `crux_framework_crash`, for what does not fit the region: which code failed.
  - *Parts*: the cause with the registers, the fault status and the core dump. Each has a mark, a length and a CRC-32, and its mark is written last, so a reset or a second fault during the dump leaves the parts before it. Zephyr's retention subsystem is not used here, because it renews one checksum over the whole area at every write, and a half-written dump would look valid.
  - *Order in the fault*: first the record in the region, so that the fault counts; then the cause; only then the memory of the thread. The thread's name is read first of all, and only when the thread pointer is aligned and lies in known RAM: the chosen nodes `zephyr,sram` and `zephyr,dtcm` and the node label `crux_framework_crash_ram`.
  - *Window*: when a thread fails with its stack pointer outside its stack, Zephyr dumps the whole stack and misses the calls that failed. The backend then adds up to 12 KiB from the stack pointer on. This is a project-specific workaround within Zephyr's dump format.
  - *Which fault*: the first of a boot. The next boot logs the crash record only when the region reports a fatal error with the same sequence number, reason and uptime, so an old record is never shown for a new fault.
  - *Secrets*: the log shows the program counter, the link register and the fault status, but no general register. A factory reset overwrites the area.
  - *Files*: with `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE` the storage worker copies the record to the volume, about 10 s after the start, so that a fault right after each start leads to safe mode before it uses up the attempts below. A record is `crash-<n>.bin`, the bytes of the area, and `crash-<n>.txt`, written last: a record without its text is removed at the next start. The new record is on the medium, read back and compared before the RAM is erased or the oldest record goes.
  - *Limits of the files*: 5 records by default and two of one place in one image. The place is the reason, the program counter and the link register, and the thread without a program counter. The link register tells which function had a damaged stack canary; a failed assertion always has the one of `zassert_fail()`, so all assertions of an image are one place. A word in the area counts the starts that began to store the record; after two that did not finish, the next erases the dump and keeps the cause, so a record that makes the store fail cannot make a restart loop. A planned reset ends the store first and does not count.
  - *Who reads the files*: only a session with `access.manage`, over the read-only area `crash` and with `crash list`, because a dump can hold a password or a key. `crash clear` leaves a security event. Off by default; a product may turn it on. No board has shown yet that its RAM keeps the record.
  - Practice label of the files: project-specific workaround for the format and the rules; saving after the reset from RAM to a file is established practice (Linux ramoops).
  - *Zephyr settings*: the option turns off Zephyr's report of the fault on the console and its stack walk, which both run before the dump and read the failed thread, and the build refuses other values.
  - The page [Find the cause of a fatal error](../crash-dump.md) says how to use it and what it does not have.
- **Image identity**: the region stores an identifier of the image that wrote it; a boot whose image differs, after an update or after the boot loader reverted an image, clears the counter and reports the previous image's last record.

### 5.2 Boot counter and safe mode (D4)

- **Boot counter**: counts consecutive fault resets and saturates at its maximum instead of wrapping.
- **Safe mode entry**: after N consecutive fault resets (Kconfig, default 3) the next boot enters safe mode; a prepared device without its device identity, or whose identity's presence is not established, also boots in safe mode (section 5.5).
- **Safe-mode service set**: a recovery-oriented service set of network, storage, credential store, Access, configuration service (which web management needs), status, web management when the device identity exists, the serial command line, SSH and SFTP in an image with `CONFIG_CRUX_FRAMEWORK_SSH` (except when a required device identity is missing or not established), the file area in an image whose step `file area` starts it (section 4.1), the update agent in an image with `CONFIG_CRUX_FRAMEWORK_UPDATE`, and logging, plus the reset cause and last-fault record; no application, no time synchronisation and no other optional service.
- **Successful boot**: the device is operational and the application state is neither fault nor held, both without interruption for the stable period (Kconfig); the period starts when both conditions hold and starts again when either ends, so the counter does not clear while the application is in fault or held.
- **Counter reset**: a successful boot clears the counter, an authorised operator command clears it, or a different image boots; a fault reset after the counter cleared counts from one.
  The number of application restarts in a row (section 5.1) is cleared with it.
- **Safe-mode exit**: an authorised operator command clears the counter and resets into a normal boot; a different image also boots normally.
  An application restart does not leave safe mode.
- **Fault resets in safe mode**: safe mode cannot escape a hang or fatal error in its own services; the device resets, the counter stays saturated, and safe mode repeats.
  A test image that is not confirmed is reverted by the boot loader at that reset (section 6.1); for a confirmed image, the final recovery is the boot loader's or the product's recovery path, such as a new image through the programming interface, decided with Crux's secure boot work (D7).
- **Limit, faults before step 1**: safe mode is decided in step 1, so a fault before it at every start resets the device without end; only the boot loader or the programming interface recovers it.
  A fault before the retention device is ready also resets, but leaves no record, and the handler cannot count it.
  The next boot that reaches step 1 counts the software reset as one fault reset, however many such faults came before, or as none when an application restart within its limit came just before them; if a later early fault leaves a record, only that record counts.
  A hang before the watchdog is armed (step 2) is not detected.

Comparable mechanisms: U-Boot's boot count limit (`CONFIG_BOOTCOUNT_LIMIT`, `bootlimit`, `altbootcmd`) switches to an alternative boot command after a set number of failed boots, and Zephyr's retention subsystem offers a boot mode that survives a warm reset.

### 5.3 Storage or Access failure and factory reset (D15)

- **Storage or Access failure**: device management that needs accounts stays off; the device is degraded when storage or Access is a required service (section 4.7), or in recovery, and the serial log and the status service (where it runs) show the cause.
  Access cannot reopen in the same boot (C9), so a replaced medium takes effect after a reset; recovery is device preparation again, or a factory reset by a physical-presence input if the product defines one.
- **Factory reset** (SEC8): a command that needs a session with `access.manage` removes every entry, subdirectories and names that Crux File cannot read included, below the directories of the application data root, of the SFTP area (after it stops SSH), of the log files (after it stops the file log) and of the crash records (after it stops their store), and below the [directories that older images used](../capabilities.md#directories-on-the-volume) for the same data, in every image with Access and also when the image did not bind those roots, and fails before the erase when one of them does not empty; it removes the settings file, then erases the credentials (accounts) through Crux's credential store erase (at the pin), resets, and returns to first-account provisioning ([C9](framework-platform-gaps.md#c9-access-and-an-unusable-store)). The reset is refused, with nothing removed, when the application's stop returned an error, or the file log or the store of the crash records did not stop within 5 seconds; the device restarts and the operator repeats it. Before it removes anything, it overwrites the log lines and the crash record (section 5.1) in the RAM that a reset keeps. When that fails, it goes on, because a memory that fails for good must not block it, but it ends as failed and tells the operator to cut the power. After an error of the application's stop the framework calls stop no more before the restart. If it is refused again, use `application stop` until the device boots in safe mode, then repeat the factory reset there.
  Before anything is removed the framework ends saving for this boot: it withdraws every parameter from the configuration service and saves what was changed already, so that no console or HTTPS session and no worker writes a setting back. It waits at most 10 s in all for running saves, 5 s for one, and the writes come on top. When it fails, nothing is removed, but some or all of the unsaved changes may have been saved. A store that did not become ready at the start cannot save and does not refuse the reset (`framework/src/configuration_close.h`; project-specific, on Crux's configuration service).
  The erase comes last, because it reopens first-account setup and leaves the store unusable until the reset; a power cut before the erase leaves the accounts in place, and one during the erase can leave a valid slot whose accounts come back, so the operator repeats the reset until the erase returns `CRUX_CREDENTIAL_OK` (Crux `credential_store_zephyr.h` at the pin; which copy of the accounts survives: not read).
  Practice label: documented but optional (Crux `docs/management-in-a-product.md` at the pin, "Factory reset": the `access.manage` command, the settings file removed before `crux_credential_erase()`, and a repeat after an interrupted erase).
  It keeps the device identity, because only device preparation makes it and operators know the device by its certificate fingerprint (section 6.2): the framework calls Crux's account-only erase, `crux_credential_erase_accounts()`, which keeps the TLS key, the certificate and the SSH host key; Crux's full erase, `crux_credential_erase()`, removes them as well (Crux `credential_store_zephyr.h` at the pin, C9).
  The reboot thread itself asks Crux Reboot for the restart of a factory reset, between two calls of `crux_reboot_work_once()`, and marks the next planned reset only when Crux Reboot accepts the request (`framework/src/factory_reset.h`).
  The same thread carries out every restart, so the mark belongs to the next restart that runs, also when the request joined one that waited, and a refused request never has a mark.
  When that restart ends without a reset (Crux Reboot refuses it at the second check or fails it), the mark is withdrawn, so a later restart that a session without `access.manage` requests erases nothing.
  While a restart is being carried out the request is not taken: the command gives up after 3 s, the request is taken back, and the operator reads that this request erases nothing and that a factory reset accepted before it still runs. The security event carries the outcome of the request. A request typed during a restart that resets the device before the answer erases nothing and leaves no event.
  Practice label: project-specific, on Crux's documented rule that a composition can call `crux_reboot_work_once()` on a thread of its own.
  Removing a file frees its blocks on LittleFS and on an SD card without erasing them (assumption), so the erase method (file removal, block erase or discard, or erasure of an encryption key) is a product decision recorded at product readiness (RDY4).
  No unauthenticated serial command erases the device.
- **Factory reset by a physical input** (Experimental, `CONFIG_CRUX_FRAMEWORK_RESET_INPUT`, off by default): the way back for a device whose last administrator password is lost.
  The product gives the input and an indicator with `crux_framework_reset_input_set()`; the framework reads the input only while the device starts, before it mounts the volume and before any service or console runs.
  - **Rule.** The input is held for `CONFIG_CRUX_FRAMEWORK_RESET_INPUT_HOLD_S` and released within 5 s of the signal to release it. Anything else changes nothing. The release keeps an input that is stuck from erasing the device at every start; an input that is only read at power-on was rejected for that reason.
  - **Scope.** It removes what the command removes, in the same order and with the same code (`framework/src/reset_erase.h`), and keeps the device identity. It needs no stop of the application, of SSH or of the file log, because none of them runs yet.
  - **Unusable credential store.** An image that may make its own identity erases the whole store, identity included. With `CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY` the reset removes nothing and ends as failed, because the device could not work without its identity; recovery is device preparation (section 5.5).
  - **Volume not mounted.** Nothing is removed, and the reset ends as failed.
  - **Power cut.** The accounts go last, so a cut leaves the old accounts in place, and the operator repeats the reset.
  - **Limits.** Whoever reaches the input while the device starts can erase it, so its place is a product decision. The erase has the deadline of the storage step.

  Practice labels: a button held at power-on, with a signal for the moment to release it, is documented but optional (PLCnext "Resetting with reset type 2"; WAGO 750-8207 manual); an input read before any service, with the accounts erased after the settings, is documented but optional (Crux `docs/management-in-a-product.md`, "Factory reset"); the release within a time limit is project-specific.

### 5.4 Storage and configuration

| Item | Rule | Label |
|---|---|---|
| Reference board medium | The whole microSD card is one LittleFS volume over the card's block device (`FS_LITTLEFS_BLK_DEV`) | Reference configuration (D3) |
| Product medium | A product chooses its medium (for example eMMC or NOR flash) and its Crux File provider; the framework names neither | D3 |
| Credentials on removable media | Whether the credential store may sit on a removable card is a product security decision | Product decision |
| One mount, never format | The composition mounts the volume once with the keep policy and binds the roots; no service mounts on its own; the framework never formats, so a blank or foreign medium does not mount and its data stays untouched | D11 |
| Network address | The framework applies the saved address, or the default of `CONFIG_NET_CONFIG_MY_IPV4_ADDR`, once at each boot and before anything opens a connection, and never while the device runs; HTTPS management listens on that address only, and an unusable saved set never stops the start. When DHCP is saved, in an image that offers it, the start does not wait for a lease, the lease sets the address while the device runs, and HTTPS management listens on every address ([behaviour](../capabilities.md#network-address)). A second interface has an address of its own, no gateway and, unless the product allows it, no management ([behaviour](../capabilities.md#second-network-port)) | Documented but optional (Crux [network settings service](../../network-settings-service.md) and its Zephyr apply port) |
| Reset record | With the partition of section 5.7, nothing mounts or formats the volume before the check of the record, and nothing does when the check refuses it | Project-specific workaround |
| Configuration saving | Crux's Settings File provider for any power-cut-safe file system (`CRUX_CONFIGURATION_SETTINGS_FILE_ANY_FS`) on the LittleFS volume of Crux's LittleFS File provider (`CRUX_FILE_LITTLEFS_BLK_DEV`, at the pin, [C4](framework-platform-gaps.md#c4-configuration-saving-needs-a-power-cut-safe-file-system)) | Established mechanism |

The option `CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP` makes an image follow D11, with any file system: the framework contains no call that formats, and a volume that does not mount keeps every byte.
The Access start then ends at the medium: nobody can log in, web management and the file area stay off, and the log says "storage volume not mounted (error N), not formatted: restart first, prepare only if it stays", with the error of the file system.
A read error (-5) can be temporary, so restart the device before anything else; preparing it again deletes the data, so read the data out first if it is needed.
Zephyr's own mounts can format too, so with the option the build refuses a LittleFS entry without the property `no-format`, a second LittleFS entry on the partition of the volume, and `CONFIG_FS_FATFS_MOUNT_MKFS` with a FAT volume; it does not see a mount that C code sets up.
A mount of Reliance Edge never formats, and with the option its formatter (`CONFIG_CRUX_FS_RELIANCE_EDGE_FORMAT`) cannot be compiled outside `native_sim`.
The option is on by default with the File providers for [LittleFS on a whole disk](../../file-contract.md#littlefs-block-device-mapping), [LittleFS](../../file-contract.md#littlefs-on-a-flash-disk-partition) and [Reliance Edge](../../file-contract.md#reliance-edge-on-a-flash-disk-partition) on a partition of a flash disk, and off otherwise.

**Open for a release: service recovery.** A volume that stays damaged leaves the device without a login, a web server and an upload, and nothing in the image repairs it.
This is accepted for the present development stage only (owner, 23 December 2026).
A product release needs a service recovery procedure first: how service recognises a damaged volume, reads out what it can, and prepares the device again.

Known deviation from D11 (project-specific workaround; no external source), accepted until device preparation exists: without that option the Access start mounts with the policy that formats a volume that does not mount (`STORAGE_PORT_FORMAT_ON_FAILED_MOUNT`, `framework/compose/access_start.c`), so an image with `CONFIG_FILE_SYSTEM_MKFS` formats a volume whose mount fails, unless it is mounted already; for the other File providers, the keep policy becomes the default together with device preparation (section 5.5).

For each product medium, these rules hold:

- **File system full**: a save or a file write answers an error, the status service shows it, and the application data root has a size limit so that it cannot fill the credential store and settings.
  The framework owns the rule and the product sets the limit (`CONFIG_CRUX_FRAMEWORK_APP_ROOT_MAX_BYTES`); Crux File enforces it with its byte limit per root at the pin, `crux_file_zephyr_bind_root_limited()` ([C15](framework-platform-gaps.md#c15-size-limit-of-the-application-data-root)), and refuses growth beyond it with `CRUX_FILE_ERR_NO_SPACE`.
- **Power-cut integrity**: the settings file and the credential store survive a cut at any point, shown by a power-cut test on the medium.
- **Configuration compatibility after an update**: the parameter table carries a version; a new image gives new parameters their defaults, keeps stored values whose key and type match, and reports discarded values; a deliberate downgrade is a product decision.
  The framework owns these rules; the platform mechanism is Crux Configuration, whose record carries the parameter's type and schema version and whose load gives the default for a record that does not match (`DEFAULT_REJECTED`, Crux `docs/configuration-contract.md`), so a parameter whose schema version changes also takes its default, and the rules need no Crux change.
- **Configuration compatibility after a rollback**: when the boot loader reverts an image, the earlier image reads values that the reverted image may have saved with the same rules, keeps values whose key and type match, gives defaults where they do not, reports them, and leaves keys it does not know in place, because the Settings File backend's compression keeps the last line of every name, known or not (Zephyr v4.4.0 `subsys/settings/src/settings_file.c:224`, established mechanism; Crux's corrected copy not read); so a parameter keeps its type for as long as its key exists, and a changed type takes a new key.

LittleFS is copy-on-write: a rename replaces a file atomically, so a power cut leaves the old or the new file.
Its guarantee covers the file system, not the medium's own controller during a power cut, so a power-cut test on the board is the evidence for a medium.
A PC cannot mount the card without a LittleFS tool; files leave the device through device management.
FatFs stays a selectable Crux File provider for other products, and a build with commercially licensed Reliance Edge may select it behind the same Crux File and Configuration interfaces.

### 5.5 Device preparation (D11)

- A preparation image or a host tool (littlefs-python, littlefs-fuse) writes the volume and its layout, and the device makes and stores its TLS key and certificate (its device identity) during preparation.
- Until such an image or tool exists, an image with `CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP=n` and `CONFIG_FILE_SYSTEM_MKFS=y` makes the volume at its first start; with Reliance Edge it also needs `CONFIG_CRUX_FS_RELIANCE_EDGE_FORMAT=y`.
  It formats the volume whenever its first mount fails, also after a temporary read error, so it must not stay on a device that leaves the preparation.
  On a device with the reset record, this image needs the partition in its devicetree too: it then checks the record and writes "prepared" to both copies before it formats (section 5.7).
- A normal boot makes no key, except in a development or reference build with the TLS identity option (section 7.1).
- In any other build, a prepared volume without a device identity, or one whose identity's presence the boot cannot establish, puts the boot into safe mode, the status service and the serial log report the missing identity, and the recovery is device preparation again.
- These two rules need a Crux setting that makes the TLS certificate start refuse a missing key or certificate and write nothing to the credential store: `require_existing_identity` of `crux_tls_certificate_options_t`, which is at the pin and which the framework sets with the option `CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY` (off by default; a product build sets it in the Product readiness stage, RDY4): on `CRUX_TLS_CERTIFICATE_ERR_NO_IDENTITY` the framework enters safe mode for this boot, logs "device identity missing: safe mode for this boot", and the status item `device.certificate` reads `identity missing` ([C9](framework-platform-gaps.md#c9-access-and-an-unusable-store)).
  With the option, the boot also enters safe mode when the identity's presence is not established, and logs "device identity not established: safe mode for this boot": when step 4 ends before the identity check, such as on an unusable credential store, and when the TLS certificate start ends before it found both records or proved one missing, such as on a store read error (`CRUX_TLS_CERTIFICATE_ERR_STORE`) or a lock that could not be made (`CRUX_TLS_CERTIFICATE_ERR_NOT_READY`); in that second case the item `device.certificate` reads `refused`.
  Only `CRUX_TLS_CERTIFICATE_ERR_INVALID`, `ERR_MALFORMED` and `ERR_KEY_MISMATCH` count as a stored identity that Crux refused, because with the option Crux returns them only after it found both records; they turn only web management off.
  Every other result fails closed, `ERR_CRYPTO` and `ERR_TOO_LARGE` included, because Crux can also return them from a start that did not find both records (`framework/compose/management_start.c`, `refused_state()`; Crux `components/tls_certificate/src/tls_certificate.c`).
  When step 4 ends before the identity check, the framework emits no security event `device.safe_mode`, because step 4 may have ended before it started the security events, and the configuration and status services do not start (steps 6 and 7 need step 4); only the serial log reports the safe mode (`framework/src/framework.c`, `phase_storage_and_access()`).
- The framework starts the TLS certificate module in step 4, right after the credential store, so that a refusal sets safe mode before the application's `init` in step 5 (section 4.1); project-specific workaround (Crux `tls_certificate_start.h`: the start runs once the credential store has started and before any TLS listener).
- Crux at the pin: with `require_existing_identity` false, its default, `crux_tls_certificate_start()` makes a missing TLS key and a self-signed certificate, stores them and returns `CRUX_TLS_CERTIFICATE_GENERATED`, and no public Crux interface reads the credential store records before that call.
- Interim state (platform constraint or interim): in a build without `CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY`, the framework does not set `require_existing_identity`, so step 4 does not check the device identity, and Crux makes a missing key and certificate there, until the Product readiness stage (RDY4) makes a product build set the option.
  When the start returns `CRUX_TLS_CERTIFICATE_GENERATED` in a build without the TLS identity option, the status service and the serial log report that the certificate was made at boot, and the boot does not enter safe mode.
  The serial log reports it (`certificate sha256=... source=generated`), and the status item `device.certificate` reads `made at boot`; the item reads `stored`, `refused`, `identity missing` or `not started` in the other cases (`framework/compose/management_start.c`, Framework completion stage); criterion 42 checks `stored` after a factory reset.
  The next boot finds the stored key and certificate, and clients see a new certificate fingerprint (section 6.2).
  A stored certificate without its key ends in `CRUX_TLS_CERTIFICATE_ERR_KEY_MISMATCH` after Crux makes a new key, so no certificate is active and web management stays off until an operator installs or regenerates a certificate (Crux `components/tls_certificate/src/tls_certificate.c`); like a generated identity, it does not set safe mode (section 5.2).
  Practice label: project-specific workaround (Crux `components/tls_certificate/include/crux/tls_certificate_start.h`).

### 5.6 Board facts

Whether the reset cause reads WATCHDOG after a WDOG1 reset, whether the retained region survives that reset and a pin reset, whether a software reset reads CPU_LOCKUP together with SOFTWARE, with and without the marker, and whether a power cycle, which reads as PIN, leaves the region invalid are board facts of the RT1060-EVKB.
A board check early in the Reliability stage shows them, in a run that needs its own board authorisation (section 8.2).

One board has shown part of this, outside that check ([finding](../../evidence/framework/base-reset-buttons.md)):
a reset by the SW1 button and one by the SW7 power-on reset button both read PIN, and the region survived SW1 and not SW7.
It shows nothing about a WDOG1 reset, a software reset or a removal of the supply.

### 5.7 Reset record

A flash partition of its own, with the devicetree label `crux_framework_reset_record`, holds what the last factory reset or full erase of the device was, what started it and how it ended.
It lies outside the volume, because a reset removes the volume's files and a full erase removes the volume.
It holds no account, address, setting, file name or time.
A product that wants it reserves the partition; `CONFIG_CRUX_FRAMEWORK_RESET_RECORD` then follows from the devicetree and has no switch, because one image without the check could mount or format a volume that the record protects.

There are two copies, each with a sequence number and a CRC-32, in the first and the last erase page of the partition, which needs at least two pages of one size.
A change goes to the older copy first and is read back before the other copy is touched; after a failed write the other copy stays as it is, so one good copy always remains.
A record is **open** while a full erase is requested or has failed, and **closed** otherwise.
This version of the framework carries out no full erase: it writes closed records only, and refuses the volume when it finds an open one that another image wrote.

The check at each start decides from the two copies:

| Case | Copies | Decision |
|---|---|---|
| S1 | Both blank: all `0x00` or all `0xFF` | Normal start; both are written as "none" |
| S2 | One blank, one damaged | As S1: the first write was cut |
| S3 | Both closed and equal | Normal start |
| S4 | The newest is closed and is not "erase done"; the other is an older closed one, blank, damaged or unreadable | Normal start; the other copy is written again, and a failure of that write is only logged |
| S5 | The newest is closed and the other is open, or the newest is "erase done" and the other is not | The other copy is written first; until that works, no mount and no format |
| S6 | The newest is open | No mount, no format, the reset input is ignored |
| S7 | No valid copy and not S1 or S2, or two valid copies that differ and have no order | No mount, no format, the reset input is ignored |

In S6, in S7, and in S5 while the write fails, the volume stays unmounted: no login, no web management, no file area.
**S7, and an S5 whose copy can never be written again, last until service repairs the partition**, although the data on the volume can be intact.
A restart reads the partition again, because a read error can be temporary.
This price is accepted because the record cannot tell then whether a full erase was requested, and mounting the volume could bring back data that the operator was told is gone.

At the next start the serial log tells of an operation once, and when the services run, the security event `device.reset_reported` does.
The record is marked as reported once Crux has handed the event to the log.
A power cut before that repeats the report.
A failed log write, or a power cut before the log is written out, can lose the event; `device.reset` keeps the result.
The status item `device.reset` shows the last operation, such as `reset 3 by input done`.

Limits:

- Only the last operation is kept, and there is no option that turns the record off.
- The CRC finds damage, not forgery: a person who writes the partition can change the record.
- Other content in the partition reads as damage (S7), so a device in the field can take this feature only when the partition is blank.
- An image without the partition in its devicetree does not check it, and can still mount or format the volume.

Practice labels: two copies with a sequence number and a CRC-32 are documented but optional ([update agent contract](../../update-agent-contract.md#zephyr-providers), the stores on a flash area); the case table, the content of the record and the missing switch are project-specific.

## 6. Update and security items

### 6.1 Update (D7)

The partition layout, image format, signing and the confirmation call come from Crux's secure boot work; the framework defines none of them.
MCUboot reverts a test image that is not confirmed only when the device next resets (MCUboot test and revert); a test image that keeps running unconfirmed is not reverted.

- **Health verdict** (framework): a test image is healthy when, during its trial, all of these hold, not uptime alone:
  - the device is operational;
  - every start prerequisite is healthy and every device management service that the build includes has started, the file area and SSH included, because the next update arrives through them;
  - the application, when present, has been running for the stable period; an application that stopped, also for a moment, does not meet this condition until it has run again for the stable period;
  - the configuration loaded with a compatible version (section 5.4). The configuration service replaces a stored value of an incompatible schema with the default and reports nothing more, so an image uses the start of that service;
  - no fault is latched and no stop of the application is in progress.
- **No reset history condition**: the verdict looks at the current boot only, because MCUboot reverts an unconfirmed test image at its first reset, so a test image that resets for any reason is reverted before a verdict can confirm it.
- **Confirmation** (update component): when the verdict is healthy, the update component confirms the image through Crux's image state contract ([C10](framework-platform-gaps.md#c10-image-state)).
- **Trial deadline** (update component, on the framework's verdict): when the verdict is not healthy by the trial deadline (Kconfig, counted on the monotonic clock from the start of the boot), the update component requests a planned reset, and the boot loader reverts the image at that reset; the configuration rules after a rollback are in section 5.4.
  This planned reset carries no operator reset marker, so it counts as a fault reset, which has no effect because the reverted image clears the counter (section 5.1).
  A verdict that is healthy for the first time after the deadline is too late and confirms nothing.
  Before that reset the update component reads the whole previous image and checks its digest and signature, before the application stops.
  Without a confirmed previous image that verifies there is no such reset, because the boot loader could be left with nothing to boot; the check goes on and a later healthy verdict still confirms the image.
- **Operator confirmation**: an administrator can confirm the image with `update confirm` before the verdict, which ends the trial.
- **In an image**: `CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM` ([capabilities](../capabilities.md#health-check-of-a-new-image)); the update component is Crux's update agent with `framework/src/update_trial.c`.
- **Anti-rollback** (U1): the update component refuses to request a test boot of an image whose security counter is below the running image's. Anti-rollback is an application-side check only.
  The counter's storage comes from Crux's secure boot work ([C16](framework-platform-gaps.md#c16-security-counter)), and the release manifest carries the counter (`extensions.security_counter` in `docs/schemas/release-manifest.schema.json`).
- **Update transport** (D17): open, decided with Crux's secure boot work at product readiness.
- **State:** an image with `CONFIG_CRUX_FRAMEWORK_UPDATE` (Experimental, off by default) has the [update commands](../capabilities.md#update-commands), with which an operator installs an image, and by default the health verdict, the confirmation on it and the trial deadline.
  They are tested on the host and on `native_sim` with a model of the bootloader, not on a board and not with a real bootloader. The option does not decide D17.

The verdict needs no particular device management service: a build without web management is confirmed on the same conditions.

### 6.2 Security items

The [Access controls at the pin](framework-platform-gaps.md#access-controls-at-the-pin) hold the Crux facts that these rules rely on.

| Item | Rule | Kind | Label |
|---|---|---|---|
| First trusted enrolment of the self-signed certificate | Device preparation records the certificate fingerprint (on a label or in the preparation record), and the serial command line shows it, so the operator checks it at the first connection instead of trusting on first use (RFC 7435); a product may install a certificate from its own CA instead | Mandatory | D11 |
| Authentication on every interface (SEC4) | Every web route has an access class other than `@public`, except the login, its attempt result and static sign-in assets, and Crux Web enforces it before the handler runs; every serial command needs an Access login, except the login and first-account setup | Mandatory | Established mechanism (Crux web and console contracts) |
| Failed logins (SEC5) | Crux Access delays further logins per source and per name after the free attempts and records each failure and delay as a security event; the framework keeps Crux's values unless the product sets its own, and adds no account lockout | Mandatory | Established mechanism (Crux Access contract) |
| Production configuration (SEC6) | A product build refuses the development and test options of criterion 38 and has stack canaries and, where the SoC supports it, hardware stack protection | Mandatory | Established mechanism (Zephyr Kconfig) |
| TLS policy (SEC7) | At least TLS 1.2, and only ECDHE or TLS 1.3 suites with authenticated encryption; at the pin the Crux web listener asks for TLS 1.3 alone with `TLS_AES_128_GCM_SHA256`, and the reference configuration's device key is ECDSA P-256; a product states its key type | Mandatory | Established mechanism (Crux web contract) |
| Security event list (L1) | Login, logout and session expiry, account and role changes, configuration changes, changes of the file log's settings and the removal of the log files, the removal of the crash records, factory reset and how the last one ended, update request and confirmation, safe-mode entry and a step of the wall time; Crux emits the Access, configuration, credential and reboot events, and the framework declares its own identifiers for the rest | Mandatory | Established mechanism (Crux security event contract) |
| Audit persistence | With persistence on (section 7.1), the product chooses when events reach storage (for example at once for authentication failures and account changes, batched for others), weighing loss at a power cut against medium wear; persisted events have a size limit and rotate at it, both set by the product, so that they cannot fill the volume (section 5.4); persistence needs the Crux file store, which is at the pin (Experimental) and not yet adopted by the framework ([C17](framework-platform-gaps.md#c17-security-event-persistence)); timestamps come from unauthenticated SNTP ([threat model](framework-threat-model.md#4-threats), threat 10) | Product choice | Product decision (D16) |
| Log files | `CONFIG_CRUX_FRAMEWORK_LOG_FILE` keeps the image's log on the volume (Experimental). Only a role with `log.read` reads the files, and the framework gives it to a role with `access.manage` alone; only `access.manage` changes the settings or removes the files; a size limit bounds them, and a factory reset removes them. The same holds for the last lines that `CONFIG_CRUX_LOG_FILE_KEEP` keeps in RAM over a reset: they reach a reader only through the files. They are neither encrypted nor protected against a change, and they do not replace the security events. The product reviews what its own code logs | Mandatory when the image has log files | Project-specific workaround (no external source) |
| Network limits (A1) | Connections, backlog, sessions, request body and request deadline are build options with Crux's and Zephyr's defaults; a request rate limit needs a Crux change ([C18](framework-platform-gaps.md#c18-request-rate-limit)); device management runs in a lower priority band than the supervisor (section 7.4), so overload does not starve supervision | Mandatory | Established mechanism (Zephyr HTTP server; Crux Web and Access bounds) |
| Credential store at rest (SEC9) | The Crux store detects tampering and refuses a medium from another device, but it is not confidential against a person who holds the medium and the chip ID, and a blanked store reads empty and reopens first-account setup ([C19](framework-platform-gaps.md#c19-credential-store-at-rest)); the product records its protection, for example a hardware-bound key or physical protection, and a non-removable medium limits removal but gives no confidentiality | Mandatory product record | Product decision |
| Serial command line and debug port in production | The product chooses whether the console is composed in production, for provisioning only, or always, and records the lockdown of the debug port in its security documentation (H2); a product with no console in production records its trusted first-account path (device preparation or a physical-presence input) under RDY5; physical access to the ports is part of the trust model | Product choice | Product decision (D16) |
| Factory reset authority | Section 5.3 | Mandatory | D15 |
| Application control commands | The serial commands `application stop` and `application start` need the permission `system.reboot`; Product Ready needs a permission of their own for them | Mandatory | Project-specific workaround (no external source) |
| Commands of the application | They need `app.read` or `app.write` and run only in the states of section 3.2 | Mandatory when the product adds commands | Project-specific workaround (no external source) |
| HTTPS file transfer | Confined to the application data root, with limits on file size, total size, concurrent transfers and file names; it needs Crux's web adapter for the File service | Mandatory when the product offers file transfer | D10 |

### 6.3 Vulnerability handling and release evidence

The repository supplies the mechanisms and templates; publishing, commitments and sign-off are organisational duties (section 6.6).
The framework reuses a Crux mechanism for the SBOM, matching or signing where Crux provides one, and owns only its configuration and evidence for its images (D10).

- **SBOM** (V1): the release dry run builds the base image at the pin (`scripts/ci/checks.toml`), with the Mbed TLS modules, web management and Access, and the product integration job adds its own SBOM.
  At the pin, `west spdx` (Zephyr v4.5.0, `doc/develop/west/zephyr-cmds.rst`) needs `CONFIG_BUILD_OUTPUT_META` in the image and writes tag-value SPDX 2.3 by default, or 2.2, 3.0 or 3.1 with `--spdx-version`; the documents `app`, `zephyr`, `build` and `modules-deps` were read at Zephyr v4.4.2, and the `zspdx` line references below are at that release.
  A package gets a supplier only from a CPE external reference: the writer takes the supplier, the package name and the version from the fields of the CPE (`zspdx/writer.py:78-85`).
  Zephyr gets a CPE only from an exact `vX.Y.Z` tag (`zspdx/walker.py:292-306` and `390-411`), and a purl only from a `git@` or `http(s)://` URL.
  Without such a tag, a Zephyr package takes the Zephyr revision as its version and has no CPE (`zspdx/writer.py:110-113`; `zspdx/walker.py:413-414`).
  A module's source package takes the module's revision as its version and has a download location when the module has a URL.
  A module gets an identifier, on its `-deps` package, only when its `zephyr/module.yml` declares `security: external-references`, so such a package has a supplier only when a CPE is among those references.
  So the release step fills, from a table in this repository, the supplier of each package without a CPE, and adds the missing identifiers, before the completeness check of criterion 35.
  The SBOM is kept with the internal release record outside GitHub, and the release manifest ties it to the release by the hash of each SPDX file (`spdx_hashes`); the framework workflow (`framework.yml`) does not upload it.
- **Vulnerability matching** (V2): the tool is open, decided at implementation; a package without a CPE or purl is reported, not skipped; each match gets a triage record with a VEX status before a release, and the release check fails on a match with the status affected and no fix, or the status under investigation, while the nightly run only reports.
- **Disclosure policy** (V3): the policy states the scope, the private reporting channel, the target times for acknowledgement and fix, coordinated disclosure, advisory and CVE publication, and the supported versions; the target times are values that the repository's maintainers set.
  This repository gives no support period; a product supplies its own (H2, D19).
- **Release integrity** (V4): the signing and attestation tools are open, decided at implementation; the custody of the signing key is an organisational duty.
- **Threat model** (H1): the [threat model](framework-threat-model.md) is updated at the end of each delivery stage, and its section 6 says what a product adds.
- **Product security documentation** (H2): secure commissioning, the update procedure and the update default, decommissioning and data removal, the support period, and the lockdown of the console and the debug port.
- **Quality gates** (Q1): the coverage threshold is set by project policy; clang-tidy covers only the host-built sources of this repository, whose `scripts/framework/analyze_host.py` prints the sources that it does not analyse; the fuzz and secret-scan tools are open, decided at implementation.

| Deliverable | Requirement | Delivery stage |
|---|---|---|
| [Threat model](framework-threat-model.md) | H1, MIN1 | Foundation, updated in each stage |
| Disclosure policy text in `SECURITY.md` | V3 | Any |
| Security advisory template | V3 | Any |
| Security section of the release notes | V3 | Any |
| Product threat model template | H1 | Product readiness |
| Product security documentation template | H2 | Product readiness |

### 6.4 Practice basis

A practice label covers the purpose of the requirement; a tool or mechanism that a row names is the choice of these pages unless the source names it.

| Requirement | Practice | Source read for these pages | Source not read |
|---|---|---|---|
| SEC1 | Standard | CRA Annex I Part I (2)(b) and (2)(d) (unofficial text), as mapped in section 6.5 | IEC 62443-4-2 CR 1.5; ETSI EN 303 645 provision 5.1 |
| SEC2 | Standard | CRA Annex I Part I (2)(d) (unofficial text), as mapped in section 6.5 | IEC 62443-4-2 CR 4.2 |
| SEC3 | Project-specific workaround | This page's choice that the section 6.2 items are decided by criterion RDY5 (section 8.4); no external source | — |
| SEC4 | Standard | Secondary mapping of IEC 62443-4-2 CR 1.1 (CIP Security Requirements); CRA Annex I Part I (2)(d) (unofficial text); Crux `components/web/include/crux/web.h` | IEC 62443-4-2 text |
| SEC5 | Standard | CRA Annex I Part I (2)(d), protection from unauthorised access and its reporting (unofficial text); Crux `docs/access-contract.md` (delay and events) | IEC 62443-4-2 CR 1.11; ETSI EN 303 645 provision 5.1-5 |
| SEC6 | Documented but optional | Zephyr `kernel/Kconfig` (`STACK_CANARIES`), `arch/Kconfig` (`HW_STACK_PROTECTION`); CRA Annex I Part I (2)(k) (unofficial text) | — |
| SEC7 | Standard | RFC 9325, sections 3.1.1 (TLS 1.2 or later), 4.1 (forward secrecy) and 4.2 (AEAD suites recommended); CRA Annex I Part I (2)(e) (unofficial text); Crux `components/web/ports/zephyr/web_http_server.c` | RFC 8446 |
| SEC8 | Standard | CRA Annex I Part I (2)(b) and (2)(m) (unofficial text); littlefs design notes (copy-on-write) | — |
| SEC9 | Project-specific workaround | Crux `docs/credential-store.md` (limits) | — |
| U1 | Documented but optional | Crux at the pin, `docs/evidence/boot-update/stage1-pinned-source-findings.md` (B13); MCUboot design; CRA Annex I Part I (2)(c) (unofficial text) | — |
| L1 | Standard | CRA Annex I Part I (2)(l) (unofficial text); Crux `components/security_event/include/crux/security_event.h` | IEC 62443-4-2 CR 2.8 |
| A1 | Standard | CRA Annex I Part I (2)(h) (unofficial text); Crux `web.h` and `docs/access-contract.md` (bounds) | ETSI EN 303 645 provision 5.9 |
| MIN1 | Standard | CRA Annex I Part I (2)(g) and (2)(i) (unofficial text) | — |
| V1 | Standard | CRA Annex I Part II (1) (unofficial text); Zephyr v4.4.2 `scripts/west_commands/zspdx/`; Crux `docs/product-composition.md` (SBOM) | NTIA minimum elements |
| V1 supplier table | Project-specific workaround | Zephyr v4.4.2 `zspdx/writer.py` sets a supplier only from a CPE external reference | — |
| V2 | Standard | CRA Annex I Part I (2)(a) and Part II (1) and (2) (unofficial text) | NIST SP 800-218 RV.1; VEX status values |
| V3 | Standard | CRA Annex I Part II (4) to (6) (unofficial text); GitHub private vulnerability reporting, as `SECURITY.md` uses it | ISO/IEC 29147 |
| V4 | Documented but optional | GitHub documentation, artifact attestations (signed build provenance that the consumer verifies); CRA Annex I Part II (7) (unofficial text) | — |
| H1 | Standard | CRA Article 13(2) to (4) (unofficial text) | IEC 62443-4-1 SR-2; STRIDE |
| H2 | Standard | CRA Annex II (unofficial text) | — |
| Q1 | Documented but optional | Zephyr documentation, test coverage; LLVM libFuzzer documentation; GitHub documentation, secret scanning; CRA Annex I Part II (3) (unofficial text) | IEC 62443-4-1 SVV-3; NIST SP 800-218 |
| D17 | Documented but optional | MCUboot design | — |
| D18, D19 | Standard, with legal confirmation | CRA Article 13 (unofficial text) | CRA Article 24 |

### 6.5 CRA Annex I traceability

The framework is documented as a component that products integrate, and it is designed to the product-level requirements of Annex I so that a product can meet them (D18); whether the framework itself carries obligations needs legal confirmation.
The point texts are unofficial text of Regulation (EU) 2024/2847, not checked against the Official Journal.
Holder: Framework (requirements and criteria of these pages), Product (a product decision or record), Organisational (section 6.6), or GAP (no requirement).

| Point | Requirements (criteria) | Holder |
|---|---|---|
| Part I (1) risk-based design | H1 (37) | Framework; sign-off Organisational |
| Part I (2)(a) no known exploitable vulnerabilities | V1, V2 (35, 36) | Framework |
| Part I (2)(b) secure by default, reset to the original state | SEC1, SEC6, SEC7, SEC8 (28, 38, 39, 42) | Framework |
| Part I (2)(c) security updates, automatic by default with an opt-out | D7, U1 (25, RDY3, RDY7) | Framework; the update default and its reason Product |
| Part I (2)(d) protection from unauthorised access, reporting | SEC1, SEC2, SEC4, SEC5, L1 (28, 29, 34, 43, 44) | Framework |
| Part I (2)(e) confidentiality at rest and in transit | SEC7 (39); SEC9 (RDY5) | Framework; at rest Product |
| Part I (2)(f) integrity, reporting corruption | Retained record checksum (18), configuration type and schema check (section 5.4), U1, V4 (RDY7, RDY8); image signature from Crux's secure boot work (D7) | Framework, Crux |
| Part I (2)(g) data minimisation | MIN1 (46) | Framework |
| Part I (2)(h) availability, resilience to denial of service | R1 to R3, A1 (45) | Framework |
| Part I (2)(i) impact on other networks | MIN1 (46) | Framework |
| Part I (2)(j) limit attack surfaces | SEC6 (38), service removal (section 7.1), D16; debug port H2 (RDY9) | Framework, Product |
| Part I (2)(k) reduce the impact of an incident | SEC6 (38) | Framework; GAP: no memory partition between application and framework (section 7.4) |
| Part I (2)(l) record internal activity, with an opt-out | L1 (44) | Framework; opt-out of the file record Framework, of other outputs Product |
| Part I (2)(m) remove all data and settings | SEC8 (42, RDY4) | Framework; erase method Product |
| Part II (1) identify components, SBOM | V1 (35) | Framework; retention Organisational |
| Part II (2) remediate without delay, separate security updates | V2, V3 (36, 40) | Framework; separate security releases Organisational |
| Part II (3) regular security tests and reviews | Q1 (41), criteria 34 and 38 to 45, independent review (CONTRIBUTING) | Framework |
| Part II (4) disclose fixed vulnerabilities | V3 (40) | Framework (template); publishing Organisational |
| Part II (5) coordinated vulnerability disclosure policy | V3 (40) | Framework (text); commitment Organisational |
| Part II (6) contact for reporting | V3 (40) | Framework (text); Organisational |
| Part II (7) secure distribution of updates | D7, U1, V4 (RDY3, RDY7, RDY8) | Framework, Crux |
| Part II (8) security updates without delay and free of charge | — | Organisational |

### 6.6 Organisational duties

These duties belong to the manufacturer, the organisation that places the end product on the market; this repository lists them and implements none.
The article texts are unofficial text of the same regulation, not checked against the Official Journal.

| Duty | Source | Duty holder | Input from this repository |
|---|---|---|---|
| Report actively exploited vulnerabilities and severe incidents (early warning, notification, final report) | Article 14; applies from 11 September 2026 (Commission CRA page) | Incident response function | Advisory template (V3), SBOM (V1) |
| Sign off the risk assessment and keep it in the technical documentation | Article 13(2) to (4) | Product security | Threat model (H1) |
| Due diligence on integrated components, and reporting their vulnerabilities to their maintainers | Article 13(5) and (6) | Product security | SBOM and matching (V1, V2) |
| Set the support period and keep each security update available | Article 13(8) and (9) | Product management | Support-period field (H2, D19) |
| Technical documentation, conformity assessment, EU declaration of conformity, CE marking and their retention | Article 13(12) to (14) | Compliance | SBOM, threat model, test evidence |
| Identification, contact, single point of contact and user information | Article 13(15) to (18); Annex II | Product management | Product security documentation template (H2) |
| Disseminate security updates without delay and free of charge, separate from functionality updates where feasible | Annex I Part II (2) and (8) | Product management | Security section of the release notes (V3) |
| Product class | Annexes III and IV (not read) | Legal and compliance | — |
| The CRA role of this repository | D18 | Legal | Section 6.5 |
| Custody of the release signing key | V4 | Release management | Signed manifest (V4) |

## 7. Build options, boards, source zones, priority bands and the application template

### 7.1 Build options

The product sets each option with Kconfig, and each value is a product decision; the symbols are in `framework/Kconfig`, and their names stay open until the first tag.
The last column names the decision or constraint that defines the option.

| Option | Values | Default | Rule | Defined by |
|---|---|---|---|---|
| Command line transport | serial, SSH, both | serial | SSH needs wolfSSH, under a commercial or GPL-3.0-or-later licence: on Crux's Wolf TLS profile without web management or, Experimental, beside Mbed TLS with web management ([ADR-0034](../../decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)): `CONFIG_CRUX_FRAMEWORK_SSH`, on by default when Crux's `CONFIG_CRUX_SSH` is on | D6, [C7](framework-platform-gaps.md#c7-ssh-and-tls-profiles) |
| HTTPS TLS profile | Crux Mbed profile, Crux Wolf profile | Mbed | One profile per image; the Wolf value needs Crux Access on the Wolf profile | C7 |
| Console and logging UART | separate, shared | separate | Shared only with Crux's shared console mode (at the pin; the framework has no option for it yet, so the build refuses the shared value, criterion 27) | D5, [C6](framework-platform-gaps.md#c6-console-and-logging-uart) |
| Start prerequisites | Any of network, storage, Access, configuration, time, web management, command line | none | Checked before every application start (section 4.7); the product selects them explicitly; a start prerequisite on a service that the build leaves out fails the build; the reference configuration selects network, storage, Access and configuration | D4 |
| Runtime dependencies | The same set | the start prerequisites | Reported while the application runs; the application responds (section 4.7) | D4 |
| Start without a watchdog | allowed, refused | refused | Allowed only by an explicit option in development, bench and `native_sim` builds, in which a hang ends in a software reset (section 4.3); a product build refuses it | D14 |
| Safe-mode threshold N | 1 to a small maximum | 3 | Section 5.2 | D4 |
| Application restarts that do not count | 0 to 200 in a row (`CONFIG_CRUX_FRAMEWORK_APP_RESTART_LIMIT`); no value for unlimited | 10 | Section 5.1; with 0 every one counts as a fault reset. The default is a judgement, not a measurement | D4 |
| Reset after a lasting alarm | off, on (`CONFIG_CRUX_FRAMEWORK_ALARM_RESET`); seconds, 600 to 86400 (`CONFIG_CRUX_FRAMEWORK_ALARM_RESET_DELAY_S`) | off; 3600, not measured | Section 4.3; needs the restart through Crux Reboot (`CONFIG_CRUX_FRAMEWORK_REBOOT`) | D4 |
| Stable period | seconds, 1 to 86400 (`CONFIG_CRUX_FRAMEWORK_STABLE_PERIOD_S`) | 300 | Clears the boot counter (section 5.2) | D4 |
| Startup step deadlines | milliseconds per step, including `init`, `start` and `stop` | from board measurement | Section 4.1 | Reference configuration |
| Image trial deadline | seconds, 60 to 172800 (`CONFIG_CRUX_FRAMEWORK_UPDATE_TRIAL_DEADLINE_S`) | 900, not measured | Section 6.1; the build refuses one that is not longer than the stable period | D7 |
| TLS identity at boot | off, on | off | On only in development and reference builds; a product build refuses it (section 5.5) | D11 |
| Leave out a device management service | per service | all built | Least functionality | IEC 62443-4-2 CR 7.7 (not read), as direction |
| Network settings | on, off | on with the symbols that it needs | `CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS`; it needs `CONFIG_CRUX_NETWORK_SETTINGS`, a Settings File selection and a static default address, and the build refuses a listener bound to another address (section 5.4). `CONFIG_CRUX_NETWORK_SETTINGS_DHCP`, off by default, adds DHCP as a choice, and the build refuses it with the network as a start prerequisite. `CONFIG_CRUX_NETWORK_SETTINGS_SECOND`, off by default, adds a second interface | IEC 62443-4-2 CR 7.7 (not read), as direction |
| Leave out the framework's commands | on, off | on | `CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI`; off leaves out `status`, the application, restart, recovery, factory reset and [log file](../capabilities.md#log-files) commands, and the services behind them still run | IEC 62443-4-2 CR 7.7 (not read), as direction |
| Command that causes a fatal error | off, on | off | `CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND`, for a development image only: it needs `CONFIG_CRUX_DEVELOPMENT_IMAGE`, which a product build does not have. Serial command line only | Project-specific |
| Application commands over SSH | allowed, refused | refused | `CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH`, only with the command line over SSH (section 3.2) | [C23](framework-platform-gaps.md#c23-module-commands-on-the-command-line) |
| File area | on, off | off; always on with SFTP or the update commands | `CONFIG_CRUX_FRAMEWORK_FILE_AREA` ([file area](../capabilities.md#file-area)) | — |
| Keep a volume that does not mount | on, off | on with a File provider on LittleFS over a whole disk or a partition of a flash disk, or on Reliance Edge; off otherwise | `CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP` (section 5.4) | D11 |
| Reset record | on with the partition, else off | from the devicetree | `CONFIG_CRUX_FRAMEWORK_RESET_RECORD` (section 5.7) | D15 |
| Factory reset by a physical input (Experimental) | on, off; hold time 5 to 30 s | off; 10 s, not measured | `CONFIG_CRUX_FRAMEWORK_RESET_INPUT` and `CONFIG_CRUX_FRAMEWORK_RESET_INPUT_HOLD_S`; the build needs the reset record, a volume that is kept and health supervision (section 5.3) | D15 |
| Update commands (Experimental) | on, off | off | `CONFIG_CRUX_FRAMEWORK_UPDATE` ([update commands](../capabilities.md#update-commands)); a restart may cut an update that reports no progress for `CONFIG_CRUX_FRAMEWORK_UPDATE_STALL_S`, 10 to 3600 s, default 60 | [C10](framework-platform-gaps.md#c10-image-state) |
| Most command modules | 1 to 64 | 16 | `CONFIG_CRUX_FRAMEWORK_CLI_MODULES_MAX`; the framework's own module counts | C23 |
| Log files (Experimental) | on, off | on with a volume that is kept, settings in storage and deferred logging; off otherwise | `CONFIG_CRUX_LOG_FILE` builds the file log and `CONFIG_CRUX_FRAMEWORK_LOG_FILE` lets the framework run it ([log files](../capabilities.md#log-files)); an administrator can turn it off at runtime. The start leaves it off when the volume is smaller than all limits and `CONFIG_CRUX_FRAMEWORK_STORAGE_RESERVE_BYTES` together | — |
| Crash records as files (Experimental) | on, off | off | `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE`, only with the crash record (section 5.1); `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_FILES`, 1 to 20 records, default 5 ([crash records](../crash-dump.md#store-the-record-as-files)) | — |
| Security event persistence | on, off | on | Off keeps the events in the RAM ring and the log (section 6.2) | L1, D16 |
| Network limits | connections, backlog, sessions, request body, request deadline, request rate | Crux and Zephyr defaults | Overload degrades device management only; the rate limit needs [C18](framework-platform-gaps.md#c18-request-rate-limit) | A1 |

### 7.2 Boards and variants

| Rule | Mechanism | Label |
|---|---|---|
| Per-board values live in board files | `tests/framework/fixture/image/boards/<board>.conf`, merged with `prj.conf` when `CONF_FILE` is unset, and `tests/framework/fixture/image/boards/<board>.overlay`, in the base image and in each product | Established mechanism (Zephyr application development) |
| Variants are fragments | `EXTRA_CONF_FILE`, `EXTRA_DTC_OVERLAY_FILE`, `FILE_SUFFIX` with fallback | Established mechanism |
| Roles by devicetree | Aliases `crux-serial0` (console) and `crux-watchdog0` (watchdog), `chosen` `zephyr,log-uart` (logging), node label `crux_framework_storage` (storage) | Established mechanism |
| No board name in sources | Nothing in the framework module, the base image's sources or the application interface names a board or SoC (requirement PORT1) | D9 |
| Snippets only for cross-cutting settings | Debug and the RAM disk CI form; never per-board values | Established mechanism (Zephyr snippets) |
| Generic Kconfig values | The base image's fragment sets the RT1060 RAM disk provider `CRUX_FILE_FATFS_RT1060_RAM_DISK` (`tests/framework/fixture/image/conf/base.conf` on `main`), an old name that Crux at the pin keeps beside its generic RAM disk provider `CRUX_FILE_FATFS_RAM_DISK` (Crux `zephyr/Kconfig:590-646`); it changes to the generic symbol, or to a board file value, when the board files are split by role | Platform constraint or interim |
| Board as a build input | `scripts/framework/build-board.sh` builds the RT1060-EVKB only; the board target becomes an input, and builds go to `build/<board folder>/<configuration>` (requirement PORT1) | D9 |

Adding a board takes, in this order: the board's `.conf` and `.overlay`, the aliases and `chosen` nodes, the partition layout from the secure boot work, a CI row, and the smallest build configuration as its first passing build.
A second board is outside the current scope (D9), and the SoC gates of [C12](framework-platform-gaps.md#c12-soc-gates) apply.

All RAM of the reference board configuration (`mimxrt1060_evk@B/mimxrt1062/qspi`) is the 32 MB SDRAM; the on-chip regions are unused, except the retained region (section 5.1), which the board overlay places in on-chip RAM.
The per-configuration sizes are in the roadmap, [Static size per configuration](../roadmap.md#static-size-per-configuration).
The 25 percent free margin of `tests/framework/fixture/image/budgets/limits.json` is a budget of the reference board; a product sets its own budget for its board.

| Variant | Why | Mechanism |
|---|---|---|
| Base image | The framework with no application | The base image's `prj.conf` plus one fragment, with the board files |
| RAM disk form | CI runners and benches without a medium; never saves configuration | One snippet |
| Debug form | Stack and thread analysis | `FILE_SUFFIX=debug` or one snippet |
| Per board | Different nodes and drivers | The board's own `.conf` and `.overlay` only |

The fixture application is a test, not an image or variant: it has no board build and no `Budget` row; a product starts from the application template of section 7.5.

### 7.3 Source zones and OS neutrality

This section serves requirements PORT1 and PORT2.
The split follows the ports-and-adapters pattern (A. Cockburn, "Hexagonal architecture"): the portable core defines its ports, and the adapter and composition zones implement them for Zephyr.
`scripts/framework/check_boundary.py` on `main` checks only the trees in its `RULES` (`tests/framework/fixture/image/src`, `framework/include`, `framework/test/include`, `framework/src`, `framework/compose`, `framework/ports/zephyr`, `tests/framework/fixture`, `templates/product/app`); `check()` scans those trees, and `uncovered_sources()` fails a source under `MODULE_TREES` that no rule covers.
A framework source outside the checked trees would escape the check, so every source of the module, the base image, the fixture application and the template application must lie in a checked tree.

| Tree | Holds | May include |
|---|---|---|
| `framework/include/` | The application interface header that a product includes | ISO C and public `<crux/NAME.h>` headers |
| `framework/src` (portable core) | States, supervision policy, boot counter, safe mode, retained record format, startup step table, time synchronisation and management policy, and the port headers | The rules of `framework/src` on `main`: no Zephyr header, no Sockets profile, no header of a zone or of `tests/framework/fixture/image/src` |
| `framework/compose` (composition zone) | Storage mount, management start, command line start | The rules of `framework/compose` on `main`: `COMPOSITION_ZEPHYR_HEADERS` and `COMPOSITION_CRUX_HEADERS`, including `<crux/cli_zephyr.h>`, and the port headers of `framework/src` |
| `framework/ports/zephyr` (adapter zone) | Supervisor thread, task watchdog, retained record access, fatal error handler, SNTP adapter | The rules of `framework/ports/zephyr` on `main`: `zephyr/kernel.h`, `zephyr/net/sntp.h` and the supervision headers of `FRAMEWORK_OS_ZEPHYR_HEADERS`, and the port headers of `framework/src` |
| `tests/framework/fixture/image/` (base image) | `main()` | ISO C and the header of `framework/include/` (the target; on `main`, the `tests/framework/fixture/image/src` rule also allows public `<crux/NAME.h>` headers, which the clock check of `minimal` uses) |
| `tests/` fixture application | The contract test application (section 8.1) | ISO C, the header of `framework/include/`, public `<crux/NAME.h>` headers and the Zephyr headers that its threads need |
| Template application `templates/product/app` (section 7.5) | `main()` and the template's tests | ISO C, public `<crux/NAME.h>` headers except the frozen ones, and the header of `framework/include/`; no Zephyr header and no composition interface, for every source of the folder |

- On `main`, the trees `tests/framework/fixture/image/src`, `framework/include`, `framework/test/include`, `framework/src`, `framework/compose` and `framework/ports/zephyr` each have one rule in `RULES`, as have the fixture application's tree `tests/framework/fixture` and the template application's tree `templates/product/app` (ADR-0032 M2); the rest of `tests/` has none. A source file of the module that no rule covers fails the check.
- Each new header is a separate reviewed boundary change under CONTRIBUTING.md "The framework", with its reason in [composition-zone.md](../composition-zone.md) and a case in `tests/framework/tooling/test_boundary.py`.
  The two composition interfaces of the Framework completion stage, `<crux/service_priority_zephyr.h>` and `<crux/credential_store_zephyr.h>`, are in the allow-list.
- The LittleFS volume on a whole disk needs no further header in the composition zone: the devicetree entry `crux,fstab,littlefs-disk` defines its mount object in `zephyr/fs/littlefs_disk`, and the zone mounts it as it mounts every other entry.
- On `main`, the adapter zone `framework/ports/zephyr` also allows `zephyr/task_wdt/task_wdt.h`, `zephyr/retention/retention.h` for the retained region, `zephyr/fatal.h`, `zephyr/sys/reboot.h` for the reset in the fatal error handler, `zephyr/device.h` and `zephyr/devicetree.h`, which find the retained memory, and `zephyr/debug/coredump.h` and `zephyr/drivers/retained_mem.h` for the crash record ([composition-zone.md](../composition-zone.md#the-supervision-headers-of-frameworkportszephyr)).

The portable core runs in host tests with fake ports, and the Zephyr adapter and composition zones are the only OS-specific code.
The portable core, the separated OS-specific zones and the host tests hold in every delivery stage, and the framework adds no abstraction for Linux before it has a Linux function to serve.
Linux functions (PORT3, Linux functions stage) need Linux providers for the Crux components that have Zephyr providers only ([C13](framework-platform-gaps.md#c13-linux-providers)), which Crux designs when its first Linux product is defined (Crux ADR-0003 R5).

### 7.4 Priority bands (reference configuration)

Zephyr priorities, where a lower number is a higher priority; a product tunes the values for its deadlines, jitter, network load and priority inversion.

| Band | Priority | Threads |
|---|---|---|
| Application | 3 to 6 | Threads the application creates |
| Supervisor | 7 | The health supervisor |
| Startup | 8 | The thread that runs the start function |
| Framework services | 9 to 10 | Time synchronisation, storage worker, status updates |
| Device management | 11 to 13 | Crux web session and management workers, the console, the network settings worker, the security event drain, the framework's reboot thread (section 5.1) |
| Zephyr threads | as Zephyr sets them | Network receive and HTTP server (13 and 14 with [the receive limit](../../networking-contract.md#receive-limit)), deferred log processing (14) |

- Crux's service workers default to priority 6 at the pin (`zephyr/Kconfig:77-141`: security event drain, reboot worker, network settings worker, web session worker, web management worker and console), inside the application band, so an image with the framework sets the Kconfig priority of each worker that the framework starts into the device management band, by default for the network settings worker and in the configuration of the image for the others; it starts no Crux reboot worker (section 5.1).
- The supervisor sits below the application band, so an application thread that holds the CPU starves the supervisor and ends in a reset.
- The supervisor sits above the startup thread and device management, so a long step or key generation there cannot starve it.
- Zephyr mutexes apply priority inheritance and semaphores do not, so a shared resource between bands uses a mutex.
- Verification checks the bands against the priorities of Zephyr's network threads and measures jitter under network and TLS load on the board (section 8.1).
- The framework gives the application no Zephyr userspace or MPU partition.

### 7.5 Application template (D20)

The application template is a folder of this repository that a product team copies once to start a product repository.
The framework stays part of the Zephyr module `crux`, which the copy imports with west at a pinned revision, so framework fixes reach a product when it moves its pin.
The template is delivered in the Framework completion stage, because it needs the application interface of the Application integration stage.
Its builds are CI checks, not images that this repository releases.

| Rule | Content | Practice label or decision, and source read |
|---|---|---|
| Contents | `main()`, which passes a descriptor to the start function; `prj.conf` with the framework's Kconfig symbol; board files for `native_sim` and the reference board; a `west.yml` that imports Crux, which holds the framework, at a pinned revision; and tests as a starting point for the product's own tests | Standard: Zephyr "Application Development" recommends starting from the `example-application` workspace application, which has the same parts |
| No framework logic | The template holds no framework source and reaches the framework only through the header of `framework/include/`, the start function (section 3), the Kconfig symbol and the build options (section 7.1) | Decision (D20); no external source read |
| Crux, with the framework, at a pinned revision | The copy's `west.yml` names Crux, which holds the framework, at a full commit or a tag, as in the [overview](framework.md#how-a-product-joins) | Standard: west "Workspaces", topology T2, in which the application's manifest names everything that it builds with; the tagged versions of `example-application` pin the matching Zephyr tag in its `west.yml` |
| Built from the same commit | A manifest cannot name the commit that holds it, so CI copies the folder into a new workspace and writes the commit under test as the framework revision, as `tests/framework/product_integration/run.sh` does for its fixture product | Project-specific workaround: the comment of Crux's `templates/product/west.yml` at the pin says that a template cannot name the Crux commit that holds it, so it follows `main`, and its README tells a copy to pin a SHA once |
| What a copy does not receive | A copy has no Git link to this repository, so later changes to the template folder never reach it; only the framework reaches it, as part of Crux, when the product moves its Crux pin | Decision (D20); GitHub template repositories behave the same way: a repository made from one starts with one commit and an unrelated history, with no pull request or merge between them (GitHub "Creating a repository from a template") |
| Version compatibility | A copy starts at the framework revision that it was copied from, at which the template and the framework come from one commit, and records it as `template-revision` (`templates/product/README.md`); afterwards the copy depends on the framework only through the items of the "No framework logic" row, whose changes follow the stability tiers of section 3.4 | Decision (D20); no external source read |
| Shape | The application template is a T2 manifest repository whose template application `app/` has per-board `app/boards/<board>.conf` and `.overlay`; it is copied once and then pinned, and `app/` passes the descriptor to the framework (`templates/product/README.md`). The framework base image `tests/framework/fixture/image/` is a test fixture; its convergence into the template application is open (ADR-0032 follow-up 3) | Decision (D20); `templates/product/README.md`; ADR-0032 follow-up 3 |

Open points, decided at implementation unless stated:

- The stability tiers of section 3.4, on which the version compatibility rule relies.
- Whether the reference-board build of the template gets a `Budget` row.
- Whether the template replaces the fixture product of `tests/framework/product_integration` or both stay.
- Whether the template's `prj.conf` is a product build configuration under criteria 19 and 38 or a development one.
- How a framework change that needs a change in existing copies is announced to products.

### 7.6 Versioning (D21)

This section tells the release owner and product teams which version a product names and how a version is tagged.
Each rule is labelled with its basis.

- The framework uses Semantic Versioning 2.0.0 and starts at 0.y.z, where anything may change at any time. *Standard*: semver.org, rule 4.
- The public interface is declared: the public headers, the Kconfig symbols and what the application template relies on. *Standard* for the requirement (semver.org, rule 1); Decision (D21) for the list.
- An image takes its version from the application's Zephyr `VERSION` file. The file belongs to the application and is separate from the framework version. *Documented but optional* for the file (Zephyr "Application version management": an application may keep a `VERSION` file); the separation is Decision (D21).
- A product pins the framework by commit SHA; the tag is the readable name. *Standard* for the SHA pin: the west manifest documentation says a branch gives no reproducible result and a SHA does. The tag as the readable name is Decision (D21).
- Each Crux release has release notes per tag that state the compatibility changes and the upgrade steps; no change log is kept ([ADR-0008](../../decisions/0008-versioning-and-release-rules.md) O8, applied to the framework by [ADR-0032](../../decisions/0032-one-repository-for-crux-and-its-framework.md) M1, which supersedes D21).
- The first tag is 0.1.0, after the Framework MVP readiness level (section 8.3), the configuration cut by service intents (planned, not on `main`: each service gets one Kconfig symbol that states the intent to build it, and the module turns on the Zephyr and Crux options that the service needs, so that a product sets the intents instead of those options; the symbols of section 7.1 are open until then) and the adoption of configuration saving and parameter removal (gaps C22 and C20); it does not wait for the Framework completion stage, which ends only with the C17 interim state. When the base image has no board run at that tag, the release notes say "not run on a board". Decision (D21).
- 1.0.0 is tagged only when the public interface is declared stable and verified on a board. The meaning of 1.0.0 is *standard* (semver.org, rule 5); the board gate is Decision (D21).
- Every tag needs the repository owner's approval. Decision (D21).

`main` carries the next planned version with the pre-release suffix `dev`, as Crux does (ADR-0008 in the Crux repository), for example `0.1.0-dev`. No tag or release follows from this. Semantic Versioning allows a hyphenated pre-release identifier (rule 9) and does not define `dev`, so the suffix is Decision (D21). The number is Crux's, in `<crux/version.h>` (ADR-0032 M1). Open: how a Zephyr module states its version. No source on this point has been read yet; the Zephyr pages read cover applications only.

## 8. Verification

### 8.1 Layers (D8)

| Layer | What it shows | Where |
|---|---|---|
| Crux component tests | Crux behaviour | Crux's CI |
| Framework unit | The portable core: the states and lifecycles of section 4, policies, boot counter and retained record rules, startup step table, health verdict and trial deadline | Host tests, every pull request |
| Framework integration | Composition, startup order, startup and runtime supervision, safe mode, the application contract through the fixture application, the scenarios of section 8.4 | `native_sim`, every pull request |
| Reference image | The base image builds for the board within its budget and runs on `native_sim`, with image-level regression tests | CI, every pull request |
| Application template | A copy of the template, with the framework at the commit under test, builds for `native_sim` and the reference board, runs on `native_sim`, and its joining steps work (section 7.5) | CI; the tier is open (section 7.5) |
| Product integration | An independent west workspace imports the framework as a product would (T2), builds and runs on `native_sim` | The nightly tier of a tiered CI as Crux documents it (Crux at the pin, `docs/ci.md`, "Use in a product repository") |
| Release and quality gates | SBOM, vulnerability matching, coverage, fuzzing and secret scan (section 6.3) | CI: every pull request, the nightly tier and the release dry run |
| Hardware | The board facts of section 5.6 (early in the Reliability stage); power cut on the medium, timing and jitter of application threads, TLS sessions under application load, output state during a reset | The board, in approved runs only |

- The image keeps essential system-level regression tests even where Crux tests the component: an HTTPS login, the TLS-only listener and the start order in the base image.
- The `native_sim` scenarios keep code of this repository and those image-level checks; a case that only repeats Crux behaviour in detail is dropped.
- The host tests stay and gain the portable core.
- The smallest build (`tests/framework/fixture/image/prj.conf` alone) is the build configuration `minimal` on `main`, and it stays the first build a new board must pass (D13).
- This repository builds the base image and `minimal`. No other build configuration exists.
- `tests/framework/fixture/image/budgets/limits.json` has the rows of `minimal` and the base image; its `_comment` makes a change there a reviewed change.

### 8.2 Delivery stages

The stages follow the order of this table.

| Stage | Content | Ends with |
|---|---|---|
| Foundation | The Zephyr module, the repository role (D12), service composition, the base image, the boundary check of section 7.3 and the consumer integration job; it shows that a product imports the module and that the base services compose | Criteria 1 to 3, 13, 26, 28 to 30, 37 and 39, the part of criterion 14 with no descriptor, and the Foundation stage parts of criteria 34, 35 and 38 |
| Reliability | First, the board check of section 5.6; then the startup and runtime watchdog, the channel lifecycle, the supervisor, boot counter, safe mode, retained record and diagnostics | Criteria 7, 10, 11, 16 to 18, the base image parts of criteria 6 and 19, and the Reliability stage parts of criteria 35, 36, 38 and 41 |
| Application integration | The application contract of sections 3 and 4, shown through the fixture application | Criteria 4, 5, 8, 9, 20 to 23, the application parts of criteria 6, 14 and 19, and the Application integration stage parts of criteria 34 and 41 |
| Framework completion | Persistence on LittleFS, the interim states of section 8.5 and the application template of section 7.5 | Criteria 12 and 24 on LittleFS, criteria 25, 32, 33, 42 to 44 and 46 to 49, the Framework completion stage parts of criteria 35, 36 and 41, and the end of every interim state that section 8.5 does not accept for Framework Complete; criterion 46 and the session expiry and wall-time step events of criterion 44 may be completed later and do not block the Framework completion stage |
| Product readiness | Per product: secure boot and update, factory reset, hardware validation, security hardening, release integrity, product security documentation, and validation of the application interface with a first real runtime consumer | RDY1 to RDY9 and criteria 31 and 45 |
| Linux functions (later) | A Linux adapter over Crux's Linux providers, coordinated with Crux | A later specification |

The application interface exists from the Application integration stage on, so a criterion part that names the application is checked with the fixture application from that stage, and the earlier part of criteria 6, 14 and 19 runs with no descriptor.
Criterion 15 holds in every delivery stage.
Criterion 37 is checked again at the end of each delivery stage, and criterion 40 depends on no delivery stage and belongs to the Framework MVP.
Criterion 27 is checked in each delivery stage for the options of section 7.1 that the stage adds.
Later items:

| Item | Rule |
|---|---|
| Configuration backup and restore | Through device management, once configuration saving exists (IEC 62443-4-2 CR 7.3 and 7.4, as direction) |
| Stack high-water reporting | Part of the diagnostics of the Reliability stage, shown in the status service |
| Turning services on and off at runtime | Through configuration, once configuration saving exists; build-time removal is in section 7.1 |
| Integration guide | A page that explains how a product joins the framework, links the application template (section 7.5) as the starting point and the fixture application under `tests/` as the contract test; no example image |

### 8.3 Readiness levels

| Readiness level | Reached when | Interim states |
|---|---|---|
| Framework MVP | The Foundation, Reliability and Application integration stages end: criteria 1 to 11, 13 to 23, 26 to 30, 34 and 37 to 40, the parts of criteria 35, 36 and 41 that belong to these three stages, with criterion 27 for the options that these stages add | Every interim state of section 8.5 is accepted |
| Framework Complete | The Framework completion stage ends: every mandatory function and platform dependency, including persistence on LittleFS; criteria 1 to 30, 32 to 44 and 46 to 49 | Only the interim states that section 8.5 accepts for Framework Complete |
| Product Ready | The Product readiness stage ends, per product on its board: RDY1 to RDY9 and criteria 31 and 45 | None of section 8.5 for the functions the product uses, except those that section 8.5 accepts for Product Ready |

### 8.4 Criteria

Framework MVP:

| # | Requirement | Criterion |
|---|---|---|
| 1 | F1, F2 | The base image enables every service of the [service mapping](framework-platform-gaps.md#service-mapping) that its TLS profile allows (C7), with no application, and the framework's Kconfig has no exclusion between services beyond those of the TLS profile. |
| 2 | F2 | The RT1060-EVKB build of the base image passes in CI with `-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON`, and its `Budget` row keeps at least 25 percent free in every region; the 25 percent is a budget of the reference board (section 7.2). |
| 3 | F2 | The base image builds and runs on `native_sim` in CI. |
| 4 | F3, F5 | A fixture application under `tests/`, with its own `main()`, `prj.conf` and descriptor, builds for `native_sim` in CI with this repository as a Zephyr module (`EXTRA_ZEPHYR_MODULES`) and runs: the log shows `init`, `start` and `stop` in order, a thread that the application created with Zephyr, a registered and activated watchdog channel, a status item and a parameter in device management, and a file under its data root. |
| 5 | F3 | A second call of the start function, and a descriptor without a mandatory entry, are refused; a host or `native_sim` test checks both. |
| 6 | F1, R1, R4 | A `native_sim` scenario of the start order. Base image part (Reliability stage): the reset cause is read once, the status service receives the captured copy, the flags are cleared after the capture, the watchdog is armed before the storage mount, and startup supervision ends in step 12 with no application. Application part (Application integration stage): with the fixture application and a selected start prerequisite, the start prerequisites are checked, the application starts last, and startup supervision ends when `start` returns. |
| 7 | R1, R2 | A `native_sim` scenario with an injected startup step that passes its deadline: the supervisor stops feeding, the retained record names the step, and the simulated watchdog restarts the image (reset cause SOFTWARE, [C11](framework-platform-gaps.md#c11-simulated-watchdog-on-native_sim)); with the simulated watchdog left out and the start-without-watchdog option on, the supervisor writes the record and requests a software reset (section 4.3). |
| 8 | F3, R2 | A `native_sim` scenario with an injected `init` failure after a registration: the application reports fault, `safe_state` ran, the registration is released, the device state is unchanged, and device management answers; and one in which the running application reports a fault: `stop` runs with the reason application fault, then `safe_state`, the channels and registrations are released, the application is in fault, and the device state is unchanged; a `stop` that returns an error restarts the image. |
| 9 | R1, R2 | A `native_sim` scenario with an injected stall of a registered application thread: the channel expiry is recorded, `safe_state` ran, the supervisor stops feeding, and the simulated watchdog restarts the image. |
| 10 | R3, R4, R5, PORT2 | Host tests of the portable core: N consecutive fault resets enter safe mode; a successful boot, the operator command and a different image clear the counter, the counter does not clear while the application is in fault or held, and a fault reset after a clear counts from one; the retained region's checksum rejects a damaged region; the state transitions of section 4; a start prerequisite that is not healthy holds the application; a watchdog that does not arm holds the application in a product build and not with the explicit option. |
| 11 | R3 | A `native_sim` scenario of safe mode: the recovery-oriented service set runs, the application is not initialised, device management answers, and the exit command leads to a normal boot. |
| 13 | PORT2 | `scripts/framework/check_boundary.py` checks every source tree of section 7.3; a source that no rule covers fails the check; the portable core has no Zephyr include; each new allow-list entry is a separate reviewed change. |
| 14 | F3 | The product integration job of section 8.1 imports the framework into an independent west workspace, builds and runs on `native_sim` in the nightly tier; in the Foundation stage the product's `main()` calls the start function with no descriptor, and from the Application integration stage on it passes a descriptor with the four entries. |
| 15 | F2 | The repository holds no control algorithm; the architecture, capabilities and roadmap pages describe the framework and the base image; no page claims a board run until one is approved and recorded. |
| 16 | R2 | Fatal-error reset: a `native_sim` scenario with an injected fatal error in a framework thread shows that the handler calls no application entry, writes the minimal record and restarts the image; a second scenario with no watchdog shows the restart after faults before step 1 and in interrupt context; host tests show that the next boot counts each as one fault reset and that the first record of a boot stays. |
| 17 | R3 | Framework fault in safe mode: a `native_sim` scenario that boots in safe mode and stalls a safe-mode service thread shows that the supervisor stops feeding and the image restarts; host tests show that the counter stays saturated and the next boot is again in safe mode. |
| 18 | R2 | Host tests of the reset rules of section 5.1: several latched cause bits, POR together with other bits, a SOFTWARE reset with and without the operator reset marker, CPU_LOCKUP together with SOFTWARE, with and without the marker, a consumed record, an interrupted write, counter saturation, and a different image identifier after an update and after a rollback; of application restarts at and above the limit, each way that starts their number again, a fault after the record, a fault that waits for the supervisor, a fault before the region is ready, two callers and a refused reset; and the marker rule for Crux Reboot: the policy callback writes the marker only when it allows a check on the framework's reboot thread, an allowed check on another thread and a refusal write none, the reboot thread clears a marker when `crux_reboot_work_once()` returns, and the composition states a callback policy and starts no Crux reboot worker ([C14](framework-platform-gaps.md#c14-operator-reset-marker-and-crux-reboot)). A `native_sim` scenario shows application restarts at the limit, above it and into safe mode, the refusal in an interrupt, a failed `stop` that waits for the supervisor, and a fault that comes up while the reset writes out the log. |
| 19 | R1, R5 | Production watchdog configuration: a build test shows that a product build has `CONFIG_TASK_WDT_HW_FALLBACK=n`, a callback on every channel, neither the start-without-watchdog option nor the TLS identity option, and a timeout T inside the provider's range; a `native_sim` scenario of that configuration with an unavailable watchdog shows "not armed" and a degraded device with the base image (Reliability stage) and holds the fixture application (Application integration stage). |
| 20 | F3, R1 | Start timeout: a `native_sim` scenario in which `start` passes its deadline: the supervisor stops feeding, the record names the step, `safe_state` ran, and the image restarts. |
| 21 | F3, R1 | Operator stop and restart: a `native_sim` scenario in which an operator stop calls `stop`, then `safe_state`, and releases the application's channels while the device stays operational; an operator start checks the start prerequisites, activates the channels again without calling `init`, and calls `start`; a `stop` that passes its deadline restarts the image. |
| 22 | F3 | Partial start failure: a `native_sim` scenario in which a channel activation fails and one in which `start` returns an error: the activated channels are deleted, `safe_state` ran, the application is in fault, the device state is unchanged, and device management answers; host tests show that a requirement beyond the channel capacity and a duplicate name are refused in `init`. |
| 23 | R4 | Required-service failure: a `native_sim` scenario in which a start prerequisite fails at boot: the application is held, the device is degraded, and after the service recovers an operator start runs the application; and one in which a runtime dependency fails while the application runs: the change is reported through the status service and `ctx`, the application keeps running, and the device is degraded. |
| 26 | F4 | Device management: a `native_sim` scenario of the base image answers an HTTPS login through web management and a command through the serial command line; an image with SSH is checked by the `native_sim` scenario `tests/framework/ssh`, which is run by hand; no CI job runs it. |
| 27 | F6 | Build options: a build test sets each option of section 7.1 to a value other than its default that the framework offers and the pinned Crux supports and builds; a value that needs a Crux change that is not at the pin (the Wolf value of the HTTPS TLS profile, [C7](framework-platform-gaps.md#c7-ssh-and-tls-profiles)), or that the framework has no option for yet although the pin has the change (the shared console and logging UART, [C6](framework-platform-gaps.md#c6-console-and-logging-uart)), fails the build with a clear message, as does a value that the rule column refuses (the TLS identity option in a product build, a start prerequisite on a service that the build leaves out); each option is checked in the delivery stage that adds it. |
| 28 | SEC1 | First account: a `native_sim` scenario shows that a new image has no account and accepts no login, that first-account setup over the serial command line creates the first account, and that setup is refused after that first save. |
| 29 | SEC2 | No unauthenticated erase: a `native_sim` scenario shows that, before and after the first account exists, no serial command without an Access login erases credentials or configuration. |
| 30 | PORT1 | No board name: a check fails when a C source or header of the framework module, the base image or the application interface names a board or an SoC; board files are outside the check, and board names in Kconfig and CMake stay under [C12](framework-platform-gaps.md#c12-soc-gates) until a second board enters the scope (D9). |
| 34 | SEC4 | Authentication on every interface: a `native_sim` scenario sends every registered serial command without an Access login, and each one except the login and first-account setup is refused (Foundation stage); it sends a request without a session to every route of the generated web route table, and each route whose access class is not `@public` answers 401, while the `@public` routes are only the login, its attempt result and static sign-in assets (Application integration stage); a session without the permission that a route's access class or a command names is refused, and so is a session without the permission that a session-class route checks in its handler, such as the write permission of a parameter at `PUT /api/v1/config/{name}` (the delivery stage of that route or command). |
| 35 | V1 | SBOM: the release dry run builds the base image and runs `west spdx` on it (Foundation stage); a checker fails on a package without a name, a version, a supplier, a unique identifier (purl or CPE) where one exists, or a relationship to the image; the nightly tier produces the SBOM of the base image and of the product integration image with the same checker (Reliability stage); the SBOM is kept with the internal release record outside GitHub, and the release manifest ties it to the release by the hash of each SPDX file (`spdx_hashes`, Framework completion stage). |
| 36 | V2 | Known vulnerabilities: a nightly job matches the SBOM against a public vulnerability database and reports each match and each package without an identifier (Reliability stage); the release check fails when a match has no triage record with a VEX status, or the status affected with no fix, or the status under investigation (Framework completion stage). |
| 37 | H1 | Threat model: the [threat model](framework-threat-model.md) lists the assets, interfaces, threats and Annex I applicability of the base image, and at the end of each delivery stage it covers the interfaces that the stage adds. |
| 38 | SEC6 | Production configuration: a build test shows that a product build refuses `CONFIG_CRUX_DEVELOPMENT_IMAGE`, `CONFIG_SHELL`, `CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS`, `CONFIG_TEST_RANDOM_GENERATOR`, `CONFIG_FAKE_ENTROPY_NATIVE_SIM` and the debug snippet (Foundation stage), and that it has `CONFIG_STACK_CANARIES` and, where the SoC supports it, `CONFIG_HW_STACK_PROTECTION` (Reliability stage); criterion 19 holds the watchdog part. |
| 39 | SEC7 | TLS policy: a build test reads the resolved configuration of the base image and fails when a protocol below TLS 1.2, or a cipher suite other than an ECDHE or TLS 1.3 suite with authenticated encryption, is enabled; the reference configuration states the key type of the device identity. |
| 40 | V3 | Disclosure policy: `SECURITY.md` states the items of section 6.3, an advisory template exists, and the release notes have a Security section. |
| 41 | Q1 | Quality gates: host-test coverage is reported against the threshold of project policy, and a secret scan runs on every pull request (Reliability stage); clang-tidy also analyses the Zephyr sources from the `native_sim` compile database (Application integration stage); host fuzz targets for the retained-record decode and the framework's management text parsers run in the nightly tier (Framework completion stage); the parameter table belongs to Crux's configuration service: it is C data that the service validates at start, Crux fuzzes the configuration update body and the routes that check values against it (seeded generator, run under the address and undefined-behaviour sanitizers; Crux `tests/web/management/fuzz.c` at the pin), and the table validation has no fuzz target of its own. |

Framework Complete adds:

| # | Requirement | Criterion |
|---|---|---|
| 12 | R7 | A `native_sim` scenario saves a parameter on LittleFS, restarts on a file-backed disk and reads it back. |
| 24 | R7 | Storage full: a `native_sim` scenario on LittleFS in which the application data root reaches its size limit: a file write answers an error, a parameter save and a credential save still succeed, and the status service shows storage degraded. |
| 25 | D7 | Unconfirmed image timeout: host tests of the health verdict and the trial deadline with a fake image state port: a verdict that is not healthy by the deadline requests a planned reset, a healthy verdict leads to confirmation, one that comes only after the deadline does not, an application that an operator stopped keeps the verdict not healthy, and a build without web management is confirmed on the same conditions. |
| 32 | F1, R7 | Settings File sources: a build test of an image with configuration saving lists the sources that the build compiles for the Settings File backend and fails when one is under Crux's `tests/` path ([C5](framework-platform-gaps.md#c5-settings-file-sources-under-a-crux-tests-path)). |
| 33 | R1, R2 | Crux service thread supervision: the framework registers one Crux progress function, each started Crux service thread has its own task watchdog channel fed from it, and a `native_sim` scenario in which one started Crux service thread stops reporting shows the expiry recorded, the supervisor stops feeding, and the image restarts; host tests show that a thread that is not started has no active channel ([C8](framework-platform-gaps.md#c8-crux-service-threads-and-supervision)). |
| 42 | SEC8 | Factory reset scope: a `native_sim` scenario on LittleFS runs a factory reset and shows that the accounts, the settings file, the files of the application data root and the persisted security events are gone and that first-account setup is open after the reset; a power cut injected before the credential erase leaves the accounts in place, and the repeated reset completes, and a session without `access.manage` is refused; the boot after the factory reset reports the stored certificate, and the device identity is kept ([C9](framework-platform-gaps.md#c9-access-and-an-unusable-store)). |
| 43 | SEC5 | Failed logins: a `native_sim` scenario sends wrong passwords through web management and the serial command line; after the free attempts, a further attempt is answered "retry later" without verification, and the security events `access.login_failed` and `access.delayed` are recorded. |
| 44 | L1 | Security events: a `native_sim` scenario performs each action of the event list of section 6.2 and finds its event; with persistence on, the events survive a reset and the oldest rotate out at the size limit; with persistence off, no event is written to storage. |
| 46 | MIN1 | Data and traffic inventory: the threat model lists every data item that the framework stores and every outbound connection of the base image, and a `native_sim` capture of the base image shows no outbound traffic outside that list. |
| 47 | F7 | Template build: CI copies the application template into a new west workspace with the framework at the commit under test; the copy builds and runs on `native_sim`, and its log shows `init` and `start` of the template's descriptor; the copy also builds for the reference board with `-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON`. |
| 48 | F7 | No framework logic: the boundary check of section 7.3 covers the template folder; a check fails when a template source includes a header from the framework's source trees or a Crux composition interface (`<crux/NAME_zephyr.h>`), or when the template's build files add a source from outside the template folder. |
| 49 | F7 | Joining steps: a test copies the template folder to a new directory and follows the joining steps that the template documents, with local repositories in place of the remotes; it checks that `west update` resolves the framework at the full commit that the steps pin, and that no file of the copy holds an absolute path or a relative path that leaves the copy. |

Product Ready adds, per product on its board:

| # | Requirement | Criterion |
|---|---|---|
| RDY1 | R1, R2, R7 | Hardware tests: a reset by the board's hardware watchdog reads the reset cause WATCHDOG and advances the boot counter; the retained region survives that reset and a pin reset and does not survive a power cycle; power cuts on the product medium keep the settings file and the credential store; application thread timing and jitter meet the product's deadlines under TLS sessions and network load; outputs hold their safe state during a reset. |
| RDY2 | R7 | Configuration persists on the product medium, and the compatibility rules of section 5.4 hold across an update and a rollback, including a key unknown to the older image that survives its re-save. |
| RDY3 | D7 | Secure boot and update with the health-gated confirmation and the trial deadline of section 6.1, including the revert of an unconfirmed image at the reset after the deadline. |
| RDY4 | SEC2, SEC8, R6 | Factory reset with the authority, scope and erase method of sections 5.3 and 5.5, keeping the device identity, on the product medium; and a boot of a prepared volume without the device identity in a product build enters safe mode, reports the missing identity and stores no key (section 5.5). |
| RDY5 | SEC3, SEC9 | The mandatory security items of section 6.2 are implemented, the product records its choice for each product choice item and each mandatory product record, and its threat model extension states the residual risk of its SEC9 record. |
| RDY6 | F3 | Product integration with the product's own application, which is also the first real runtime consumer that validates the application interface before its stability tier is raised (section 3.4). |
| RDY7 | U1 | Anti-rollback: host tests with a fake image state port show that the update component refuses to request a test boot of an image whose security counter is below the running image's; on the board, after the boot loader reverts a trial image with a higher counter, the earlier image still boots ([C16](framework-platform-gaps.md#c16-security-counter)). |
| RDY8 | V4 | Release integrity: the release manifest, which carries the SBOM hashes of criterion 35, is signed, a build provenance attestation is produced, and a verification step checks both before the release record is kept. |
| RDY9 | H2 | Product security documentation: the product fills the template of section 6.3 and its extension of the threat model, including the support period and the update default. |
| 31 | R6 | Startup duration: on the product's board, each startup step of a normal boot is measured; steps 3 to 12 stay within their deadlines, which are set from that measurement, and the measured durations of steps 1 and 2 are reported. |
| 45 | A1 | Overload: a `native_sim` scenario exceeds the connection, session, request body and request rate limits; the excess is refused, device management answers again when the load ends, and no channel expires and no reset occurs. |

### 8.5 Interim states

Each interim state stays in force until the framework adopts its Crux change, not when the change reaches the pin; the [platform gaps](framework-platform-gaps.md) describe each state and its replacement criterion. The Framework completion stage ends every interim state that this table does not accept for Framework Complete (section 8.2).
The interim state of C17 waits for the framework to adopt a Crux change that is at the pin: the Framework completion stage may be merged while it is in force, and Framework Complete is not declared while it is in force. The framework has adopted the Crux changes of C20 and C22, so their interim states have ended; an image without a Settings File selection still has the C4 interim state.

| Interim state | Gap | Accepted for Framework Complete |
|---|---|---|
| FatFs serves files and the credential store, with no configuration save | C4 | No |
| The serial console uses a second UART | C6 | Yes; the shared UART is a build option |
| SSH on the Wolf profile has no web management in the same image; the profile that has both is Experimental | C7 | Yes; both are build options |
| Crux makes a missing device identity at boot in a build without the option that requires an existing identity | C9 | Yes; refusing a missing identity in a product build belongs to Product Ready (RDY4) |
| The images are prepared for MCUboot; only an image with the update commands has the health-gated confirmation | C10 | Yes; confirmation on the board belongs to Product Ready |
| Security events reach the log only | [C17](framework-platform-gaps.md#c17-security-event-persistence) | No |
| Web management has no request rate limit | [C18](framework-platform-gaps.md#c18-request-rate-limit) | Yes; criterion 45 belongs to Product Ready (project-specific workaround; no external source) |
| Nothing enforces the image security counter | [C16](framework-platform-gaps.md#c16-security-counter) | Yes; anti-rollback belongs to Product Ready |

## 9. Decision register

D1 to D21 are decided, except D4, whose exception for time synchronisation and SSH awaits the owner's approval (the optional reset after its alarm is decided), D9, whose direction is decided and whose work starts in 2027, D16, which is a product decision whose direction is decided and whose details each product settles at product readiness, and D17, which is open.

| # | Decision | State | Chosen | Not chosen | Source |
|---|---|---|---|---|---|
| D1 | Application interface | Decided | A descriptor that the product's `main()` passes to the start function, with only framework-owned items and no framework-owned execution model; the framework runs no execution thread for the application; entries specified by guaranteed results within bounded time; channels registered in `init` and activated at `start`; the lowest stability tier until a first real runtime consumer validates it; no framework-owned periodic task in the first version (sections 3 and 4.4) | Registration of the descriptor in a linker section (`STRUCT_SECTION_ITERABLE`), with a Kconfig choice of the application | Zephyr modules and iterable sections; Zephyr task watchdog; Crux ADR-0003 R2 (product code uses the OS natively); repository rule against pass-through wrappers |
| D2 | How a product consumes the framework | Decided | A workspace application whose repository is the west manifest repository (T2), which owns `main()`, `prj.conf` and its board files and imports Crux, which holds the framework; the framework is part of the Zephyr module `crux` (`zephyr/module.yml`) that one Kconfig symbol turns on (established mechanism) | Importing the whole of this repository as the application, which takes `main()`, `prj.conf` and board files from the product; copying this repository, which forks the framework in every product | Zephyr application types, west T2 topology and "Modules"; nRF Connect SDK workspace applications (`ncs-example-application`) and `CONFIG_CAF`; Crux `templates/product`; ADR-0032 M1 |
| D3 | Medium and file system | Decided | LittleFS on the whole microSD card, for the reference board only; products choose their medium and provider (section 5.4) | LittleFS on a QSPI NOR partition; Reliance Edge under a commercial licence | C4 |
| D4 | Response to a hang | Decided, including the optional reset after a lasting alarm. Pending the owner's approval: the alarm for time synchronisation and SSH (implemented). | A device reset with boot counter and safe mode; pending approval: a hang of time synchronisation or SSH raises an alarm only (section 4.3); decided: the option to reset the device when the alarm lasts, off by default; safe mode after N consecutive fault resets (Kconfig, default 3); `safe_state` on a channel expiry when possible, never from the fatal error handler, which writes a minimal record and resets; a CPU lockup left to the hardware watchdog (sections 4 and 5) | Stop the application and keep the framework running: a hung Zephyr thread cannot be removed safely (section 4.3), and safe mode after N resets reaches a held application with management running | Zephyr task watchdog and fatal error handling; Crux System contract; U-Boot boot count limit |
| D5 | Console UART | Decided | Both as a build option, separate by default; shared needs Crux's shared console mode (at the pin, C6) | — | Zephyr shell log backend; Crux Logging binding and console contract |
| D6 | SSH command line and SFTP | Decided. Both items that the decision marks as needed now exist, and the framework composes SSH with `CONFIG_CRUX_FRAMEWORK_SSH` ([ADR-0033](../../decisions/0033-ssh-start-as-a-composition-interface.md), [C7](framework-platform-gaps.md#c7-ssh-and-tls-profiles)) | A command line transport option that allows SSH only with the Wolf profile under a commercial or GPL-3.0-or-later licence, Crux Access on the Wolf profile (Crux change needed) and Crux's deferred SSH composition interface | An SSH server on Mbed TLS, because it means writing a security-critical protocol implementation | Licences of wolfSSL and wolfSSH ([dependencies](../dependencies.md)); C7 |
| D7 | Firmware update | Decided | Partition layout, image format and confirmation from Crux's secure boot work; the framework gives the health verdict, the update component confirms or requests a reset at the trial deadline, and the boot loader reverts an unconfirmed image at that reset; the watchdog policy from the boot loader to the application and the final recovery path are decided with the same work (sections 4.2, 5.2 and 6.1) | A framework-owned update design | MCUboot test, confirm and revert |
| D8 | Verification | Decided, done on `main` | The layers of section 8.1; this repository builds one image, the base image, and a test-only fixture application under `tests/` exercises the interface; the application template's builds are CI checks, not images (section 7.5) | Keep every per-capability scenario and board build | Zephyr's split of applications, samples and tests |
| D9 | Second board | Direction decided | The RT1180 evaluation kit is planned as the second reference board for 2027, starting with desk research; until that work starts, the framework stays board-neutral (section 7.2) and no second board is in the current scope | Keep the second board deferred | C12 |
| D10 | Crux gaps | Decided | Crux changes in the priority order of the [platform gaps](framework-platform-gaps.md): they are platform gaps | Workarounds in this repository | — |
| D11 | Device preparation | Decided | A preparation image or host tool writes the volume, and the TLS key and certificate are made during preparation; a normal boot never formats a medium and makes a key only in a development or reference build with an explicit option; a prepared device without its identity boots in safe mode (section 5.5) | The image formats an empty medium and makes the key at first boot: formatting destroys data, a removable medium may hold someone else's data, and a long first-boot step weakens startup supervision | Crux File providers refuse auto-format |
| D12 | Repository role | Decided, done on `main` | The role sentence of CONTRIBUTING and the glossary entry "Product" (Crux's sense) state a framework in the Zephyr module `crux`, with a base image that products import; the repository is not a product and also checks Crux as a real downstream consumer; with D2 | Keep "reference consumer firmware" | CONTRIBUTING role section; [glossary](../../glossary.md); ADR-0032 M1 |
| D13 | Names | Decided | "Framework" for the optional layer and "base image" for the one image, with no example image; Crux is the platform; the build configuration of `tests/framework/fixture/image/prj.conf` alone is `minimal` on `main`, and `base` is the base image (`tests/framework/fixture/image/conf/base.conf`) | Names with "platform", "reference" or "controller", including the former name of the framework | `tests/framework/tooling/test_docs.py`; owner decision on the framework wording |
| D14 | Application start without a hardware watchdog | Decided | In product builds the application does not start; development, bench and `native_sim` builds may allow it by an explicit build option, and in them a hang ends in a software reset (section 4.3) | Start the application and report "watchdog not armed" | Crux System reports an unavailable watchdog as not supported |
| D15 | Recovery and factory reset authority | Decided | Factory reset by an authorised operator through Crux's credential store erase (at the pin, C9), with an optional product-defined physical-presence input, and device preparation as the recovery when Access is unusable; it erases credentials, configuration, application data and persisted security events and keeps the device identity (section 5.3) | An unauthenticated serial wipe | IEC 62443-4-2 CR 4.2 (not read), as direction |
| D16 | Serial command line in production and audit persistence | Product decision | Direction in section 6.2; each product settles the details at product readiness | — | IEC 62443-4-2 CR 2.8 to 2.11 and CR 7.7 (not read), as direction |
| D17 | Update transport | Open | Decided with Crux's secure boot work at product readiness (section 6.1) | — | MCUboot design; C10 |
| D18 | Role under the EU Cyber Resilience Act | Decided, legal confirmation needed | A component that products integrate, designed to the product-level requirements of Annex I; organisational duties are listed with their holder and not implemented (sections 6.5 and 6.6) | This repository as a product placed on the market | Regulation (EU) 2024/2847, unofficial text |
| D19 | Support period | Decided | A field that each product supplies (H2); this repository fixes none | A support period fixed by this repository | Regulation (EU) 2024/2847 Article 13(8), unofficial text |
| D20 | Application template | Decided | A folder of this repository that a product team copies once (`main()`, configuration, board files, west manifest and tests), with no framework logic; the copy imports Crux, which holds the framework module, at a pinned revision; CI builds the template from the same commit as the framework; delivered in the Framework completion stage, after the application interface (section 7.5) | The fixture application as the only code reference, so that each product writes the same starting files by hand; a separate template repository, whose builds would not run from the framework's commit | Zephyr "Application Development" and `example-application`; west "Workspaces" (T2); GitHub template repositories; Crux `templates/product`; ADR-0032 M1 |
| D21 | Framework versioning | Superseded by ADR-0032 M1: the framework has no version of its own, and ADR-0008 applies | Semantic Versioning 2.0.0 from 0.y.z; the public interface is declared; products pin the framework by commit SHA, with the tag as its readable name; a CHANGELOG entry per version; first tag 0.1.0 after the Framework MVP readiness level, the configuration cut by service intents (planned, section 7.6) and the adoption of gaps C22 and C20, not after the Framework completion stage, with "not run on a board" in its release notes when the base image has no board run; 1.0.0 only when the interface is declared stable and verified on a board; every tag needs the repository owner's approval; an image takes its version from the application's `VERSION` file, separate from the framework version; `main` carries the next version with the suffix `-dev` (section 7.6) | A version per product copy; pinning by branch, which the west manifest documentation says is not reproducible; the first tag after the Framework completion stage | Semantic Versioning 2.0.0; Zephyr "Application version management"; west manifest ("revision") |

## 10. Terms

| Term | Meaning here | Source |
|---|---|---|
| Framework | The optional layer of the Zephyr module `crux` of this repository: composition of the Crux services, health supervision and the application interface | These pages |
| Base image | The image of this repository: the framework with no application | These pages |
| Product | A firmware repository outside this repository that is built on Crux, with its framework; the [glossary](../../glossary.md) on `main` says this repository is not a product | Crux product composition guide |
| Application | Product code that joins the framework: the product's control software or a third-party application runtime | These pages |
| Third-party application runtime | Software from another vendor that runs user programs with its own scheduling and execution model | Common usage |
| Fixture application | A test-only application under `tests/` that exercises the interface in a contract test | Common test usage |
| Application template | The folder `templates/product` of this repository that a product team copies once to start a product repository; the copy imports Crux, which holds the framework, at a pinned revision and receives no later change of the folder (section 7.5) | Zephyr "Application Development" (`example-application`); GitHub template repositories |
| Template application | The application of the application template, the folder `templates/product/app`: `main()`, the descriptor, the configuration, the board files and the first test | Project-specific term. Only the `app/` folder layout follows Zephyr `example-application` (documented but optional; its README builds with `west build -b $BOARD app` and names `app/boards`) |
| Framework version | The version of the framework under Semantic Versioning, 0.y.z until its public interface is stable (section 7.6) | Semantic Versioning 2.0.0 |
| Descriptor | The one structure an application defines, with its entry points, passed to the framework's start function | These pages |
| Startup step, step deadline | One of the twelve steps of the start function (section 4.1); the software time limit of one step | These pages |
| Supervision period | One of the periods of section 4.2, which say what the supervisor feeds the hardware watchdog by | These pages |
| Delivery stage | One of the six stages of work of section 8.2 | These pages |
| Readiness level | Framework MVP, Framework Complete or Product Ready, each with its criteria and the interim states that it accepts (section 8.3) | These pages |
| Supervisor | The one thread that holds the watchdog token and feeds only while every activity progresses | Crux System health design |
| Channel requirement, active channel | A channel that `init` registers without creating it; a Zephyr task watchdog channel that the framework added at `start` | These pages |
| Device state | Starting, operational, degraded or recovery (section 4.6) | These pages; common embedded usage |
| Application state | Absent, not initialised, initialised, held, running, stopped or fault (section 4.5) | nRF Connect SDK CAF module states; systemd unit states |
| Service health | Healthy, degraded, failed or absent, per service (section 4.7) | Common usage |
| Start prerequisite, runtime dependency | A required service that holds the application while it is not healthy; a required service whose health the framework reports to the running application | These pages |
| Degrade and report | Keep running with a reduced function and show the condition | Common embedded usage (graceful degradation) |
| Operator | A person who uses device management after an Access login; an authorised operator holds an account that permits the action; the [glossary](../../glossary.md#people-and-board-procedures) uses the word for a person at a bench | These pages |
| Operator stop, operator start | An application stop or start that an operator requests through device management | These pages |
| Operator reset | A reset that an operator requests, including the framework's resets on an operator command (safe-mode exit, factory reset); it carries the operator reset marker | These pages |
| Planned reset | A reset that software carries out after the framework has called `stop` and `safe_state`. An operator reset is one, through Crux Reboot. The update component's reset at the trial deadline is another: it does not go through Crux Reboot, whose requests need a user's session, and it carries no operator reset marker. So is the reset after a lasting alarm, with the marker (section 4.3). | These pages |
| Application restart | A reset that the application asks for with `crux_app_restart()`, without `stop`; it is not a planned reset (section 5.1) | These pages |
| Fault reset | A reset that the boot counter counts (section 5.1) | These pages |
| Boot counter, safe mode | A count of consecutive fault resets; a boot mode with a recovery-oriented service set and no application | U-Boot boot count limit; common embedded usage |
| Successful boot | A stable period in which the device is operational and the application is neither in fault nor held; it clears the boot counter (section 5.2) | These pages |
| Health verdict, healthy image | The framework's judgement that a test image may be confirmed; a test image for which it holds (section 6.1) | These pages; MCUboot |
| Device preparation, device identity | Steps before first use that write the volume and make the device's TLS key and certificate; that key and certificate | Common manufacturing usage (provisioning) |
| Safe state | The defined output state on stop, fault or reset | IEC 61508-4 |
| Update component, trial deadline | The component from Crux's secure boot work that confirms an image through Crux's image state contract; the time after which an unconfirmed test image leads to a reset request | These pages; MCUboot |
| Priority band | A reserved range of thread priorities for one group of threads | Common RTOS usage |
| Manufacturer | The organisation that places the end product on the market and holds the organisational duties of section 6.6 | Regulation (EU) 2024/2847, unofficial text |
| Security counter | A number in a signed image that the boot loader compares with a stored minimum to refuse an older image | MCUboot (not read) |
| VEX status | A statement whether a product is affected by a known vulnerability in one of its components | Common SBOM usage (not read) |
| Coordinated vulnerability disclosure | Private reporting, fixing and then publishing a vulnerability on an agreed schedule | Common usage (not read) |

## Sources

These sources cover this page, the [overview](framework.md) and the [platform gaps](framework-platform-gaps.md).

- Zephyr documentation at the release that the Crux pin names, under `doc/`: "Application Development" (application types, board files, `EXTRA_CONF_FILE`, `FILE_SUFFIX`), west "Workspaces" (topologies), "Modules (External projects)", "Shell" (logger backend), "Task Watchdog" with `subsys/task_wdt/Kconfig`, "Retention System" (boot mode), "Retained Memory", "Mutexes" (priority inheritance), "Core Dump", "Settings" and snippets.
- The Zephyr `example-application` repository README (purpose, contents, tags that follow Zephyr's); nRF Connect SDK "Creating an application" (workspace application recommended, `ncs-example-application`) and "Common Application Framework overview" (module states).
- systemd documentation, `systemd.unit` and `systemctl` (unit active states).
- MCUboot design documentation (image test, confirm and revert) and its Zephyr port's `CONFIG_BOOT_WATCHDOG_FEED`.
- U-Boot documentation, "Boot Count Limit" (`CONFIG_BOOTCOUNT_LIMIT`, `bootlimit`, `altbootcmd`).
- A. Cockburn, "Hexagonal architecture" (ports and adapters).
- RFC 7435, "Opportunistic Security: Some Protection Most of the Time" (trust on first use).
- littlefs design notes: copy-on-write and power-loss resilience.
- Crux at the pin: `zephyr/Kconfig`, `zephyr/CMakeLists.txt`, `components/logging/ports/zephyr/`, `components/cli/ports/zephyr/include/crux/cli_zephyr.h`, `components/system/`, `components/access/include/crux/access.h`, `components/mgmt_status/include/crux/management_status.h`, `components/file/ports/zephyr/CMakeLists.txt`, `components/image_state/`, `components/*/ports/linux`, `docs/decisions/0001-application-boundary-and-api-stability.md` (Decision 4), `docs/decisions/0003-p9-result-services-keep-narrow-thread-sync.md` (R2, R5), `docs/management-in-a-product.md`, `tests/native/configuration_settings_littlefs`, `tests/native/file_littlefs`, `templates/product/README.md`, `docs/ci.md` ("Use in a product repository").
- Crux at the pin, reboot and device identity: `components/reboot/include/crux/reboot.h`, `components/reboot/src/reboot.c`, `components/tls_certificate/include/crux/tls_certificate_start.h`, `components/tls_certificate/src/tls_certificate.c`, `components/credential/adapter/crux_credential_adapter.h`, `components/credential/include/crux/credential_store.h`.
- Crux at the pin: `docs/design/system-health-design.md`, section "Supervising several activities"; current page [System contract](../../system-contract.md#supervising-several-activities).
- Crux at the pin, application template and platform features: `templates/product/README.md` and `templates/product/west.yml` (copy once, then pin a SHA; the manifest follows `main`), `docs/product-composition.md` (template tests), `west.yml` (Zephyr v4.5.0), `zephyr/Kconfig` (`CRUX_FILE_LITTLEFS_BLK_DEV`, `CRUX_CONFIGURATION_SETTINGS_FILE_ANY_FS`, `CRUX_CLI_CONSOLE_UART_SHARED`), `zephyr/CMakeLists.txt`, `zephyr/settings_file.cmake`, `patches/zephyr/README.md`, `components/credential/ports/zephyr/include/crux/credential_store_zephyr.h`, `components/service_priority/ports/zephyr/include/crux/service_priority_zephyr.h`, `components/reboot/include/crux/reboot.h`, `docs/configuration-contract.md`, `docs/file-contract.md`, `docs/management-in-a-product.md`.
- Crux's open item for the web adapter for the File service ([platform gaps](framework-platform-gaps.md#other-crux-changes)), and Crux's Zephyr image state provider at the pin, `components/image_state/ports/zephyr/` (gap C10, resolved in Crux; the framework uses it only with `CONFIG_CRUX_FRAMEWORK_UPDATE`, off by default).
- This repository: `tests/framework/product_integration/run.sh` and `west.yml` (commit under test written into a copy), `scripts/framework/check_boundary.py`, `scripts/framework/build-board.sh`, `tests/framework/fixture/image/budgets/limits.json`, `docs/framework/dependencies.md`, `docs/glossary.md`, `docs/framework/roadmap.md`.
- Zephyr v4.5.0: `doc/develop/west/zephyr-cmds.rst` (`west spdx`).
- Zephyr v4.4.2: `scripts/west_commands/zspdx/` (`walker.py`, `writer.py`, `version.py`), `kernel/Kconfig`, `arch/Kconfig`, `subsys/random/Kconfig`; Zephyr v4.4.0: `subsys/settings/src/settings_file.c`.
- Crux at the pin, security: `docs/access-contract.md`, `docs/credential-store.md`, `docs/product-composition.md` (SBOM), `components/access/include/crux/access.h`, `components/access/src/access_delay.c`, `components/web/include/crux/web.h`, `components/cli/include/crux/cli.h`, `components/web/ports/zephyr/web_http_server.c`, `components/security_event/include/crux/security_event.h`, `components/security_event/src/security_event_ids.inc`, `components/image_state/include/crux/image_state.h`.
- Crux at the pin, boot and update: `docs/boot-update-investigation.md`, `docs/evidence/boot-update/stage1-pinned-source-findings.md` (B13).
- European Commission, Cyber Resilience Act policy page (dates of application).
- Regulation (EU) 2024/2847, Annex I, Annex II, Articles 13 and 14: unofficial text, not checked against the Official Journal.
- RFC 9325, "Recommendations for Secure Use of Transport Layer Security (TLS) and Datagram Transport Layer Security (DTLS)", sections 3.1.1, 4.1 and 4.2.
- GitHub documentation on artifact attestations, on secret scanning, and "Creating a template repository" and "Creating a repository from a template" (one first commit, unrelated history); LLVM documentation, "libFuzzer"; Zephyr documentation on test coverage.
- IEC 61508-4 (definition of safe state); IEC 62443-4-2 by clause number (CR 1.1, 1.5, 1.11, 2.8 to 2.11, 4.2, 7.3, 7.4, 7.7); IEC 62443-4-1 (SR-2, SVV-3); ETSI EN 303 645 (provisions 5.1 and 5.9); NIST SP 800-218; NTIA minimum elements for an SBOM; ISO/IEC/IEEE 29148; ISO/IEC 29147; RFC 8446; all not read, as direction and not as compliance claims; a secondary mapping of IEC 62443-4-2 (CIP Security Requirements) was read.
