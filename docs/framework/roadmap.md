# Roadmap and status

This page is the status page: what is built, what has run on a board, and what cannot be done yet and why. It
promises no dates and no features. "Not yet possible" does not mean "planned": whether and when any of it is built
here is not decided and not scheduled. The checks of a commit
are the reference when this page and a commit disagree. Terms such as
"owner" and "operator" are in the [glossary](../glossary.md).

## Short version

- Two build configurations are on `main`. `base`: the image with web management, the serial command line, time synchronisation and health supervision, and no
  application. `minimal`: a build check of Crux and Zephyr alone, the first build a new board must pass. Both are
  defined in the [glossary](../glossary.md#framework-and-build-configurations). CI (the GitHub workflows) builds both for the NXP
  RT1060-EVKB Rev B and runs the `native_sim` scenarios of the framework (`tests/framework`); the `Jenkinsfile` at the repository root has a stage for each framework job, and no run of them on a Jenkins server is recorded. CI results change with
  every commit, so this page claims none; look at the checks of the commit you care about.
- **Of the images that `main` builds, only boot log lines of `base` across resets are recorded from a physical board**
  ([what has run on a board](#what-has-run-on-a-board)). The application template's `wolf_ssh` configuration also ran, with no
  published record.
- The framework is part of the Zephyr module `crux` of this repository, and the base image runs it with web management
  over HTTPS on the Mbed TLS profile (Crux Access, the credential store, the status and configuration services and
  a packaged page), the serial command line with its first-account setup, time synchronisation and health
  supervision (watchdog, boot counter, safe mode, retained last-fault record), with the serial commands for reboot,
  recovery and factory reset behind a login, and no application. Web routes for files, reboot and
  the network address are not built, and each has a recorded reason. The network settings service is composed, but the
  base image does not have it, because nothing can be saved on its RAM disk. The SSH command line and SFTP are built only in an
  image on the Wolf profile (`CONFIG_CRUX_FRAMEWORK_SSH`), which has no web management, or on the Experimental profile that
  has both ([ADR-0034](../decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)), the application template's `web_ssh` variant.
- The application interface (descriptor, channels, status items, parameters, data root, operator stop and start) is
  in the module at the lowest stability tier, where [ADR-0032](../decisions/0032-one-repository-for-crux-and-its-framework.md#decisions)
  M4 F5 keeps it until a product has validated it on a board ([component readiness](../component-readiness.md#readiness-table)
  names the tier); no framework header carries a `Status:` line yet. A fixture
  application exercises it in `native_sim` scenarios only, and no product uses it yet.
- The application template (`templates/product/`) is a folder that a product team copies once. A copy builds and runs on
  `native_sim` and builds for the board in the nightly checks. Its `wolf_ssh` configuration with `development.conf` ran on
  RT1060-EVKB in the [template board run](../component-readiness.md#template-board-run); that result covers this configuration only.
- No readiness level of the [specification](design/framework-spec.md#83-readiness-levels) is declared.
- There is no release and no tag.

## What is built

| Build configuration | What it adds | What the repository has for it | On a board |
|---|---|---|---|
| `minimal` | The clock of Crux Time answers | A CI build for the board. No scenario. | not run |
| `base` | The base image: the framework from the Zephyr module `crux`, with web management over HTTPS, the serial command line on LPUART3 (alias `crux-serial0`), time synchronisation over SNTP and health supervision with WDOG1 and a retained region in OCRAM2, on a static IPv4 network, on a RAM disk; operator commands on the serial command line (`status`, `application stop` and `start`, `reboot`, `recovery clear` and `exit`, `factory reset`) | One `native_sim` image with seventeen ordered cases that builds the framework from the module and runs its start function (each step reported, a second start refused, the listener accepting a connection, on an emulated UART the console's prompt, a refused login without accounts, the first-account setup, a refused second setup and a login that runs a command, the start order and degraded state of supervision with no watchdog, an HTTPS login of the first account, every registered serial command typed without a login before and after the first account, each refused with the volume unchanged, and a read-only account refused every command and the one web route that its role does not permit); two `native_sim` scenarios over several restarts of the simulated process (a stalled step, a fatal error, stalled framework threads, safe mode and its exit; a software reset with no watchdog); `native_sim` scenarios `application` (the application interface, operator stop and start, faults and deadlines with a fixture application, a refused TLS certificate), `commands` (the commands of an application module: who may run them and when), `application_held` (no start without a watchdog), `no_watchdog` (a stalled step with no armed watchdog ends in a software reset, after which the device is operational), `fatal_reset` (faults before startup step 1 and in interrupt context restart the image without a watchdog and lead to safe mode), `storage` (the data root limit, the factory reset with a power cut, failed logins, a parameter saved on LittleFS and read after a restart), `network_flood` (floods of received frames: an application thread keeps its period, the network answers again, and the log has two lines per flood, for a processor time per frame that the test sets), `network_settings` (the saved and the default address over restarts, `network show`, `set` and `recover`, a damaged saved set, and a factory reset that removes the address), `serial_only` (web management off: the first account and a login on the serial command line; a refused status start after which a released parameter is still withdrawn), `identity_required` (the option that refuses a boot without the device identity: safe mode, the store left empty; an unusable store, and a store that the identity check cannot read, which also enter safe mode), `storage_port` (a volume that does not mount without the formatting service, and a file where a store directory goes, each failing the storage step without formatting the volume), `time_sync` (the framework's own thread against a UDP responder: refused answers, the first answer, the threshold, a correction, a refused step, the re-synchronisation and a stale clock), `management_listener` (the served certificate, a TLS 1.2-only client refused, plain HTTP not answered, the page files, and a poll without the request header refused), `link_down` (the network configuration lines of the base image with the carrier off: no wait for the link before `main()`, and the static address bound) and `interactive` (from the host: HTTPS over TLS 1.3, the first account and login on the console, and the certificate and the account kept over a restart); host tests of the startup sequence, the reset rules, the supervision decisions, the states, the time synchronisation policy and the management policy; and a CI build for the board with the Mbed TLS group switched on in its own runner. | boot log lines across resets only ([finding](../evidence/framework/base-reset-buttons.md)); no published board record of the services |

Crux has a simulated `native_sim` watchdog (`CONFIG_CRUX_SYSTEM_NATIVE_SIM_WATCHDOG`); the framework
scenario `tests/framework/recovery` uses it.

Around the configurations:

- The boundary check (`scripts/framework/check_boundary.py`) with `main()` in `tests/framework/fixture/image/src`, the zones `framework/compose` and
  `framework/ports/zephyr`, the portable core `framework/src`, the interface header in `include/`, the fixture application and
  the application template.
- Declared resource limits for `minimal` and `base` (`tests/framework/fixture/image/budgets/limits.json`), confirmed by the owner, checked in CI
  against static size only, and an advisory size delta against `tests/framework/fixture/image/budgets/baseline.json`.
  Stack use, heap use and timing are not measured.
- Release tooling and a dry run of the base image that publishes nothing, a rebuild comparison of the base image at
  another path.

## Static size per configuration

The `Budget` job builds each configuration for the RT1060-EVKB and reads the Zephyr memory region table. The
numbers below are the `FLASH` and `RAM` rows of that table, in bytes used, as the `Budget` jobs print them. They
were read from the logs of the `Budget` jobs of CI run 47879316095 on `main`, the values that
`tests/framework/fixture/image/budgets/baseline.json` holds. The region sizes are the ones that the table prints: `FLASH` 8 MB and `RAM` 32 MB. The `Budget`
jobs of a commit give its current sizes.

| Build configuration | Revision | FLASH used (bytes) | FLASH of region | RAM used (bytes) | RAM of region |
|---|---|---|---|---|---|
| `minimal` | `416aad65` | 34556 | 0.41 % | 4416 | 0.01 % |
| `base` | `416aad65` | 342460 | 4.08 % | 1275832 | 3.80 % |

**The declared limits are not derived figures, and the run-time values are not measured.** `tests/framework/fixture/image/budgets/limits.json` asks
for at least 25 percent free in every region. On 2026-12-07 the owner confirmed this margin, which is not derived
from a product, and set the threshold of the advisory size delta to 2 percent, to be reviewed after a month of
nightly data. Every configuration uses far less than the 75 percent that the limit allows, so a pass says that the
image fits the limit and says nothing about margins in a product. The advisory size delta (against
`tests/framework/fixture/image/budgets/baseline.json`) is what shows a growth well inside that limit. These are static sizes of the linked image. Stack use,
heap peaks and timing are not measured by any job. The sizes change with the Crux code, with Kconfig
and with the code.

## What has run on a board

There are two board records: one of boot log lines of the `base` image across resets, and one of the `net` image, a
TCP exchange image that `main` does not build.

Without a published record, the application template's `wolf_ssh` configuration also ran ([template board run](../component-readiness.md#template-board-run)): framework start,
serial command line, SSH, SFTP, reboot and time synchronisation. `base` has no published board record of these services.

For `base`, one board, revision not confirmed, ran an image whose code matches `main` at `23c682d`.
The retained boot record survived the SW1 reset button and not the SW7 power-on reset button
([finding](../evidence/framework/base-reset-buttons.md), with its full "Not shown" list).

The record of the `net` image: it ran twice, on one RT1060-EVKB Rev B on one bench, with the same image and the same
gated procedure, and the board was restored to the accepted normal image afterwards. The base image reuses its board
file for the Ethernet nodes (`tests/framework/fixture/image/boards/net.overlay`). Both runs saw the
Ethernet link come up without the MDIO correction that the Crux sample applies, ping answered 5 of 5 times, and one
TCP exchange with a host peer was echoed; the exchange was informational, not a pass criterion. Two boots on one
bench are evidence collection, not qualification: they show nothing about another board or bench, a cold power
cycle, run-time values or a repeated exchange. The record, with its full "Not shown" list, is
[docs/evidence/framework/s2-first-board-run.md](../evidence/framework/s2-first-board-run.md).

No `minimal` image has run on a board. No release exists, so no released image has run anywhere. A green `native_sim` run is not a board run and a CI build is not a board run.

## What is not yet possible, and why

Everything below is a Crux management feature or something around one. The licence facts and the SSH and SFTP
reasons were read against an earlier Crux revision, `a72032b2`. The composition state is from the current code.

The boundary check (`scripts/framework/check_boundary.py`) lets the composition zones include seven named Crux composition
interfaces: `<crux/file_zephyr.h>`, `<crux/web_zephyr.h>`, `<crux/cli_zephyr.h>`,
`<crux/service_priority_zephyr.h>`, `<crux/credential_store_zephyr.h>`, `<crux/configuration_zephyr.h>` and
`<crux/ssh_zephyr.h>`. Every other Crux private, port or
composition header stays blocked, and each new entry is a separate reviewed change
([composition zone](composition-zone.md)). A feature that needs any other private header waits until Crux offers a
public way.

| Feature | State on `main` | Still open |
|---|---|---|
| HTTPS | Composed in `base` by `framework/compose/management_start.c`, through `<crux/web_zephyr.h>` and the public TLS certificate start. Built in CI and run on `native_sim`: a login over HTTPS succeeds in the `native_sim` scenarios `base` and `application`, and `interactive` answers an HTTPS connection and logs in on the console (`tests/framework`); none of this has a published board record. Licensing: Mbed TLS and TF-PSA-Crypto are stated as Apache-2.0 OR GPL-2.0-or-later, which fits this Apache-2.0 repository under the Apache option, but Crux puts them in one optional group with the wolf projects (GPL or commercial), and this repository's import blocks those three by name. The Wolf profile also needs a Zephyr patch whose terms are unconfirmed, so it cannot be used here. | A published board record; device preparation of the key and certificate (specification section 5.5); what management load does to the control cycle. |
| Web page | The packaged page of `framework/management/`, served with HTTPS. | The same as HTTPS. |
| Serial command line | Composed in `base` by `framework/compose/cli_start.c`, through `<crux/cli_zephyr.h>`, on the UART of the alias `crux-serial0`, with an Access login on every command except the login and first-account setup. Licence is clear (Crux code under Apache-2.0). | A published board record of `base` ([what has run](#what-has-run-on-a-board)); its use in production is a product decision (D16). |
| SSH command line | Composed by `framework/compose/ssh_start.c` through `<crux/ssh_zephyr.h>` (Experimental), under `CONFIG_CRUX_FRAMEWORK_SSH`, in images on the Wolf profile or, Experimental, on Mbed TLS with wolfCrypt for SSH ([ADR-0034](../decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)). It needs wolfSSH, wolfSSL and, on the Wolf profile, wolfPSA, which are GPL-3.0-or-later or commercial, and they stay off in default CI and in releases. The `native_sim` scenario `tests/framework/ssh` is run by hand on Linux, and no CI job runs it. At `72e24056` it passed all 8 checks (the start, the host key, a password login, an SFTP upload, listing and download), and a factory reset in a copy of it kept outside the repository removed the files below `app` and `sftp` (18 of 18 checks). The refusal of a reset while the application has not stopped has run in Host tests only (`tests/framework/host`). | The licence question, which is not decided; a CI job for the scenario; a published record of a board run. |
| SFTP | Composed with the SSH command line: the Crux File service with the area `files`, and the read-only area `logs` in an image with [log files](capabilities.md#log-files), each on its own root. | The same as the SSH command line. |
| File area without SFTP | Composed under `CONFIG_CRUX_FRAMEWORK_FILE_AREA` for commands of the image ([file area](capabilities.md#file-area)). The `native_sim` scenario `serial_only.file_area` runs it. | A board run. |
| Update commands | Composed under `CONFIG_CRUX_FRAMEWORK_UPDATE` (Experimental, off by default): an operator installs and acknowledges a signed image ([update commands](capabilities.md#update-commands)), and the framework confirms it after a [health check](capabilities.md#health-check-of-a-new-image), or an operator does. The `native_sim` scenario `update` runs them with a hand model of the bootloader, and an image for the RT1060-EVKB is built only. | A run on a board, with a real bootloader and with a file uploaded over SFTP; rollback protection in a product (gap C16). |
| Access control | Composed in `base` through `<crux/access.h>`. In `base`, the first account is set up over the serial command line; a second setup is refused. | A published record of a board run; the console's `account` commands create further accounts, with Host tests only, and no web route does (gap C21). |
| Credential store | Composed in `base` through `<crux/credential_store.h>`; the factory reset erases the accounts through `<crux/credential_store_zephyr.h>`. Its licence is Apache-2.0. | Storage on the product medium; on the base image it is on FatFs (gap C4); `tests/board_images/network_settings` puts it on LittleFS on the microSD card and is only built. A volume that keeps its data on a flash disk partition, on LittleFS or Reliance Edge, has run on `native_sim` only ([file area, medium](capabilities.md#file-area)). |
| Configuration service | Composed in `base` through `<crux/config_service.h>`; parameters are shown and changed through web management. With a Settings File selection the framework makes Crux's save provider ready, and the `native_sim` storage scenario saves a parameter on LittleFS and reads it after a restart (gap C22). | Saving on the board: the FatFs images have no save provider, so nothing is persistent there (gap C4). |
| Network settings service | Composed under `CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS`, with the commands `network show`, `network set` and `network recover`, in an image with a Settings File selection ([network address](capabilities.md#network-address)); the base image has none. The `native_sim` scenario `network_settings` runs it on the loopback interface. | A board run: the image for it, `tests/board_images/network_settings`, is only built (gap C4). |
| Reboot on request | The `base` image has the serial commands `reboot`, `recovery clear`, `recovery exit` and `factory reset`, each behind an Access login and a permission, through Crux Reboot (`framework/compose/supervision_start.c`). A missed watchdog feed ends in the watchdog's own reset. | A web route for reboot is not built. |

Out of scope: GPIO, I2C and SPI, direct use of Crux Thread, Sync, Queue and Serial, and any
firmware image in public form. The framework mounts a volume on Reliance Edge
([File contract](../file-contract.md#reliance-edge-on-a-flash-disk-partition)), and no default build has it.
These are recorded positions, not commitments.

Nothing has been filed in Crux, and filing a request there needs the owner's approval.

## Also not done

- A release, a tag or a published image. The release flow runs only as a dry run, and images are never
  published, only hashes.
- A board run of `minimal`, the board check of `base` (specification section 5.6), and any run after a cold power cycle.
- Run-time measurement: the budget job measures static size only.
- A firmware image, `.elf` or `.map` in the repository, a bundle or a CI artifact: this is a rule, not a
  gap. One exception: the Jenkins Publish stage may send development images of the starter image, built from `main` only
  and signed with a public development key, to a private internal Azure Artifacts feed
  ([Azure Artifacts](../ci.md#azure-artifacts)).
