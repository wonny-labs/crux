# Services of the base image

This page is the reference for how the services of the base image behave: what each does, its policy and settings, and
its limits.
It also lists the build configurations and the code to read.
The base image (`base`) is the image with every framework service and no application.

The base image runs the framework from the Zephyr module, started by `crux_framework_start()` of
`<crux/framework.h>`, with no application (`tests/framework/fixture/image/src/main.c` passes none). A product does not build `base`: it
starts from the [application template](../../templates/product/README.md), which passes its own descriptor to the same start
function.

## Build configurations

CI builds two [build configurations](../glossary.md#framework-and-build-configurations) of `tests/framework/fixture/image/`: `base` and `minimal`.

| Capability | Build configuration | Code to read |
|---|---|---|
| The framework: its start function composes web management over HTTPS (Crux Access, the web server on the Mbed TLS profile, the status and configuration services and a packaged page), the serial command line with its first-account setup and time synchronisation over SNTP (Simple Network Time Protocol) under health supervision (watchdog, boot counter, safe mode), with the operator commands for the application, reboot, recovery and factory reset behind a login; the base image passes no application | `base` | `framework/src/framework.c`, `framework/src/startup.c`, `framework/src/boot_record.c`, `framework/src/time_sync.c`, `framework/ports/zephyr/supervisor_zephyr.c`, `framework/compose/access_start.c`, `framework/compose/management_start.c`, `framework/compose/supervision_start.c`, `framework/management/`, `zephyr/`, `framework/include/crux/framework.h`, `framework/include/crux/app.h` |
| The clock of Crux Time | `minimal` | `tests/framework/fixture/image/src/composition.c` |

[Architecture](architecture.md#how-crux-is-consumed) lists each Crux target and header and the file that uses it, and [Adding a capability](adding-a-capability.md) shows how a service is added to the framework.

## Time synchronisation

The framework sets the Crux Time realtime clock from an SNTP server and decides itself when an answer may move the
clock. The decision is a pure function in `framework/src/time_sync_policy.c`; the glue `framework/src/time_sync.c` gives
it one query result, one Crux Time snapshot, the age of the last good answer and the limits, and carries out what it
returns. The adapter `framework/ports/zephyr/time_sync_zephyr.c` calls the Zephyr SNTP library (`sntp_simple()`) from one thread,
so no zone includes a socket header. The switch is `CRUX_FRAMEWORK_TIME_SYNC`; the step is left out in safe
mode.

| Situation | Action | Reason in the log |
|---|---|---|
| The query failed, timed out or the server sent a kiss-o'-death | none; never sets | `error`, `timeout`, `kiss-of-death` |
| The answer is outside 2000-01-01 to 2100-01-01, or its fraction is not below one second | refused; never sets | `out-of-range` |
| The Crux Time snapshot could not be read | none; never sets, counted as a failed round | `clock-unreadable` |
| Any row above, while the clock is synchronised (or the snapshot could not be read) and the last good answer is older than the stale age | the clock is marked not synchronised (`crux_realtime_set_synchronized(false)`) | the failure reason, action `mark-stale` |
| The clock is not valid and an in-range answer arrives | set, source EXTERNAL, synchronised | `first-sync` |
| The clock is valid but not synchronised (stale, lost after a refused step, or a reading outside the supported range) and an in-range answer arrives | set, whatever the difference | `resync` |
| Synchronised, difference below the correction threshold | none; the answer confirms the clock | `within-threshold` |
| Synchronised, difference from the threshold up to the maximum step | set | `correction` |
| Synchronised, difference above the maximum step | refused; the clock is marked not synchronised | `step-too-large` |

Only `crux_realtime_set(..., CRUX_REALTIME_SOURCE_EXTERNAL, true)` writes a time and only
`crux_realtime_set_synchronized(false)` clears. The framework never calls `crux_realtime_adopt()` or
`crux_realtime_invalidate()`. An answer that confirms or sets the clock restarts the age; a refused step does not.

| Setting | Default | Range |
|---|---|---|
| Server (`CRUX_FRAMEWORK_TIME_SERVER`), an IPv4 address with an optional `:port` | `192.168.77.1` | |
| Interval (`CRUX_FRAMEWORK_TIME_INTERVAL_S`) | 600 s | 16 to 86400 |
| Query timeout (`CRUX_FRAMEWORK_TIME_TIMEOUT_MS`), below the interval | 3000 ms | 100 to 30000 |
| Stale age (`CRUX_FRAMEWORK_TIME_STALE_AGE_S`), above the interval | 1800 s | 60 to 604800 |
| Correction threshold (`CRUX_FRAMEWORK_TIME_THRESHOLD_MS`) | 100 ms | 1 to 10000 |
| Maximum step (`CRUX_FRAMEWORK_TIME_MAX_STEP_MS`), at or above the threshold | 1000 ms | 1 to 3600000 |
| Thread stack (`CRUX_FRAMEWORK_TIME_STACK`) | 8192 bytes | 2048 to 65536 |

The thread runs at priority 10. It queries once after a fixed wait of five seconds and then waits one interval after
each query, so a failed query at boot waits one interval for the next. The image has no DNS resolver, so the server
is an address.

Limits:

- The protocol is plain, unauthenticated SNTP. A server, or anything on the path, that answers with a time in range
  can move the clock: the first answer after boot is applied, a synchronised clock follows a difference up to the
  maximum step, and after one refused larger answer the next in-range answer is applied.
- The clock is set with a step, not a slew; time as read can go backwards by up to the maximum step.
- The path delay is not compensated.
- Time is not persisted: there is no RTC, so the time is not valid after a reset until the first answer.
- A query can run past the timeout by up to one round of the library (1600 ms), or longer while it skips answers to earlier requests.
- The framework allows one thread to call `sntp_simple()`, which keeps one static structure.

## Health supervision

Health supervision (`CRUX_FRAMEWORK_SUPERVISION`) arms the hardware watchdog of Crux System on the alias
`crux-watchdog0` with one timeout, keeps a boot counter, enters safe mode after consecutive fault resets and keeps the
last-fault record in the retained region. The supervisor feeds the watchdog only while every startup step is within its
deadline and no Zephyr task watchdog channel of a framework thread has expired. The reset cause is read once at boot
and cleared.

- Without a watchdog behind `crux-watchdog0`, the watchdog is not armed and the device reports degraded; a product
  build does not start an application then.
- Crux System needs `WATCHDOG`, `HWINFO` and `REBOOT` and no other owner of the native watchdog (`WDT_SHELL`,
  `HWINFO_SHELL`, `TASK_WDT_HW_FALLBACK`); the `base-config` check of CI checks the resolved configuration. The timeout
  is 500 ms to 64000 ms in steps of 500 ms (Crux behaviour, from `system_zephyr.c`).
- Limits: which reset cause the board reports and whether the retained region survives its resets are board facts
  that no board check has shown ([specification section 5.6](design/framework-spec.md#56-board-facts) says
  what one board has shown). Once armed, the watchdog resets the board whenever the supervisor stops feeding it, so
  a board run of the image needs the owner's approval for that task ([board route](board-bring-up.md)).

## Web management

HTTPS management (`CRUX_FRAMEWORK_MANAGEMENT`) with the Mbed TLS profile of Crux: login and sessions of
Crux Access, the status service, the configuration service and one packaged page, on `192.168.77.2` port 443
(`tests/framework/fixture/image/conf/base.conf`). The certificate is self-signed and made on the device at its first start. The medium is a RAM
disk, so nothing persists across a reset.

- The start sequence is two files in the composition zone that implement `framework/src/management_port.h`:
  `framework/compose/access_start.c` starts the storage, the security events, the credential store, Access and the
  configuration and status services (`CRUX_FRAMEWORK_ACCESS`, on without web management too), and
  `framework/compose/management_start.c` starts the TLS certificate and web management. The start refuses to go on
  when the framework's copy of a permission name differs from the Crux macro, and it checks both
  `tls_credential_add()` results before the listener starts. The key material is neither copied nor logged.
- The route sources, the packaged page and the entropy rules are in `framework/management/`. The page is three files with
  no framework, no external URL and no inline script or style.
- The first account is made on the serial command line. Configuration is not saved, because the FatFs RAM disk has no
  save provider (gap C4); an image with a Settings File selection saves it (gap C22). There is no
  reboot, network or file route on the web. SSH and SFTP are in images on the Wolf profile only
  (`CONFIG_CRUX_FRAMEWORK_SSH`), which have no web management.
- The resolved configuration offers TLS 1.2 and TLS 1.3 with ECDHE and authenticated encryption only; the
  `base-tls-policy` check of CI checks it (criterion 39).
- No fragment of this repository names a Crux Thread, Sync or Queue symbol; the Crux services select them.
- The group `crux-secure-management` is switched on only in the runners and workspaces that build the base image or its
  scenarios, never in `west.yml` ([dependencies](dependencies.md)).

## Serial command line

The serial command line (`CRUX_FRAMEWORK_CLI_SERIAL`) runs on the UART of the alias `crux-serial0` and asks
for an Access login first. With no account, `!setup` creates the first account, and it is refused once an account
exists. After login, the framework adds these commands (`framework/compose/supervision_start.c`), which
`CRUX_FRAMEWORK_SUPERVISION_CLI` leaves out when it is off:

| Command | What it does | Permission |
|---|---|---|
| `status` | Shows the status items | the status read permission |
| `application stop`, `application start` | Stop the application, or start a stopped or held one | `system.reboot` |
| `reboot` | Restarts the device | the permission of Crux Reboot |
| `recovery clear`, `recovery exit` | Set the boot counter to zero; leave safe mode and restart | the permission of Crux Reboot |
| `factory reset` | Removes the application data, the SFTP files (after it stops SSH) and the settings, erases the accounts and restarts | `access.manage` |

A module of a product adds its own commands with one record at build time
([specification section 3.2](design/framework-spec.md#32-context)). The base image has no application and so no such command.

## Limits of the image

The board record of the base image covers only boot log lines across resets ([roadmap](roadmap.md#what-has-run-on-a-board)).
No image calls the health verdict and trial deadline, so there is no
health-gated image confirmation (gap C10).
