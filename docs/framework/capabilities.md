# Services of the base image

This page is the reference for how the services of the base image behave: what each does, its policy and settings, and
its limits.
It also lists the build configurations and the code to read.
The base image (`base`) is the image with web management, the serial command line, time synchronisation and health supervision, and no application.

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
deadline and no Zephyr task watchdog channel has expired. The reset cause is read once at boot
and cleared.

- Without a watchdog behind `crux-watchdog0`, the watchdog is not armed and the device reports degraded; a product
  build does not start an application then.
- After a fatal error (a CPU fault, a kernel panic or a stack overflow that Zephyr detects) the device resets at once,
  with or without a watchdog. The next boot logs `last fault fatal` with the thread, or with Zephyr's reason number
  when the thread has no name, and the status service shows the record. The first fault of a boot is the one that is
  kept. Log lines that were still queued are lost.
  To examine the halted device with a debugger, build with `CONFIG_CRUX_FRAMEWORK_FATAL_RESET=n`; an armed watchdog
  still resets it. The record and the count need a retained region that keeps its content over this
  reset. This repository holds no board record of this reset.
- `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP` also keeps the registers and the stack of the thread that failed. The next boot
  logs the program counter, and GDB shows the call stack from the saved RAM: [Find the cause of a fatal
  error](crash-dump.md). It is off by default, needs its own retained RAM, and has run on an emulated processor only.
  `CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE`, also off by default, then
  [stores the record as files](crash-dump.md#store-the-record-as-files) for an administrator.
- A fault in a driver or in an init function of the application, before the framework starts, is counted too. If it
  comes at every start, the device resets without end, because safe mode begins only in the framework's first startup
  step. A fault before the retained region is ready leaves no record: the next start that reaches the first step counts
  one fault reset, however many such faults came before, or none when an application restart within its limit came just
  before them ([specification section 5.2](design/framework-spec.md#52-boot-counter-and-safe-mode-d4)).
- An application restarts the device on purpose with `crux_app_restart()` (rules in `<crux/app.h>`), for example when the supply fails. The first
  `CONFIG_CRUX_FRAMEWORK_APP_RESTART_LIMIT` (default 10) restarts in a row do not count towards safe mode; each further
  one does ([specification section 5.1](design/framework-spec.md#51-retained-region-and-reset-classification-d4)). The
  next boot logs `boot class=restart` and `last restart <name> <uptime in ms> in a row=<number> limit=<limit>`; above the
  limit the class is `fault`. The call saves nothing and waits for no update, and like any reset it makes the bootloader
  return from an image that is still on trial. The last lines before the reset can be missing from the
  [log files](#log-files); an application that has the time calls `crux_log_file_sync()` first. No board has run it.
- Crux System needs `WATCHDOG`, `HWINFO` and `REBOOT` and no other owner of the native watchdog (`WDT_SHELL`,
  `HWINFO_SHELL`, `TASK_WDT_HW_FALLBACK`); the `base-config` check of CI checks the resolved configuration. The timeout
  is 500 ms to 64000 ms in steps of 500 ms (Crux behaviour, from `system_zephyr.c`).
- Limits: which reset cause the board reports and whether the retained region survives its resets are board facts
  that no board check has shown ([specification section 5.6](design/framework-spec.md#56-board-facts) says
  what one board has shown). Once armed, the watchdog resets the board whenever the supervisor stops feeding it, so
  a board run of the image needs the owner's approval for that task ([board route](board-bring-up.md)).

### Alarm without a reset

A hang of time synchronisation, or of the SSH server or one of its connections (SFTP included), does not reset the
device, unless the product [asks for it](#reset-after-a-lasting-alarm). It raises an alarm, which ends when the service
makes progress again or the device restarts:

| Where | What it shows |
|---|---|
| Log, warning, once per hang | `no progress service=<time or ssh> age=<ms> ms: alarm only, no reset` |
| Log, information, when progress returns | `progress again service=<time or ssh> after=<ms> ms` |
| Status items `device.health.time` and `device.health.ssh` (with SSH only) | `degraded` meanwhile |

The alarm comes after the query timeout plus 5.6 s for time synchronisation and after 60 s for SSH, plus up to one pass
of the supervisor. These limits are not measured. The hung thread is not stopped, so a hung SSH connection keeps its
place until a restart. `device.health.time` is `healthy` while the clock is synchronised by a recent answer.

A running update prevents the alarm for SSH, because an update over SSH holds its connection for longer than 60 s. It
does not end an alarm that is already raised.

The alarm for SSH needs Crux's progress reports. When the framework cannot register for them, the log has the error
`crux service progress not registered: those threads are supervised indirectly only` once at the start. There is then no
alarm for SSH, and `device.health.ssh` stays `healthy` during a hang. The alarm for time synchronisation is not affected.

### Reset after a lasting alarm

A product that must get time synchronisation or SSH back without a person sets `CONFIG_CRUX_FRAMEWORK_ALARM_RESET=y`.
It is off by default. When an alarm has lasted for `CONFIG_CRUX_FRAMEWORK_ALARM_RESET_DELAY_S` (600 to 86400 s, 3600 by
default, not measured), the framework stops the application as for an operator's restart and resets the device.

**The application cannot refuse this reset.** Leave the option off when the process that the device controls does not
allow a restart at any time.

| Where | What it shows |
|---|---|
| Log, warning, at the alarm | `no progress service=<time or ssh> age=<ms> ms: reset if it lasts` |
| Log, warning, once per reason, while the reset must wait | `alarm <time or ssh>: the reset waits: <reason>` |
| Log, warning, before the application stops | `alarm <time or ssh>: it lasts, so the device resets` |
| Log of the next start | `last restart alarm <time or ssh> <uptime in ms> in a row=<n> limit=<n>` |
| Status item `device.last_fault` after the restart | `restart alarm <time or ssh> <uptime in ms>` |

The reset waits while one of these holds:

- An operator has stopped the application, or a stop runs or waits. An application also stays stopped when a planned
  reset did not happen; start it again, or restart the device.
- An update runs (unless it hangs), a new image is on trial, or an installed update waits for its restart.
- The state of the update cannot be read, or the update agent did not start, so nobody knows whether the image is on
  trial. While that lasts, the device never resets after an alarm, and an operator has to restart it.
- Network settings are being saved.
- The startup of the application has not ended, or the supervisor has latched a fault and resets the device itself.

A save of the web configuration, an SFTP transfer and a change of an account do not hold it back. An application in fault
does not either, and the restart starts it again.

Lines still queued for a remote syslog server that the application set up ([logging contract](../logging-contract.md))
are lost at this reset.

The reset does not count towards safe mode. When no successful boot came before it, it uses up one of the
[restarts in a row](#health-supervision) of `crux_app_restart()` that do not count. After a restart that no operator
asked for, after a fault, and when the start cannot tell, the device waits until it has run for 24 hours. A hang that
comes back therefore causes about one reset a day. The reasons are in
[specification section 4.3](design/framework-spec.md#43-runtime-supervision).

## Accounts and roles

Each account has one role, and a role is a name with an exact list of permissions. The framework has one role,
`administrator`, which the first account gets. It holds every [published permission](#published-permissions), whatever the
image contains. The product adds its own roles; the framework adds no permission to them.

### Published permissions

| Permission | What it allows |
|---|---|
| `access.manage` | Accounts, factory reset, the settings of the [log files](#log-files), the crash records. A role of a product cannot have it |
| `app.read` | Commands of the product that only show something |
| `app.write` | Commands of the product that change something |
| `config.save` | Saving the configuration, so that a changed value stays after a restart |
| `events.read` | Reading the security events through the [security event service](../security-event-contract.md) |
| `file.read` | Reading the [file area](#file-area) |
| `file.write` | Writing and removing files there |
| `log.read` | Reading the [log files](#log-files), which hold account names and network addresses |
| `network.read` | `network show` |
| `network.write` | `network set`, `network recover` |
| `status.read` | The status items and the log status |
| `system.reboot` | Restart, the recovery commands, and stopping and starting the application |
| `tls.manage` | Reading and replacing the [certificate](../tls-certificate.md) of HTTPS through its service |
| `update.install` | Installing, confirming, acknowledging and cancelling an update |
| `update.read` | `update status` |

Every signed-in user has `access.self`, for the own password and session. Nobody can have `network.private` and
`log.private`, which would open stored values to the configuration routes.

### Roles of a product

With `CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES=y` (Experimental) the product defines the constant `crux_app_access`. Without the
definition the image does not link. The application template has the role `viewer` as an example
(`templates/product/app/src/app.c`). A table with a permission of the product:

```c
#include <crux/app_management.h>

static const char *const observer[] = {"status.read", "app.read"};
static const char *const service[] = {"status.read", "app.read", "product.calibration", "config.save"};
static const crux_access_role_t roles[] = {
    {.name = "Observer", .permissions = observer, .permission_count = 2},
    {.name = "Service", .permissions = service, .permission_count = 4},
};
static const char *const own[] = {"product.calibration"};

const crux_app_access_t crux_app_access = {
    .roles = roles, .role_count = 2, .permissions = own, .permission_count = 1};
```

A parameter with `product.calibration` as its write permission can then be changed by `Service` and by the administrator. Without
`config.save`, `Service` could change the value and not save it. `config.save` saves the whole configuration, not one value.

A permission of the product starts with `product.`, and one error refuses the whole table
([A table that is refused](#a-table-that-is-refused)). The comment of `crux_app_access_t` in
`<crux/app_management.h>` has the rules and limits of a table.

- **Where a permission of the product works.** In a status item or a parameter. The declaration of a command takes `app.read` or
  `app.write` only. To restrict one command further, its handler calls `crux_access_check()`; the command stays visible in
  `help`, and a forgotten check leaves it open to every role with `app.write`.
- **What the log says.** Each start logs `roles: administrator only` or `roles: administrator and N of the product`. An image
  that has a table and not the option logs the first line.
- **A new permission in a later Crux.** The administrator gets it with the update. A role of the product gets it when the
  product names it.

*Label:* roles with exact permission lists are *standard* role-based access control. The constant behind a build option is
*project-specific*.

### A table that is refused

The device starts with the administrator only, and the declared permissions are gone too. The administrator can log in and install a
corrected image. No account with a role of the product can log in.

- The log says which check refused it. Run each table once on `native_sim` to see the line before a release.
  - The framework: `product roles refused: REASON (role N, permission M)`, counted from 1, 0 for none.
  - Access, which checks the table again when it starts: `access refused the product roles: administrator only`, without a
    reason. The line `roles: administrator and N of the product` comes before it and is then not true.
- With health supervision, `device.health.access` is `degraded`. An application with Access as a start prerequisite is held.
  The [health check](#health-check-of-a-new-image) does not confirm the image, and the bootloader returns to the previous
  one. Without a confirmed previous image, or when that image fails its verification twice, there is no return: the refused
  image keeps running, unconfirmed.
- `update confirm` by hand still confirms the image. The device then has the administrator only until a corrected image is
  installed.
- Without health supervision, the log line is the only sign.

### Accounts whose role is not in the table

An account stores the name of its role. When the image has no role of that name, the login is refused and leaves a security
event. `account list` still shows the account, and `account role <user> <role>` repairs it. The start does not say how many accounts
this concerns: use `account list` after an update that changes the table.

- **Renaming a role.** Keep the old name beside the new one for one release, move the accounts, then remove it.
- **Old names.** Never give an old name to a role with more permissions: stored accounts would get them.
- **The role `read-only`.** The framework does not have it. A product with stored accounts of that role defines it with
  `status.read`, `file.read`, `app.read`, `network.read` and `update.read`.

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
  reboot, network or file route on the web. SSH and SFTP need an image of their own on the Wolf profile, or the
  Experimental profile that has both ([SSH and SFTP](#ssh-and-sftp)).
- The resolved configuration offers TLS 1.2 and TLS 1.3 with ECDHE and authenticated encryption only; the
  `base-tls-policy` check of CI checks it (criterion 39).
- No fragment of this repository names a Crux Thread, Sync or Queue symbol; the Crux services select them.
- The group `crux-secure-management` is switched on only in the runners and workspaces that build the base image or its
  scenarios, never in `west.yml` ([dependencies](dependencies.md)).

## Network address

An operator can change the IPv4 address of the device on the command line. `CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS`
connects [Crux's network settings service](../network-settings-service.md). It is on by default in an image that has all of:

- `CONFIG_CRUX_NETWORK_SETTINGS=y`, the one symbol that the product adds; its worker then runs at priority 11 by default,
  in the [device management band](design/framework-spec.md#74-priority-bands-reference-configuration);
- health supervision and Crux Access;
- a Settings File selection of Crux Configuration, because without one nothing can be saved;
- a static address through `CONFIG_NET_CONFIG_SETTINGS`, with no IPv4 autoconfiguration, and with no DHCP client unless
  [DHCP is a choice](#dhcp).

The base image and the template's reference board files have no Settings File selection, so they do not have the feature. The board image [`tests/board_images/network_settings`](../../tests/board_images/network_settings/README.md) adds it to the base image, with the volume on the microSD card.

| Command | What it does | Permission | Channels |
|---|---|---|---|
| `network show` | Shows the running and the saved address, and whether a restart is needed | `network.read` | serial, SSH |
| `network set <address>/<prefix length> [<gateway>]` | Saves an address for the next restart | `network.write` | serial, SSH |
| `network set dhcp` | Saves DHCP for the next restart, in an image that offers it | `network.write` | serial, SSH |
| `network recover` | Ignores the saved choice from the next restart | `network.write` | serial |

The administrator has both permissions ([roles](#accounts-and-roles)).

**The default address** is `CONFIG_NET_CONFIG_MY_IPV4_ADDR`, `_NETMASK` and `_GW`. At each start, also in safe mode, the
framework applies the saved address or the default one, before the application's `init` and before any listener opens.
From the start of the kernel until then the device has the default address. In an image with [DHCP](#dhcp), DHCP messages may
leave the port in that time, also when a static address is chosen, and a lease may replace the default address until the
framework stops the client.

| At the start | Applied address | Health of the network service |
|---|---|---|
| A saved set that is whole and valid | The saved one | Not changed |
| DHCP is saved | None until a server gives one | Degraded while there is no lease |
| Nothing saved, or `network recover` ran | The default one | Not changed |
| The saved set is damaged, incomplete, not readable, or refused by the interface | The default one; the log says why | Degraded |
| No default interface, or it refuses the default address too | None; the log says `no address applied` | Failed |
| The storage or Access did not start, in an image with DHCP or a [second port](#second-network-port) | The default one, whatever is saved; the log says `no saved settings could be read` | Degraded |
| The defaults are not a usable address | None: the service stays off, the address of Zephyr stays, and no DHCP client runs | Failed |
| The service or its worker does not start | As above; no change can be saved | At least degraded |

The device starts in every case. A product that selects the network as a start prerequisite holds its application while the
network is not healthy, as with a link that is down ([section 4.7](design/framework-spec.md#47-service-health-and-required-services)).

**The ways back.** `network set` with a good address replaces a damaged set. `network recover` returns to the default
address when the saved one is valid and wrong for the network; it does not repair a damaged value. A
[factory reset](#factory-reset) removes the saved address with every other setting.

### DHCP

A product offers DHCP beside a static address with `CONFIG_NET_DHCPV4=y` and `CONFIG_CRUX_NETWORK_SETTINGS_DHCP=y`. The default
stays static, and the operator chooses with `network set dhcp`. After that restart:

- the application starts at once, without an address. The client keeps asking, and the device takes no other address by itself;
- the log names each address that a server gives, and says once when it is gone. `network show` has the state of the lease;
- HTTPS management listens on every address (`0.0.0.0`), because the address comes later and can change. In an image with more
  than one interface it then also answers on the others, except on a [second network port](#second-network-port);
- `network recover` on the serial console returns to the default address.

The build refuses DHCP together with the network as a start prerequisite (`CONFIG_CRUX_FRAMEWORK_PREREQUISITE_NETWORK`): without a
server the application would never start. It does not refuse time synchronisation as a start prerequisite, because DHCP changes
nothing at the start: the first query comes 5 s after that service starts, later than the check of the prerequisites, so the
application is held with a static address too. An operator can start it with `application start` once `device.health.time`
is `healthy`. Decisions, limits and what a server may set are in
[the service's document](../network-settings-service.md#dhcp).

### Second network port

A product with a second network interface gives it an address of its own with `CONFIG_CRUX_NETWORK_SETTINGS_SECOND=y`,
`CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_ADDRESS`, `_NETMASK` (default `255.255.255.0`) and a devicetree node:

```dts
/ {
    chosen {
        crux,network-port2 = &enet2;
    };
};
```

The operator changes it with `network set port2 <address>/<prefix length>`, `network set port2 dhcp` in an image with
[DHCP](#dhcp), and `network recover port2`. The port has no gateway, the device does no IP unicast forwarding between the two ports, and their networks must differ;
the build refuses two defaults in one network. A host outside both networks is reached through the gateway of the first port, with
[limits](../network-settings-service.md#second-interface-router) while that port waits for a DHCP lease or has no gateway. The rules are in [the service's document](../network-settings-service.md#second-interface).

**Choose a default network for port 2 that no DHCP server at your sites gives to port 1**, so not a common one such as
`192.168.1.0/24`. With DHCP on port 1 and a static address on port 2, port 1 gives up a lease in port 2's network, also while port
2 is unplugged. With management on the first port only, the serial console is then the only way in
([details](../network-settings-service.md#second-interface)).

- **Management stays on the first port.** The device drops every connection to the ports of HTTPS management and SSH that comes in
  on the second one, whatever address it names. `CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_MANAGEMENT=y` allows both there; HTTPS
  management then listens on every address. The filter covers these two TCP ports only: a listener of the application answers on both
  ports unless the application binds it to one address. A VLAN on the second port is an interface of its own, which the filter does
  not cover.
- **The filter is a rule of Zephyr's packet filter** ([the service's document](../network-settings-service.md#second-interface)). An application with rules of its own
  adds them with `npf_insert_local_in_recv_rule()`, not with the append call.
- **Health and start.** The network's health is the first port's alone, so an unplugged second port never holds the application. The log names
  the second port's address, its leases and its faults in lines that start with `port 2`.
- **The first port must be Zephyr's default interface.** Otherwise it gets no address, and the log says so. See
  [Zephyr's interfaces](../network-settings-service.md#second-interface).

### Listeners and limits

**The listeners.** With a static address, HTTPS management listens on the applied address only. The build refuses a `CONFIG_CRUX_WEB_BIND_ADDRESS`
that is not the default address, and a `CONFIG_CRUX_SSH_BIND_ADDRESS` that is not empty: SSH listens on every address, so it
follows a change.

Limits:

- The certificate of HTTPS management names the default address. After a change, or with DHCP, a client that connects by address reports a
  name that does not match.
- There is no web route for the network settings, and they cover two interfaces at most.
- The five stored values take five of the 32 places of the parameter table, so the application has 27. A
  [second network port](#second-network-port) takes one more, and the [log files](#log-files) two.
- A save that is asked for while a restart already stops the application is not waited for. The next start then uses the default
  address, or the old set, and never a mix of two.

## Serial command line

The serial command line (`CRUX_FRAMEWORK_CLI_SERIAL`) runs on the UART of the alias `crux-serial0` and asks
for an Access login first. With no account, `!setup` creates the first account, and it is refused once an account
exists. A session has the built-in commands of Crux: `help`, `logout` and `passwd`, and for a session with
`access.manage` `account list`, `account create`, `account remove`, `account role`, `account password` and `account key`
([account commands](../cli-contract.md#account-commands)). After login, the framework adds these commands (`framework/compose/supervision_start.c`, and `framework/src/log_file_commands.c` for `log`), which
`CRUX_FRAMEWORK_SUPERVISION_CLI` leaves out when it is off:

| Command | What it does | Permission |
|---|---|---|
| `status` | Shows the status items | the status read permission |
| `application stop`, `application start` | Stop the application, or start a stopped or held one | `system.reboot` |
| `reboot` | Restarts the device | the permission of Crux Reboot |
| `recovery clear`, `recovery exit` | Set the boot counter to zero; leave safe mode and restart | the permission of Crux Reboot |
| `factory reset` | [Factory reset](#factory-reset) | `access.manage` |
| `test fault` | Causes a fatal error to test the [reset](#health-supervision), in a development image with `CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND` only | `system.reboot` |
| `log status`, `log file ...` | Show and set the [log files](#log-files), in an image that has them | the status read permission; `access.manage` |
| `crash list`, `crash clear` | Show and remove the [stored crash records](crash-dump.md#store-the-record-as-files), in an image that has them | `access.manage` |

A module of a product adds its own commands with one record at build time
([how to add one](../../templates/product/README.md#add-a-command), rules in
[specification section 3.2](design/framework-spec.md#32-context)). The base image has no application and so no such command.

## Factory reset

`factory reset` returns a device to first-account setup.
It needs a session with `access.manage` on the serial console; no unauthenticated command erases the device. So it
does not recover a device whose administrator password is lost: that needs the
[reset input](#factory-reset-by-a-physical-input), or device preparation.
The command answers `restart requested`. The reset then runs before the restart, and only the log says how it ended:
`factory reset done result=0` or `factory reset failed, repeat it result=...`. After a successful reset, type
`!setup` at the login prompt.

It removes every entry below the application data root, below the [file area](#file-area) (after it stops SSH,
which ends every SSH and SFTP session), below the [log files](#log-files)' directory (after it stops the file log) and
below that of the [stored crash records](crash-dump.md#store-the-record-as-files) (after it stops their store),
in every image with Access, then the settings file, and then erases the accounts.
It also empties the [directories of older images](#migration-notes).
Before that it overwrites what the image keeps in RAM over a reset: the last log lines and the
[crash record](crash-dump.md).
The address of the device goes back to [the default one](#network-address).
Before it removes anything it waits for a save that is running, saves the changes that nobody had saved, and ends
saving until the restart; the settings file that it then removes holds them. Open console and
HTTPS sessions stay, but a change or a save in them writes no setting.
It keeps the device identity: the TLS key, the certificate and the SSH host key. Removing a file does not erase
its blocks; the erase method is a product decision ([specification section 5.3](design/framework-spec.md#53-storage-or-access-failure-and-factory-reset-d15)).

| Case | What happens | What to do |
|---|---|---|
| The session has no `access.manage` | The command is hidden and unknown | Log in as an administrator |
| The restart is refused (`restart refused: ...`, for example while application startup has not ended or an update runs), or fails before the reset call | Nothing is removed; the log says `factory reset withdrawn` when the restart was accepted and then did not happen | Repeat it |
| A restart is already being carried out, or the reboot thread does not take the request within 3 seconds (`factory reset not taken: ...`) | This request removes nothing. The restart goes on as it was requested: an ordinary one removes nothing, and a factory reset accepted before this request still runs | When the device is back, repeat it unless an earlier factory reset removed the data |
| An ordinary restart was requested and has not begun | The factory reset joins it: that restart removes the data | Nothing |
| The reset call itself returns (not expected on a target) | The factory reset has already run: after `factory reset done` the data is gone, after `factory reset failed` some or all of it may remain. The device does not restart, and until it does, no setting can be shown, changed or saved, and SSH stays stopped | Reset the device; repeat the factory reset if the log says that it failed |
| The application's stop returned an error, or nothing stopped it | Nothing is removed; the log says `application not stopped, nothing removed; see safe mode`; the device restarts | Repeat it; if it is refused again, use safe mode (below) |
| Running saves do not end within 10 seconds in all (5 seconds for one), or a changed setting cannot be saved | Nothing is removed (`a save could not be ended`); the device restarts. Some or all of the changes that nobody had saved may now be saved: the factory reset saves them in the order of the configuration table and stops at the first failure. The others are lost. The log lines and the crash record in RAM are gone already | Repeat it |
| The settings store did not become ready at the start (`configuration saving not ready`) | No setting can be saved in this boot, so the factory reset goes on without the save | Nothing |
| An update has hung, in an image with the [update commands](#update-commands) (`an update hangs, nothing was removed`) | Nothing is removed; the device restarts | Repeat it after the restart |
| SSH does not stop, or is still starting | Nothing is removed (`ssh did not stop`) | Repeat it |
| The file log does not stop: a write does not end within 5 seconds, for example because the volume hangs, or an operator is changing or clearing the log files (`the file log did not stop, nothing was removed`) | Nothing is removed; the device restarts. When the volume hangs, the watchdog can reset the device first, and that reset counts towards safe mode | Repeat it after the restart |
| A crash record is being stored and a write does not end within 5 seconds, or an operator is showing or clearing the records (`crash record store not stopped, nothing was removed`) | Nothing is removed; the device restarts | Repeat it after the restart |
| The log lines or the crash record in RAM cannot be overwritten (`... in RAM not erased, cut the power`) | Everything else is removed, and the factory reset ends as failed | Cut the power, which clears RAM. When the message comes back, the memory or its driver is at fault |
| An entry or the settings file cannot be removed, a directory cannot be read (for example a file named `update`), or a path is 256 bytes or longer | The reset fails before the accounts are erased; some data may already be gone | Repeat it; if it fails again, the volume needs repair or preparation |
| A directory holds more than 1024 entries, files and directories together | The reset removes 1024 and fails before the accounts are erased | Repeat it; each repeat removes the next 1024 |
| The account erase fails, or power is lost during it | Accounts can come back | Repeat it until it ends with `result=0` |
| The reset takes longer than the reboot thread's watchdog allows (many files on FatFs can; not measured). The limit is one for all eight directories, so a device that also has files of an older image needs longer | The watchdog resets the device, and that reset counts towards safe mode | Repeat it |

**Way out through safe mode.** Safe mode does not run the application, so its stop cannot fail there.
The device enters safe mode after `CONFIG_CRUX_FRAMEWORK_SAFE_MODE_THRESHOLD` (default 3) consecutive fault resets,
and a failed stop is one.
The boot counter is kept in the retained region (devicetree node label `crux_framework_retained`), so this way out
needs that region, and no power cycle between the attempts: without the region the counter lasts one boot, and a power
cycle clears it.

1. Log in and type `application stop`. Do it before the device has run for `CONFIG_CRUX_FRAMEWORK_STABLE_PERIOD_S`
   (default 300 s), which clears the boot counter. A stop that fails restarts the device; if a stop
   succeeds, go to step 3 without the safe mode.
2. Repeat step 1 until `status` shows `device.safe_mode` set, or the log says `safe mode=yes`.
3. Type `factory reset`. After a reset from safe mode, the device boots in safe mode again.
4. Type `!setup`, log in, and type `recovery exit` (only needed in safe mode).

### Factory reset by a physical input

`CONFIG_CRUX_FRAMEWORK_RESET_INPUT` (Experimental, off by default, not in the base image) lets a person at the device
start the factory reset without a login, with a button, a key switch or two bridged terminals of the product. It
removes what the command removes and keeps the device identity.

> **Whoever reaches the input while the device starts can erase it.** Put the input where only the people who may do
> that can reach it. Removing files does not erase the medium.

The build needs Access, health supervision, a volume that is kept (`CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP`) and a flash
partition with the devicetree label `crux_framework_reset_record`, of at least two erase pages of one size, aligned to
them, blank and outside the volume. The build checks the options, that the partition exists and that it overlaps no
other partition of its partition table, nor that of the volume. It does not check the erase pages or that the partition
is blank; wrong erase pages leave the volume unmounted at every start, and so can other content in the partition. The
same partition belongs in the devicetree of every image of that device, also the one that prepares it ([specification
section 5.7](design/framework-spec.md#57-reset-record)).

The product gives the input and the indicator before the start; the declarations in
`framework/include/crux/framework.h` say what the two functions must do:

```c
static const crux_framework_reset_input_t input = {button_active, indicator_show, NULL};

(void)crux_framework_reset_input_set(&input);
(void)crux_framework_start(&app);
```

What the person does:

1. Hold the input and switch the device on.
2. Release it when the indicator says so, after `CONFIG_CRUX_FRAMEWORK_RESET_INPUT_HOLD_S` (default 10 s), within 5 s.
   Released earlier or later, nothing changes and the device starts normally.
3. Wait until the device restarts. Do not remove the power.
4. Type `!setup` on the serial console and make the first account. It cannot be made over the network.

| Case | What happens | What to do |
|---|---|---|
| Power is lost before the accounts are erased | The old accounts still work, some data is gone | Repeat it |
| The credential store is not usable, and the image needs a prepared identity (`CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY`) | Nothing is removed (`the credential store is not usable`) | Restart; prepare the device again if it stays |
| The credential store is not usable, in another image | The whole store is erased, the device identity too, and the device makes a new one | Tell the clients about the new certificate |
| The volume does not mount | Nothing is removed (`the volume is not usable`) | Restart; prepare the device again if it stays |
| Something cannot be removed or overwritten | The reset ends as failed and the device restarts | Repeat it |
| The erase takes longer than the deadline of the storage step (`CONFIG_CRUX_FRAMEWORK_DEADLINE_MANAGEMENT_MS`) | The watchdog resets the device; the old accounts still work | Repeat it: each one removes more |
| The reset record is damaged (`reset record damaged, service needed`) | The input is ignored and the volume stays unmounted: no login, no web management | Restart once. If it stays, service has to repair the partition |

The next start says once how the reset ended, in the serial log (`last operation: reset 3 by input done`) and as the
security event `device.reset_reported`; the status item `device.reset` keeps showing it. The command
`factory reset` writes the same record on a device with the partition.

## Directories on the volume

The names are fixed. An area is what SFTP and the commands show; its name is the name of its directory.

| Directory | Content | Area |
|---|---|---|
| `update` | Uploaded files, such as an update image ([file area](#file-area)) | `update`, to read and write |
| `log` | [Log files](#log-files) | `log`, to read |
| `crash` | [Stored crash records](crash-dump.md#store-the-record-as-files) | `crash`, to read |
| `state` | The data root of the application | none |
| `secure-a`, `secure-b` | The two copies of the credential store | none |

An image with these names does not read what an older image left under the earlier names
([Migration notes](#migration-notes)).

## File area

`CONFIG_CRUX_FRAMEWORK_FILE_AREA` starts the Crux File service with the area `update`, on the directory `update` of the
framework's volume (`framework/compose/file_area_start.c`), in an image with [log files](#log-files) the read-only
area `log`, and in one with [stored crash records](crash-dump.md#store-the-record-as-files) the read-only area
`crash`. This section is about `update`. An image that serves SFTP or has the
[update commands](#update-commands) always has it. Another image may turn it on for commands of the product that read and write files; it needs `CONFIG_CRUX_FILE_SERVICE`, and the
product does not call `crux_file_service_start()` itself.

- **Start.** With SFTP the `ssh` step starts the area. Without SFTP, and in every image with the
  [update commands](#update-commands), the step `file area` starts it before the command line, also in safe mode; with
  SFTP, SSH then stays off when the area did not start. A refused start leaves the device running without the area. With health supervision, a
  start that passes its deadline resets the device, as at every other step with a deadline:
  `CONFIG_CRUX_FRAMEWORK_DEADLINE_MANAGEMENT_MS` in the step `file area`, `CONFIG_CRUX_FRAMEWORK_DEADLINE_SSH_MS` in
  the step `ssh` (default 60 s each). In the step `file area`, a start that hangs at every boot therefore keeps the serial console out of reach,
  as a hang of the step `storage access` does.
- **Medium.** On a volume that keeps its data (`CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP`), an upload that the area
  acknowledged survives a restart, and a volume that does not mount is not formatted: the steps `storage access` and
  `file area` fail, and nobody can log in
  ([specification, section 5.4](design/framework-spec.md#54-storage-and-configuration)). Such a volume is a
  partition beside the image slots, on LittleFS or on Reliance Edge
  ([File contract](../file-contract.md#reliance-edge-on-a-flash-disk-partition)).
- **State after the start.** `phase file area ok`, or a started SSH server, does not prove that the area is usable. When
  the directory could not be bound, the log says so and every operation on the area answers
  `CRUX_FILE_SERVICE_ERR_NOT_READY`. When it was bound but the start could not list or clean it, every operation answers
  `CRUX_FILE_SERVICE_ERR_IO`. Both last until the next reset, whose start tries again. The File service has no public
  call that shows this at the start, so the framework lists the directory once more itself: when that fails, the log
  says `file area not listed result=N: it may not work until a restart`, with a `crux_file_result_t`
  (1 when the listing did not end within 1056 entries, the most that the area can hold). A failure that this second
  listing does not meet has no log line: a clean-up that failed, an error that has gone, or a bound directory that is
  not ready.
- **Roles.** A role with `file.read` reads the area and one with `file.write` writes it. The administrator has both
  ([roles](#accounts-and-roles)).
- **Limits.** `CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES` (default 4 MiB),
  `CONFIG_CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES` (default 2 MiB) and `CONFIG_CRUX_FRAMEWORK_SFTP_MAX_ENTRIES`
  (default 16 files), with or without SFTP.

A [factory reset](#factory-reset) empties the area. It does not wait for a product command that uses the area on an open
console session: such a command can leave a file there or make the reset fail.

## Log files

`CONFIG_CRUX_FRAMEWORK_LOG_FILE` (Experimental) keeps the log of the image in files on the framework's volume, so that
an operator can read after a restart what happened before it. The [logging contract](../logging-contract.md#file-log)
says what a file holds, when lines are written and what can be lost. This section is about the framework's part.

- **When it is on.** By default, when the image keeps its volume (`CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP`), saves settings
  to storage and uses deferred logging with Zephyr's log thread. There the files, and the setting that turns them
  off, survive a restart. Any other image with health supervision and Access can set `CONFIG_CRUX_LOG_FILE=y`; a product
  that wants no log files sets `CONFIG_CRUX_LOG_FILE=n`. On a RAM disk, such as the base image's, every reset removes the
  files, and the default limits below do not fit its 512 KiB.
- **Size.** At most `CONFIG_CRUX_LOG_FILE_FILES` times `CONFIG_CRUX_LOG_FILE_FILE_BYTES` (512 KiB by default), in the
  directory `log`, with each file rounded up to the volume's allocation unit. At each start the framework adds this
  to the limits of the application data root and of the file area and to
  `CONFIG_CRUX_FRAMEWORK_STORAGE_RESERVE_BYTES` (256 KiB, not measured) for accounts and settings. If the volume is
  smaller than the sum, the file log stays off and the log says `file log off: volume too small`.
- **First line of a start.** The boot counter, the image version, the start of the Crux and application commits, and the
  reset cause.
- **Last lines before a reset.** With the devicetree node `crux_log_file_kept` the lines that were not in a file yet stay
  in RAM, and the next start writes them first ([rules](../logging-contract.md#lines-that-a-reset-keeps)). No board has
  run it. With `CONFIG_CRUX_LOG_FILE=y` and `CONFIG_CRUX_FRAMEWORK_LOG_FILE=n` the product runs the file log, and a factory
  reset does not erase these lines: the product calls `crux_log_file_stop()` and `crux_log_file_erase_kept()` itself.
- **Safe mode.** The file log runs there too.
- **Restart.** A planned restart waits up to 500 ms for the last lines. A reset by the watchdog or a fatal error does not.

| Command | What it does | Permission | Channels |
|---|---|---|---|
| `log status` | Shows the state, the last error, the level, the messages written and dropped, how full the queue is, and the limits of the files. It never waits for the volume, so it does not show what the files take now | the status read permission | serial, SSH |
| `log file on`, `log file off` | Turns the file log on or off, and saves it | `access.manage` | serial, SSH |
| `log file level <error\|warn\|info\|debug>` | Sets the least severe level for the files (default `info`), and saves it. The console keeps its own | `access.manage` | serial, SSH |
| `log file clear` | Removes the log files, and the [lines that a reset keeps](../logging-contract.md#lines-that-a-reset-keeps) in RAM. Lines that still wait to be written stay, and go into the next files. A file that a reader holds open stays, and the answer counts it. One command removes 64 files at most and says when more are left | `access.manage` | serial, SSH |

`log file on`, `off`, `level` and `clear` use the volume and wait for as long as it hangs.

Each change leaves a security event, `log.setting_changed` or `log.files_cleared`, with the user. When the answer is
`changed, but not saved`, the change lasts until the restart. The image must save settings for a change to survive;
otherwise the file log starts with its defaults. The two settings, `log.file.enabled` and `log.file.level`, take two of the
places for the parameters that an application registers (`<crux/app_management.h>`).

**Turning the record off.** `log file off` is the opt-out from the record in files:

- Only a role with `access.manage` can do it. For any other user the command is unknown, and the configuration commands
  do not show the setting.
- The files end with the line `file log off requested user=<name>` when it can be written. Before it stops the file
  log, the framework waits up to 500 ms for that. When the volume takes longer, a write that already runs can still
  bring it. Otherwise the line waits in RAM like the lines below. That is also so when a reader holds the newest file
  open, or when a write to the file fails. When the sync or the close after the write fails, the line is counted as
  dropped and the next `log file on` does not write it, although it can be in the file. With the level `error` for the
  files it is not written at all.
- Messages logged while the file log is off wait in RAM, as far as the queue holds them
  (`CONFIG_CRUX_LOG_FILE_QUEUE_BYTES`); when it is full, new ones are dropped and counted. The next `log file on` writes
  them, also after `log file clear`. A restart loses them, except
  [lines that a reset keeps](../logging-contract.md#lines-that-a-reset-keeps). `log status` shows how full the queue is. After `log file
  clear` with the file log off, no line is kept over a reset until the next `log file on` or restart. A restart then
  loses them all, and only the outputs outside the files, below, can still show who turned the file log off.
- Every start with the setting off logs `file log off: turned off`. When the file log could not run anyway, the start
  logs that reason instead: `storage not available` or `volume too small`.
- It covers the files only. Security events still go to the RAM ring, to the console log, and to a
  [remote syslog server](../logging-contract.md#remote-syslog) or an
  [event store](../security-event-contract.md#file-store) that the product adds. The framework starts neither, so an
  opt-out from them is the product's.
- `log file level` takes security events out of the files too: `warn` those that succeeded, `error` all of them.

**How long lines are kept.** The limit is a size and not a time: a new file replaces the oldest one. `log file off`
removes nothing. `log file clear` and a factory reset remove the files.

*Label:* a record of the stop, written before the stop, is *standard* practice: Linux's audit daemon ends its log with
`AUDIT_DAEMON_END` ([event description](https://people.redhat.com/sgrubb/audit/system-lifecycle.txt)). The name in the
line, the time limit and the level are *project-specific*. The opt-out supports point (2)(l) of Annex I Part I of the EU
Cyber Resilience Act ([mapping](design/framework-spec.md#65-cra-annex-i-traceability)), an engineering mapping and not a
legal conclusion.

**Who may read the files.** In an image with the [file area](#file-area), the area `log` serves them, over SFTP and to
the product's commands, to a role with `log.read`. The administrator has it. Give it to a [role of the product](#roles-of-a-product)
with care, because the log can hold more than the status shows. Nobody can write the area. Without the file area the framework
has no command that shows or sends the content of the files.

**What to keep in mind.** The files are not encrypted, and nothing detects a change in them. They hold account names and
network addresses, and whatever the product logs: see [what must not be logged](../logging-contract.md#what-must-not-be-logged).
They are not the audit record.

| The status or the log says | Meaning | What to do |
|---|---|---|
| `off, storage not available` | The volume or its log directory could not be used at this start, or access control did not start. The data can still be good. The log lines before it say which part failed | Restart the device first. Repair or prepare the volume only if it stays: preparing deletes the data |
| `off, volume too small` | The limits do not fit | Build with smaller limits or a larger volume |
| `last error: volume full` | Other data fills the volume | Free space; the file log goes on by itself within a minute |
| `last error: a log file is in use` | A reader holds a file that the file log needs | Close the reader; the file log goes on by itself |
| `last progress` above about 60 s | A call to the volume hangs. The console output goes on. In an image with an application the watchdog normally resets the device within about 30 s of the hang, because the framework's storage worker waits for the same volume | Without an application, restart the device |
| `its settings could not be read` | A saved setting is not readable, so the file log uses its default: on, also when an operator had turned it off, or level `info` | Set it again |

## SSH and SFTP

`CONFIG_CRUX_FRAMEWORK_SSH` (on by default when Crux's `CONFIG_CRUX_SSH` is on) adds SSH and SFTP. On the Wolf
profile an image with SSH has no web management. Beside Mbed TLS it has web management too (Experimental, see the
last point below). wolfSSL and wolfSSH are GPL-3.0-or-later or commercial, and so is wolfPSA, which is linked on the
Wolf profile only. A product builds it as [the template says](../../templates/product/README.md#serve-ssh-and-sftp).

- **Start.** The `ssh` step follows the command line step: with SFTP it starts the [file area](#file-area), unless an
  earlier step did, and then the server on `CONFIG_CRUX_SSH_PORT` (default 22); the other settings are the `CONFIG_CRUX_SSH_*` symbols
  (`framework/compose/ssh_start.c`). It also starts in safe mode. A refused start logs
  `ssh start refused at ...` and leaves the device running without SSH. The SSH threads have no task watchdog
  channel: a server or a connection that makes no progress for 60 s raises an [alarm](#alarm-without-a-reset). It resets the
  device only with the [reset after a lasting alarm](#reset-after-a-lasting-alarm).
- **Host key.** The device's, from the credential store, made at the first start; the log shows its public
  fingerprint. A factory reset keeps it.
- **Device identity.** A boot that enters safe mode because a required identity is missing or not established also
  leaves SSH off. That option (`CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY`) needs web management, so an image
  with both is on the profile of the next point.
- **SSH beside web management.** Experimental, on Mbed TLS with wolfCrypt for SSH ([ADR-0034](../decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)).
  Its first start makes an ECDSA P-256 host key, where the Wolf profile makes Ed25519. The build option
  `-DFILE_SUFFIX=web_ssh` of the application template selects it, with sizes for the
  [shared key slots and the heaps](../../templates/product/README.md#https-and-ssh-in-one-image).
- **Commands.** An SSH session has the built-in commands of Crux and, with [network settings](#network-address), `network show` and `network set`. Of the framework's own commands, only
  those of the [log files](#log-files) and of the [stored crash records](crash-dump.md#store-the-record-as-files)
  (`crash list`, `crash clear`) run over SSH. A product command runs over SSH only with `CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH`.
- **Files.** SFTP serves the [file area](#file-area), with its roles and limits, and to read the [log files](#log-files)
  (area `log`) and the stored crash records (area `crash`, for `access.manage` only). An area has no subdirectories over
  SFTP, and a path of 256 bytes or more ends the connection ([SFTP design](../sftp-design.md)).

On `native_sim`, `tests/framework/ssh` runs SSH on the Wolf profile, and `scripts/test-template-web-ssh.sh` runs SSH
beside web management; no CI job runs either. Status:
[readiness table](../component-readiness.md#readiness-table).

## Update commands

`CONFIG_CRUX_FRAMEWORK_UPDATE` (Experimental, off by default, not in the base image) gives an image the
[update commands](../update-agent-contract.md#update-commands): an operator installs a signed image from the
[file area](#file-area) and restarts (`framework/src/update_start.c`). The framework then confirms the image after a
[health check](#health-check-of-a-new-image), or an operator confirms it. Without
`CONFIG_CRUX_UPDATE_AGENT_COUNTER`, rollback protection is not enabled and the update agent reads no security counter.

**What the product supplies:**

- the two public keys, through [`<crux/update_agent_key_port.h>`](../update-agent-contract.md#what-a-product-supplies)
- the partitions of both slots and of the attempt record, outside every file system volume
- the boot data region that MCUboot fills, beside the framework's own retained region
- file area limits of at least its largest signed image: the defaults are 2 MiB for a file and 4 MiB for the area
- on `native_sim` only, `CONFIG_CRUX_FRAMEWORK_UPDATE_HEADER_SIZE` and `_LOAD_ADDRESS`; elsewhere they default to what
  Zephyr passes to `imgtool`

**Rule for product code.** It never calls `<crux/update_agent.h>`, and never calls `crux_image_confirm()` or
`crux_image_request_test()`. The agent checks no permission, so such a call would let any user who reaches it change
the firmware. The build refuses it in every framework image with the agent
(`scripts/framework/check_update_callers.py`): it reads every file of the link, prebuilt libraries included, from the
map of GNU ld, and fails with another linker. The check does not see a call through a function of another name, a direct
call of MCUboot or a direct write to flash, so a review still has to. The
[service functions](../update-agent-contract.md#service-functions) are allowed.

For example, to install the signed image `app.signed.bin` from the area `update`: `update apply update app.signed.bin`
([command syntax](../update-agent-contract.md#update-commands)).

**Behaviour:**

- **Start.** The agent starts after the security events and before the command line. With the health check it starts also
  when the device services failed, because it tells whether the image is on trial. When it cannot start, the device
  runs on, the log says so, and the commands answer that the agent is not ready.
- **Roles.** `update status` needs `update.read`, and every other command `update.install`. The administrator has both
  ([roles](#accounts-and-roles)).
- **Outcome.** While an update is on trial, or after one that did not stay, each boot writes a warning to the log and
  records the security event [`update.outcome`](../security-event-contract.md#from-the-update-agent-port), until the
  image is confirmed or `update acknowledge` clears the outcome.
- **Restart.** `reboot` and `factory reset` answer `restart refused: an update is running` while `update apply`,
  `confirm` or `acknowledge` works. The same rule is applied again just before the reset. A refusal there is in the log
  only (`restart refused before the reset: ...`). From that second check to the reset, the update commands answer `busy`.
- **Restart over an update that hangs.** A restart is allowed again when the update has reported no progress for
  `CONFIG_CRUX_FRAMEWORK_UPDATE_STALL_S` (default 60 s, a starting value, not measured). It cuts the update as a power
  loss does, and the running image stays bootable. A factory reset in that state removes nothing, because the stop of SSH would wait for the session of
  the update; the device restarts, and the log asks to repeat it. On the serial console the watchdog of the console
  thread (`CONFIG_CRUX_FRAMEWORK_SERVICE_RELOAD_MS`, default 20 s) resets the device earlier.

**The build stops** when a needed option is missing (it names the option), when
`CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT` is set without this one, when the header size is 0, when the trial deadline is not
longer than the stable period, when time synchronisation is a start prerequisite or a runtime dependency and the health
check is on (its health needs an answer of the time server, so a good image would go back while the server cannot be reached), and when product code calls the agent. For slots on a disk, the driver of the flash disk refuses
[volumes that can cover a partition](../file-contract.md#littlefs-on-a-flash-disk-partition).

**Evidence.** The scenario `tests/framework/update` is for `native_sim`, with a hand model of the bootloader. An operator
installs, confirms and acknowledges a signed image from the serial console. A second image goes back at the trial
deadline, and is confirmed by the framework once it is healthy. The result of the part with the second
image is recorded in the pull request that adds it.
[`tests/board_images/framework_update`](../../tests/board_images/framework_update/README.md) is an example of the product's part for the RT1060-EVKB, build only. No run covers a board, a real bootloader or an
upload over SFTP.

### Health check of a new image

With `CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM` (on by default with the update commands) an image that starts on trial
is confirmed only when it is healthy (`framework/src/update_trial.c`,
[specification section 6.1](design/framework-spec.md#61-update-d7)).

**An image is healthy** when all of these hold at one moment:

- the device state is `operational`
- every start prerequisite of the product is healthy
- web management, the command line, the file area and SSH have started, each where the image has it
- the [roles of the product](#a-table-that-is-refused) were accepted, where the image has them
- the configuration service has started
- the application, where there is one, has run without interruption for `CONFIG_CRUX_FRAMEWORK_STABLE_PERIOD_S`, and no
  stop of it is in progress
- no fault is latched, after which the watchdog resets the device

The product adds its own conditions through its start prerequisites, its runtime dependencies, the result of its `start`
and `crux_app_report_fault()`.

| When | What happens |
| --- | --- |
| The image is healthy | The framework confirms it: `update.confirmed`, with no user |
| An operator uses `update confirm` first | The image is confirmed, and the check ends |
| The image is not healthy `CONFIG_CRUX_FRAMEWORK_UPDATE_TRIAL_DEADLINE_S` after the start of the boot | The log names the first unmet condition, `update.failed` has the subject `not_healthy`, the application stops, and the device resets. The bootloader returns to the previous image |
| The same, before the application stops | The framework reads the whole previous image and checks its SHA-256 and its signature. A check that fails is repeated once, about 10 s after the first check started, so there are at most two in a boot |
| The same, and the image becomes healthy before the reset | It is too late: the image is not confirmed, and the reset follows |
| The image is not healthy in time, but there is no confirmed previous image | The log and the event only: a reset could leave nothing to boot. The check goes on, and a later healthy image is still confirmed |
| The image is not healthy in time, but the previous image cannot be read or does not verify, twice | The same, with one more `update.failed`, subject `previous_image` |
| The image is not healthy in time, but another operation holds the update agent | No reset and no confirmation. The framework tries again every 10 s |
| The device resets before the confirmation, for any reason | The bootloader returns to the previous image, when that one is confirmed. Without one it can be left with nothing to boot |

An image without an application has no stable period and is confirmed as soon as it is operational.

**Limits:**

- A power cut before the confirmation takes back a good update. With an application and the defaults that is at least the
  first 5 minutes.
- The start checks the start prerequisites once and does not wait for them. One that becomes healthy later, such as a
  network link, leaves the application held, and the update goes back at the deadline, unless an operator starts the
  application in time or uses `update confirm`.
- Only the reset at the trial deadline checks the previous image. A restart by an operator, a watchdog reset or a power
  cut does not.
- A check of the previous image that fails once and then passes is followed by the reset. On marginal flash that image
  may fail again when the bootloader checks it, which can leave nothing to start. The failed check leaves only a log
  warning.
- The check of the previous image uses the keys that the running image trusts, and the bootloader uses its own. A release
  that does not trust the key of the previous image does not go back to it at the deadline
  ([trusted keys](../update-agent-contract.md#trusted-keys)).
- While the framework reads the previous image, `update confirm` answers `busy` and a restart is refused. The time for a
  large image is not measured.
- When the network is a start prerequisite or a runtime dependency, an unplugged cable takes back a good update. When it
  is not, an image whose network does not work is confirmed.
- When web management is in the image and its TLS certificate is refused, no new image is healthy. `update confirm` then
  keeps a good one.
- An `update confirm` that hangs before the previous image was checked, or between a failed first check and the repeat,
  keeps the device running: there is no reset at the deadline. When it hangs after the check has passed, the reset follows after `CONFIG_CRUX_FRAMEWORK_UPDATE_STALL_S`. If it still ends before the reset, the device restarts all the same, and the bootloader keeps the confirmed image.
  This restart is the first fault reset of the image, so it does not reach the default safe mode threshold of 3
  (`CONFIG_CRUX_FRAMEWORK_SAFE_MODE_THRESHOLD`).
- A hang before the framework starts its watchdog is not caught, unless the bootloader starts one.
- When the update agent cannot start, the framework does not know whether the image is on trial. It says so in the log and
  neither confirms nor resets.
- The defaults, a stable period of 300 s and a deadline of 900 s, are starting values. Neither they nor the stack use of
  a confirmation on the reboot thread are measured on a board.

To confirm by hand only, as on a bench, turn the option off. An image on trial then runs until the next reset.

## Migration notes

These notes are for a product whose devices run an image with the role `read-only`, or with the directories `app`,
`sftp`, `logs` and `crashes`.

| Directory of an older image | Directory now |
|---|---|
| `sftp`, area `files` | `update`, area `update` |
| `logs` | `log` |
| `crashes` | `crash` |
| `app` | `state` |
| `secure-a`, `secure-b` | the same |

1. **Before the update**, run `account list` and note the accounts with the role `read-only`.
2. **If there are any**, set `CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES=y` in every configuration and define
   `crux_app_access` ([Roles of a product](#roles-of-a-product)) with a role `read-only` that holds `status.read`,
   `file.read`, `app.read`, `network.read` and `update.read`. A copy of the application template made before the
   template had roles has neither the option nor the table. Without the role these accounts cannot log in until
   `account role <user> <role>` gives them another one.
3. **Save the application data first.** The new image uses `state` and neither reads nor moves `app`, so after the
   update the application starts without its earlier data. It also neither reads nor moves `sftp`, `logs` and
   `crashes`. The accounts, the device identity and the settings stay.
4. **Scripts** use the areas `update`, `log` and `crash`.
5. **If the old files must go, update first, then [factory reset](#factory-reset).** The factory reset also erases
   the accounts and the settings. A factory reset in an older image empties only the older directories. After a
   return to such an image it leaves the files in `update`, `log`, `crash` and `state` on the volume.

Until a factory reset, the old files take space and count against no limit. So on a volume sized close to its limits
they can fill it and make an account or settings save fail.

The signed update image also has a new name: `zephyr/boot/sign_image.py` writes `<name>.signed.bin` instead of
`<name>.update.bin`. Update every caller that uses the old name.

## Limits of the image

The board record of the base image covers only boot log lines across resets ([roadmap](roadmap.md#what-has-run-on-a-board)).
It has no update commands, so nothing in it confirms an image; the
[health check of a new image](#health-check-of-a-new-image) comes with them.
Security events do not persist across a reset: the framework does not use Crux's security event file store
([gap C17](design/framework-platform-gaps.md#c17-security-event-persistence)).
