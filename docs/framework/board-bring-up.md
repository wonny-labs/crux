# Board route for the RT1060-EVKB Rev B

This page is for running an image of this repository on the NXP RT1060-EVKB Rev B. The switches, probe settings, flash,
debug and recovery are on the Crux board pages; this page holds only what is specific to this repository: its
base image and its build command, the connection of the probe to its Dev Container, the Dev Container with the
J-Link software, its VS Code tasks and debug profiles, and the network and console values of the base image. The
[glossary](glossary.md) defines the terms.

**Authorisation.** Physical programming, reset and any other operation on the board need the project
owner's explicit authorisation for each task (for example one run of one image), a verified target, probe and flash configuration, and a
safe setup; an earlier approval does not carry over to a new task. If the authorisation is missing or unclear, stop
before touching the board.

**What has been run**: the board records of this repository are of boot log lines of the base image across resets, and
of the `net` image, which `main` does not build ([roadmap](roadmap.md#what-has-run-on-a-board)).
[Crux's J-Link and usbipd guide](../board-jlink-usbipd.md)
records, on Windows with WSL2, a usbipd attach without `--auto-attach`, `west flash` and **Board: Debug** in Crux's Dev Container, and a connection check, `west flash` and `west debugserver` with an earlier, separate board Dev Container configuration.

Not run: step 2 in the form of this page, with this repository's Dev Container, the J-Link software of this repository's image with a probe,
the tasks **Board: Build**, **Board: Flash** and **Board: Clean**, and the profiles **Board: Debug**,
**Board: Attach** and **Board: Attach (external)** of this repository, and the steps of
[Time server on the bench](#time-server-on-the-bench).

## The route

1. [Build the image](#1-build-the-image) in the Dev Container.
2. [Connect the probe](#2-connect-the-probe) to Linux.
3. [Open the Dev Container with the probe](#3-open-the-dev-container-with-the-probe).
4. [Flash, debug and restore](#4-flash-debug-and-restore) as the Crux board page describes.

## 1. Build the image

The `base` job of `.github/workflows/framework-ci.yml` builds the base image with the baseline gate required. The build needs
the Mbed TLS modules, which the Dev Container does not fetch: fetch them once as
[the Tutorial, step 3](tutorial.md#3-fetch-the-mbed-tls-modules) shows.

The first `scripts/framework/dev-shell.sh` run builds the Dev Container image. If your network's proxy re-signs HTTPS, put
your organisation's root CA (PEM or DER, as a `.crt`, `.pem` or `.cer` file) in `scripts/framework/pending/devcontainer/certs/` before that build, never in a commit
([README](../../scripts/framework/pending/devcontainer/certs/README.md) gives the steps); a certificate error such as `curl: (60)` in the build
log is the symptom of a missing CA. Then:

```bash
bash scripts/framework/dev-shell.sh west build -p always -b 'mimxrt1060_evk@B//qspi' -d build/base tests/framework/fixture/image -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON "-DEXTRA_CONF_FILE=conf/base.conf" "-DEXTRA_DTC_OVERLAY_FILE=boards/net.overlay;boards/management.overlay;boards/retained.overlay"
```

The image is `build/base/zephyr/zephyr.bin`, with `zephyr.elf` and `zephyr.meta` next to it. CI uploads no image, so
the image is built where the board is. In VS Code, the task **Board: Build** builds the same configuration in
`build/<board folder>/base` ([VS Code tasks and debug profiles](#vs-code-tasks-and-debug-profiles)).

## 2. Connect the probe

The J-Link software runs in the Dev Container, so the probe must reach Linux first. On Windows with WSL2 it reaches
WSL2 through usbipd-win (<https://github.com/dorssel/usbipd-win>), as Microsoft describes in
[Connect USB devices](https://learn.microsoft.com/en-us/windows/wsl/connect-usb).
First check with `wsl -l -v` in PowerShell that the distribution shows `VERSION` `2`, because WSL 1 has no USB passthrough ([Comparing WSL versions](https://learn.microsoft.com/en-us/windows/wsl/compare-versions)).
In PowerShell, `usbipd list`
shows each USB device with its `BUSID` and `STATE`; the J-Link has vendor ID `1366`. Run `bind` only when the STATE
is `Not shared`, in an administrator PowerShell; the share persists across reboots. Skip it when the STATE is
`Shared`, and with `Attached` there is nothing to do. `attach` needs no administrator:

```powershell
usbipd list
usbipd bind --busid <BUSID>
usbipd attach --wsl --busid <BUSID>
```

The attachment ends when the probe re-enumerates, for example when J-Link software updates its firmware, and when
WSL2 restarts: run `attach` again. While the probe is attached, Windows tools cannot see it;
`usbipd detach --busid <BUSID>` gives it back.

On native Linux there is no attach. The board settings and the udev rule
([99-crux-jlink.rules](../../.devcontainer/jlink/99-crux-jlink.rules),
in the Crux Dev Container folder, not copied here) are on the
[Crux board page](../boards/mimxrt1060_evkb.md).

## 3. Open the Dev Container with the probe

There is one Dev Container, with and without a board. It mounts the USB bus of the host and sets a device
cgroup rule for it, and its image build installs the J-Link software. Its files:

- [scripts/framework/pending/devcontainer/devcontainer.json](../../scripts/framework/pending/devcontainer/devcontainer.json): the VS Code configuration, with the
  `CRUX_JLINK*` build arguments and `scripts/framework/bootstrap.sh` as the post-create step.
- [scripts/framework/pending/devcontainer/Dockerfile](../../scripts/framework/pending/devcontainer/Dockerfile): pins the J-Link version that the build downloads
  (`CRUX_JLINK_SEGGER_VERSION`) and its SHA-256 (`CRUX_JLINK_SEGGER_SHA256`). To move to another J-Link version,
  change the two values together.
- [scripts/framework/pending/devcontainer/jlink/install-jlink.sh](../../scripts/framework/pending/devcontainer/jlink/install-jlink.sh): installs the package from the
  first of `scripts/framework/pending/devcontainer/jlink/packages/`, `CRUX_JLINK_URL` (checked against `CRUX_JLINK_DEB_SHA256`) and the
  pinned SEGGER download (checked against the pinned SHA-256, before anything is installed). When none gives a
  package that passes its check, it prints a warning and the image is built without the J-Link software;
  `CRUX_JLINK=1` makes that an error and `CRUX_JLINK=0` skips the step, including the download.
- [scripts/framework/bootstrap.sh](../../scripts/framework/bootstrap.sh): `status` says whether the workspace, the SDK and the J-Link
  software are there.
- [scripts/framework/pending/vscode/tasks.json](../../scripts/framework/pending/vscode/tasks.json) and [scripts/framework/pending/vscode/launch.json](../../scripts/framework/pending/vscode/launch.json): the tasks and
  the Cortex-Debug profiles of [VS Code tasks and debug profiles](#vs-code-tasks-and-debug-profiles).

How the container reaches the probe:

- no `--privileged` and no `--device` list;
- a bind mount of the host's `/dev/bus/usb` (`-v /dev/bus/usb:/dev/bus/usb`), so that a probe that reconnects
  appears again without a restart;
- `--device-cgroup-rule` `c 189:* rmw`, which allows the USB device nodes (character major 189) and nothing else.

By default you provide nothing for the J-Link software: the image build downloads the pinned version from SEGGER's
download endpoint and installs it only if its SHA-256 matches. **The download accepts SEGGER's terms of use for
you, as clicking the download on SEGGER's page does; if you do not accept them, use one of the overrides below.**
If the download fails or the SHA-256 does not match, the build prints a warning, installs nothing and finishes without the J-Link software; a plain rebuild can reuse that cached step, and `scripts/framework/dev-shell.sh` has no option to rebuild without the cache, so use one of the two overrides below.
A `curl: (60)` certificate error in the build log is the symptom of a missing organisation root CA in
`scripts/framework/pending/devcontainer/certs/` ([step 1](#1-build-the-image), [README](../../scripts/framework/pending/devcontainer/certs/README.md)).
Two overrides, in this order, win over the download:

- exactly one `JLink_Linux_<version>_x86_64.deb` in `scripts/framework/pending/devcontainer/jlink/packages/` (Git ignores it);
- a copy that your organisation hosts after accepting the SEGGER licence itself: the build arguments
  `CRUX_JLINK_URL` (an `https://` URL) and `CRUX_JLINK_DEB_SHA256`.

Run `bash scripts/framework/dev-shell.sh`. It builds the image
and passes the USB bus too when `/dev/bus/usb` exists. It passes no proxy settings to the
image build; behind a proxy that the build must use, set Docker's client configuration as
[Behind a proxy or with a company certificate](dev-container.md#behind-a-proxy-or-with-a-company-certificate) says. Check the J-Link software first, because `lsusb` (package
`usbutils`) is installed together with it (`scripts/framework/pending/devcontainer/jlink/install-jlink.sh`), so an image without the J-Link
software has no `lsusb` either:

```bash
bash scripts/framework/dev-shell.sh bash scripts/framework/bootstrap.sh status
```

Should show: `bootstrap: J-Link software  installed (<path>)`. If it says `J-Link software is not installed`, fix
the image first ([troubleshooting](troubleshooting.md#the-board-and-the-probe)). Then list the probe:

```bash
bash scripts/framework/dev-shell.sh lsusb
```

Should show: `lsusb` lists the probe with ID `1366:<product>`. If the probe is missing, stop and do not work around it with a privileged container.

## 4. Flash, debug and restore

Flashing with `west flash`, debugging, the read-only compare of the flash and the recovery of the board's previous
image are on the [Crux board page](../boards/mimxrt1060_evkb.md). This repository adds its image (step 1), the network and log
values below, and the VS Code tasks and profiles.

### VS Code tasks and debug profiles

VS Code does not read these files from their present folder, and it does not open the framework's container yet
([With VS Code](dev-container.md#with-vs-code)). The tasks and profiles are available after a follow-up change
merges the two containers; until then use the command line.

The tasks are in [scripts/framework/pending/vscode/tasks.json](../../scripts/framework/pending/vscode/tasks.json) (**Terminal > Run Task**) and the profiles in
[scripts/framework/pending/vscode/launch.json](../../scripts/framework/pending/vscode/launch.json) (**Run and Debug**). **Board: Build** runs
[`scripts/framework/build-board.sh`](../../scripts/framework/build-board.sh) for the board of the setting `crux.board` and the build configuration you pick: `base` (the default) or `minimal`.
It builds in `build/<board folder>/<configuration>`, where the board folder is the board target with `_` for each run of characters other than letters, digits, `_`, `.` and `-` (`build/mimxrt1060_evk_B_mimxrt1062_qspi/base`), with the CMake arguments of the `Budget` job.
After a successful build it points the link `build/current` at that folder; a failed build leaves the link as it was.
The other tasks and the profiles use the image behind the link, so one set serves every board and configuration.
On the command line, the script takes `--board <board target>`; without it, it uses `CRUX_BOARD_TARGET`, then `west config build.board`, then the default board of the [README](repository-readme.md#supported-boards). The
`base` configuration needs the Mbed TLS group and its modules, fetched once as in [step 1](#1-build-the-image).

| Task or profile | What it does |
|---|---|
| **Board: Build** | Builds the board of `crux.board` and the configuration you pick, incrementally after the first build |
| **Board: Flash** | Checks for the probe, then runs `west flash -d build/current --runner jlink` in the same process: flashes the last board build, whose board west reads from the build. Without a probe it stops before `west flash` |
| **Board: Clean** | Deletes the board folder of `crux.board`, and the link if it points into it; `build/host` and `twister-out` stay |
| **Board: Debug** | Checks for the probe and runs **Board: Build**, then flashes the image through the J-Link GDB Server in the container, resets the board and stops at `main` |
| **Board: Attach** | Checks for the probe, then connects through the J-Link GDB Server in the container to the image that runs, without build, reset or download. Connecting may halt the target |
| **Board: Attach (external)** | Like **Board: Attach**, without the probe check, through a GDB server that VS Code does not start, at `localhost:2331`, for example a `JLinkGDBServer` that you start in a terminal of the container |

**Board: Flash** runs the probe check in its own command.
**Board: Debug** and **Board: Attach** run it first as the hidden task **Board: Check probe** (for **Board: Debug**, before **Board: Build**), because a failing `preLaunchTask` stops the session.
When no J-Link (USB vendor ID `1366`) is visible in the container, the check stops with `No J-Link probe found`, the `usbipd attach` command for Windows with WSL2 and a pointer to [2. Connect the probe](#2-connect-the-probe).
The board comes from [scripts/framework/pending/vscode/settings.json](../../scripts/framework/pending/vscode/settings.json), read through `${config:...}` with the names that Crux's board tasks use: `crux.board`, the board target for **Board: Build** and **Board: Clean**; `crux.boardKey`, the folder name of that board below `build/` (the target with each run of other characters replaced by `_`); and `crux.jlinkDevice`, the J-Link device name of the three profiles. The defaults are the supported board: `mimxrt1060_evk@B/mimxrt1062/qspi`, `mimxrt1060_evk_B_mimxrt1062_qspi` and `MIMXRT1062xxx6A`. Crux's own values for the same board, `mimxrt1060_evk@B//qspi` and `mimxrt1060_evk_B_qspi`, work here too. To use another board, change the three settings together; **Board: Build** asks only for the build configuration, and the profiles ask for nothing. The script derives the folder name from `crux.board` itself, so the three settings must describe one board.

| Build | Optimisation |
|---|---|
| **Board: Build**, flashed by **Board: Flash** | Size (`-Os`), Zephyr's default |

`scripts/framework/build-board.sh` and the configuration files set no optimisation level, so Zephyr's default applies.
A debug optimisation level for the board builds is not decided: **Board: Debug** and the attach profiles debug the `-Os` image of **Board: Build**.

**Board: Debug** flashes the board, so it is a physical operation like **Board: Flash** and needs the
authorisation at the top of this page. The attach profiles do not build: the image on the board must be the one
behind the link. While **Board: Build** runs, VS Code shows that it is waiting for the `preLaunchTask`; that notice
is normal.

## The base image on the bench

| Item | Value |
|---|---|
| UART log | LPUART1 at 115200 baud (`tests/framework/fixture/image/boards/mimxrt1060_evk_mimxrt1062_qspi.overlay`) |
| Serial command line | LPUART3 at 115200 baud, the alias `crux-serial0` (same file); with no account, `!setup` at the login prompt creates the first account. No source in this repository says how LPUART3 of this board reaches a terminal (same file, lines 20-21) |
| Board address | `192.168.77.2/24`, static, no DHCP client (`tests/framework/fixture/image/conf/base.conf`) |
| MAC address | `02:43:52:55:58:20` (`tests/framework/fixture/image/boards/net.overlay`) |
| Web management | HTTPS on `192.168.77.2` port 443, with a certificate that the board makes at its first start (`tests/framework/fixture/image/conf/base.conf`) |
| Time server | SNTP at `192.168.77.1`, the default of `CRUX_FRAMEWORK_TIME_SERVER` (`framework/Kconfig`) |
| Medium | a RAM disk (`tests/framework/fixture/image/boards/management.overlay`), so the accounts, the key and the certificate are made again after each reset |

### Reset buttons

For a reset that should keep the boot record of the [retained region](design/controller-framework-spec.md#51-retained-region-and-reset-classification-d4), press SW1, not SW7.
On one board both buttons logged `reset cause=0x002` (pin reset), so tell them apart by the `boot class` line.

| Button | In the NXP MIMXRT1060-EVKB Board User Manual (MIMXRT1060-EVKBUM Rev. 0, section 1.7) | Retained record at the next boot |
|---|---|---|
| SW1 | Asserts reset to the SoC; how it gets there depends on jumper J6 (section 1.9) | Kept: `boot class=normal` |
| SW7 | Power-on reset: resets the system power except the SNVS domain | Lost: `boot class=power` |

The manual says nothing about the retained region.
The last column and these log lines come from one board, whose revision is not confirmed ([finding](findings/base-reset-buttons.md)).

### Time server on the bench

The steps of this section are in the "Not run" list at the top of this page. The base image asks for the time over
SNTP at `192.168.77.1`, UDP port 123, so the host that is cabled to the board needs that address and an NTP
server that answers on it. Without one, the time stays not synchronised and the rest of the image runs.

1. Give the host's Ethernet interface that faces the board the address `192.168.77.1/24`. On Linux:
   `sudo ip addr add 192.168.77.1/24 dev <interface>` (gone after a reboot). On Windows, set it as the static
   IPv4 address of that adapter.
2. Run an NTP server there. On Linux, chrony serves clients only from the subnets that an `allow` line names,
   and `local stratum 10` lets it answer when it has no time source of its own
   ([chrony.conf](https://chrony-project.org/doc/4.6/chrony.conf.html), *standard* for chrony): add
   `allow 192.168.77.0/24` and `local stratum 10` to its configuration and restart it.
3. On Windows, use the NTP server of the Windows Time service (W32Time) itself, so that no second program needs
   UDP port 123. It is off by default on a stand-alone computer
   ([Windows Time service tools and settings](https://learn.microsoft.com/en-us/windows-server/networking/windows-time-service/windows-time-service-tools-and-settings),
   *documented but optional*). In the Local Group Policy Editor, enable **Computer Configuration > Administrative
   Templates > System > Windows Time Service > Time Providers > Enable Windows NTP Server**. Then run
   `net stop w32time` and `net start w32time` in an administrator prompt. After the test, set the policy back to
   **Not Configured** and restart the service the same way. If the board gets no answer, check that the host's
   firewall allows inbound UDP port 123.
4. Read the UART log: after `time sync started server=192.168.77.1 ...`, each query round logs a
   `sync action=<action> reason=<reason> ...` line, also when the query got no usable answer. When writing the time
   fails, the round logs `time set failed status=<status> reason=<reason> ...` instead
   (`framework/src/time_sync.c`).

The board record of the base image holds only a few boot log lines, so this page gives no full expected log. The record of the two runs of the `net`
image, which `main` does not build, is [docs/framework/findings/s2-first-board-run.md](findings/s2-first-board-run.md).

## Other boards

`scripts/framework/build-board.sh` and **Board: Build** (with `crux.board`) take any board target, but the fragment and overlays
of the base image are the RT1060-EVKB's: `boards/net.overlay`, `boards/management.overlay` and
`boards/retained.overlay` set the Ethernet, RAM disk, watchdog and retained-memory nodes of this board, and
`conf/base.conf` selects the RT1060 RAM disk provider and the TRNG entropy source. The script passes them for every
board. A second board first needs these values split into per-board files, which the workflows, the `Budget` job and
the script do not support yet.

## Known limits

- The board record of the base image shows none of its services ([roadmap](roadmap.md#what-has-run-on-a-board)).
- A run of the base image on a board needs a person present and a time limit decided before the board is
  programmed. The image arms the hardware watchdog (WDOG1, alias `crux-watchdog0`) through health supervision: a
  startup step past its deadline or a hung framework thread ends in a reset ([architecture](architecture.md)), and a
  fault in the services of safe mode is left to a boot loader or the product's recovery path (specification R3),
  which the base image does not have, so the board can reset in a loop until it is recovered as the Crux board page
  describes. A debug session that halts the core also stops the feed, so the board may reset.
- Nothing on the medium persists across a reset, because it is a RAM disk.
- The SNTP default `192.168.77.1` needs a responder on UDP port 123 on the host peer, or the time stays not
  synchronised ([Time server on the bench](#time-server-on-the-bench)).
