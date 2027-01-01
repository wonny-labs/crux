# Getting started

This page takes a new developer to a working Crux Dev Container, on Linux or on Windows with WSL2.
No board is needed.
Follow [the normal path](#the-normal-path) from top to bottom; it ends at the first run in the [Tutorial](tutorial.md).
The numbered sections after it hold the detail that some steps link.

```mermaid
flowchart LR
    CLONE["Clone Crux"] --> OPEN["Open the<br/>Dev Container"]
    OPEN --> SETUP["Wait for the<br/>set-up, check it"]
    SETUP --> LINUX["Tutorial Part A<br/>Linux"]
    SETUP --> ZEPHYR["Tutorial Part B<br/>Zephyr, native_sim"]
    ZEPHYR --> BOARD["Tutorial Part C<br/>your board, optional"]
```

## Prerequisites

| You need | Check |
| --- | --- |
| An x86_64 computer with Linux, or Windows with WSL2. On an arm64 computer, such as an Apple-silicon Mac, the container runs under emulation, which is slow ([details](build.md#development-environment)) | `uname -m` prints `x86_64` |
| Git | `git --version` prints a version |
| Docker, running | `docker info` shows a `Server` section without an error. [Setup and the Dev Container](framework/troubleshooting.md#setup-and-the-dev-container) lists common Docker errors |
| [VS Code](https://code.visualstudio.com/) with the [Dev Containers](https://marketplace.visualstudio.com/items?itemName=ms-vscode-remote.remote-containers) extension | The Extensions view lists **Dev Containers** as installed |
| 30 to 40 GiB of free disk ([Disk and memory](#5-disk-and-memory)) | `df -h ~` shows it under `Avail` |
| Network access to the hosts in [section 4](#4-network-and-proxy-prerequisites) | The first set-up downloads from them |

## The normal path

1. **On Windows only: prepare WSL2.**
   Do [section 3](#3-windows-with-wsl2) first, then run the commands of steps 2 to 5 in the WSL2 shell.

2. **Clone the repository** into a parent folder that holds only Crux.
   The clone folder must be named `crux` ([section 1](#1-use-a-git-clone), [section 2](#2-folder-layout)).
   Replace `<repository-url>` with the clone address of the Crux repository you work from, as its Git host shows it:

   ~~~sh
   mkdir -p ~/crux-workspace
   git clone <repository-url> ~/crux-workspace/crux
   bash ~/crux-workspace/crux/scripts/check-devcontainer-parent.sh && echo "parent folder ok"
   ~~~

   You should see `parent folder ok`.
   Otherwise the check says why it refuses the parent folder and where to move the clone.

3. **Only if your network's proxy re-signs TLS:** add your organisation's root CA to `.devcontainer/certs/` in the clone, as [its README](../.devcontainer/certs/README.md) says.
   Do it before the first container build, because the image build downloads through the proxy.
   [Section 4](#4-network-and-proxy-prerequisites) gives the symptom.

4. **Read what you allow before you open the container:**

   - **USB access.** The container can open any USB device of the host, and its user can use `sudo`.
     Use the container only with code you trust ([details](board-jlink-usbipd.md#the-dev-container-and-the-board)).
   - **SEGGER's terms.** The image build downloads the J-Link software, also when you use no board.
     That download accepts SEGGER's terms of use for you.
     [Section 7](#7-if-you-use-a-board), step 3, says how to skip it or use another copy.

5. **Open the container.**
   Open the clone in VS Code:

   ~~~sh
   code ~/crux-workspace/crux
   ~~~

   Press F1 and run **Dev Containers: Reopen in Container**.
   VS Code builds the image, then a terminal shows the set-up, which starts with a line such as `== bootstrap [1/3] tools: ...`.

6. **Wait for the set-up, then check it.**
   The container sets itself up; you run no set-up command ([section 6](#6-the-dev-container-sets-itself-up)).
   It is finished when the terminal prints `bootstrap: summary after ...`.
   Then open a terminal in VS Code (**Terminal > New Terminal**), which starts in `/workspace/crux`, and run:

   ~~~sh
   scripts/bootstrap.sh status
   ~~~

   You should see:

   ~~~text
   bootstrap: tools   ok
   bootstrap: host    ok
   bootstrap: zephyr  ok
   J-Link software: installed (<path>)
   ~~~

   If a step is not `ok`, follow [If a set-up step fails](#if-a-set-up-step-fails).
   Without a board you can ignore a message that the J-Link software is not installed.

7. **Choose your first run.** Take either one, or both in any order; neither needs the other:

   - Linux development and tests: [check the Linux build](tutorial.md#1-check-that-the-linux-build-is-ready), then [Run Hello Crux on Linux](tutorial.md#2-run-hello-crux-on-linux).
     Today the Linux providers serve development and tests; a Linux product environment is not yet implemented.
   - Zephyr on `native_sim`: [check that the Zephyr workspace is ready](tutorial.md#6-check-that-the-zephyr-workspace-is-ready), then [Run Hello Crux on native_sim](tutorial.md#7-run-hello-crux-on-native_sim).
     It needs no Linux tutorial step, and `native_sim` needs no board.

8. **Continue** with the rest of that part of the [Tutorial](tutorial.md).
   After your first `native_sim` run, you can [run the base image interactively on your computer](framework/native-sim-interactive.md), for development only.
   It first needs the framework's west manifest and the west group `crux-secure-management`, from [steps 3 and 4 of the framework tutorial](framework/tutorial.md#3-switch-the-workspace-to-the-frameworks-manifest).

The Dev Container is the supported set-up route for Crux.
Outside it, only the framework has a guide: [Set up without the Dev Container](framework/native-setup.md).

## 1. Use a Git clone

Crux must be a Git working tree, because the scripts use Git to find the repository.
Without `.git`, the first command stops with `fatal: not a git repository`.
A real clone, made inside Linux or WSL2, also keeps the executable bits and the LF line endings.

If you received an archive instead of a clone, the [Tutorial's troubleshooting](tutorial.md#troubleshooting) says how to make it a Git repository.

## 2. Folder layout

The container mounts the **parent folder** of the clone at `/workspace`, and the set-up writes the west workspace into it.
It is the same folder on the host and in the container:

~~~text
~/crux-workspace/          # on the host: you create it; becomes the west workspace
  crux/                    # you clone the repository here
  .west/  zephyr/  modules/    # created by the set-up

/workspace/                # the same folder inside the Dev Container
  crux/  zephyr/  modules/    # never /workspace/crux/crux
~~~

- **Name the clone folder `crux`.**
  With another name, such as `crux-main`, [`bootstrap-zephyr.sh`](../scripts/bootstrap-zephyr.sh) stops with `Expected repo at <workspace>/crux`.
  A clone in a folder named `crux-pilot` also works, with a note; [Old name crux-pilot](product-composition.md#old-name-crux-pilot) says how to rename it.
- **Use a parent folder that holds only Crux.**
  It can have any name.
- **Do not clone directly into your home directory.**
  The parent folder would then be your whole home directory, which would be mounted into the container and filled with west checkouts.

Before the container is created, and again each time it starts, [`scripts/check-devcontainer-parent.sh`](../scripts/check-devcontainer-parent.sh) checks the parent folder on the host.
It stops with a message in these cases:

- The parent folder is `/`, your home directory or a folder that holds it, or the Windows system drive, such as `/mnt/c`.
- The parent folder, or a folder in it, holds home-directory files such as `.ssh`, `.bashrc` or `NTUSER.DAT`.
- A folder in the parent folder cannot be searched.

Move the clone as the message says, then open the container again as [the normal path](#the-normal-path) says.

The folder `bootloader/` also appears in the parent folder when the optional west group `crux-boot` is enabled, for example by `scripts/test-boot-composition.sh`.
`west.yml` leaves that group out by default.

## 3. Windows with WSL2

1. In PowerShell, check the WSL version of your distribution:

   ~~~powershell
   wsl -l -v
   ~~~

   It must show `2` under `VERSION`; USB passthrough and Docker's WSL integration need it ([Comparing WSL versions](https://learn.microsoft.com/en-us/windows/wsl/compare-versions), [Connect USB devices](https://learn.microsoft.com/en-us/windows/wsl/connect-usb)).

2. Use Docker Engine inside the WSL2 distribution; the board route needs it.
   Docker Desktop with the WSL2 backend may also work without a board; the Dev Container's `/dev/bus/usb` binding has not been tried with it on Windows.

3. In the WSL2 shell, before you clone, turn off line-ending conversion:

   ~~~sh
   git config --global core.autocrlf false
   ~~~

   `.gitattributes` keeps LF line endings for shell scripts and the other files that run in Linux.

4. Clone inside the WSL2 file system, for example under `~/crux-workspace`.
   Do not clone under `/mnt/c`: builds are slow there, and file modes and line endings are not reliable.

5. In VS Code on Windows, install the [WSL extension](https://code.visualstudio.com/docs/remote/wsl) as well as Dev Containers.
   Start VS Code from the WSL2 shell, as step 5 of the normal path does.

6. In VS Code on Windows, turn off **Dev › Containers: Mount Wayland Socket** in your user settings (it cannot be set in the repository).
   The container needs no display, and with the setting on it can fail to start with `bind source path does not exist: /run/user/1000/wayland-0`.
   If you turn it off after such a failure, run **Dev Containers: Rebuild Container** once.

The container uses the processors and memory of the WSL2 virtual machine.
Set them in `%UserProfile%\.wslconfig` ([section 5](#5-disk-and-memory)).

Continue with step 2 of [the normal path](#the-normal-path).

## 4. Network and proxy prerequisites

The first set-up downloads from these places.
Each one has to be reachable, directly or through a proxy.

| What | Where from | Used by |
| --- | --- | --- |
| Dev Container base image | `mcr.microsoft.com` | The image build (`.devcontainer/Dockerfile`) |
| Ubuntu packages | The Ubuntu archive | The image build |
| J-Link software | `www.segger.com`, unless you choose otherwise in [section 7](#7-if-you-use-a-board), step 3 | The image build |
| Python packages | PyPI | The image build and the set-up steps `tools` and `zephyr`; also `scripts/test-boot-composition.sh` |
| GoogleTest | `github.com/google/googletest` | The set-up step `host` |
| west projects | `github.com` (`zephyrproject-rtos` by default; the `wolfSSL` and `tuxera` projects only when their optional west groups are enabled, see `west.yml`) | The set-up step `zephyr` |
| Zephyr SDK | The Zephyr SDK release assets on GitHub, looked up through the GitHub REST API | The set-up step `zephyr` |

- **Certificate error.**
  If downloads fail with `curl: (60) SSL certificate problem: unable to get local issuer certificate` (or a similar certificate error from pip, Git or west), it usually means that a proxy re-signs TLS.
  Add your organisation's root CA as [`.devcontainer/certs/README.md`](../.devcontainer/certs/README.md) says.
- **Proxy settings.**
  The scripts set no proxy for you: [Network behind a proxy](build.md#network-behind-a-proxy) lists what to configure.
- **GitHub rate limit.**
  If the limit for unauthenticated GitHub API requests stops the SDK download, give the set-up a read-only token, which it passes to `west sdk install`:

  ~~~sh
  export CRUX_GITHUB_TOKEN=<read-only token>
  scripts/bootstrap.sh zephyr
  ~~~

## 5. Disk and memory

These figures are estimates; no minimum has been measured.

- **Disk.** Plan for 30 to 40 GiB free before the first set-up, and more if you keep several build directories.
- **Download of the `zephyr` step.** About 215 MB for the west projects, which take about 1.5 GB on disk, and about 172 MB for the Zephyr SDK.
  The Python packages and the image are not included.
- **Where it goes.** The SDK, the Python virtual environment and the caches are in the Docker volume `crux-host-cache`, mounted at `/opt/crux-cache`.
  The west projects are in the parent folder of the repository.
  Builds go to `build/` in the repository, which Git ignores.
- **Processors and memory.** The container sets no limit, so it can use all that Docker or the WSL2 virtual machine offers ([Docker resource constraints](https://docs.docker.com/engine/containers/resource_constraints/)).
  Full Zephyr suites are slow on few processors.
  CI can run them instead, in the full tier: on GitHub, mark the pull request ready for review; on Jenkins, a change request build runs it, and a draft may not get one ([Drafts on Jenkins](ci.md#drafts-on-jenkins)).
- **WSL2.** The Docker disk lives in a virtual disk file that grows and does not shrink by itself.
  Check the free space of the Windows drive that holds it.

## 6. The Dev Container sets itself up

After the container is created, it runs `scripts/bootstrap.sh` by itself.
The set-up prepares the environment and builds nothing; your first build is a step of the [Tutorial](tutorial.md).
None of its steps programs or resets a board.

| Step | What it does | Needed for |
| --- | --- | --- |
| `tools` | Installs the pinned CMake, Ninja, clang-format, west, pytest and gitlint into a Python environment in the cache volume, and adds the workspace folders to Git's `safe.directory` list | Every other step |
| `host` | Configures the Linux preset `host-debug`, which fetches GoogleTest once and gives the editor's clangd its compilation database | Linux tests and samples ([Tutorial, Part A](tutorial.md#part-a-linux)), and [the checks before a pull request](../tests/README.md#before-you-open-a-pull-request) |
| `zephyr` | Creates the west workspace in the parent folder, installs Zephyr's Python requirements and the Zephyr SDK with the `arm-zephyr-eabi` toolchain, then writes west's bash Tab completion, where a failure only prints a warning | Zephyr samples on `native_sim`, Twister and board builds ([Tutorial, Part B](tutorial.md#part-b-zephyr)), and the optional framework ([its Getting started](framework/getting-started.md)) |

To set up less, set `CRUX_BOOTSTRAP` to `host` or `zephyr` in the shell that starts VS Code before the container is created; the default is `all`.
Each choice includes `tools`.

Each step starts with a numbered line that says what it fetches and from where, and ends with `ok` or `FAILED` and the time it took.
A step that prints nothing for a while, such as the SDK download, prints a `still running` line about every 30 seconds.

A finished step is skipped the next time, so reopening or rebuilding the container is quick.
A step whose inputs change (the tool pins, `west.yml`, a deleted build folder, a deleted cache volume) runs again.
After you take a new version of Crux, [rebuild the container](dev-container.md#rebuild-the-container).

### If a set-up step fails

If a download fails, the container still opens.
The terminal shows which step failed, its log and the command that runs it again.
`scripts/bootstrap.sh status`, which also runs each time VS Code attaches, shows each step as `ok`, `running`, `needs rerun`, `FAILED` or `not run`.

Read the log of the step, `/opt/crux-cache/bootstrap/<step>.log`, and fix the cause, for example the network ([section 4](#4-network-and-proxy-prerequisites)).
Then, from `/workspace/crux`, run every unfinished step again:

~~~sh
scripts/bootstrap.sh
~~~

To run less or more than that:

~~~sh
scripts/bootstrap.sh zephyr      # one step, host or zephyr, and tools if it is unfinished
CRUX_BOOTSTRAP_FORCE=1 scripts/bootstrap.sh   # every step again, finished or not
~~~

If you closed the terminal of the set-up, run **Dev Containers: Show Container Log** from the Command Palette to see its output again.
[Troubleshooting](framework/troubleshooting.md#setup-and-the-dev-container) lists failures by their message.

### Seed a new workspace

A second workspace on the same computer copies the west projects from a local cache: [Set up a second workspace from the local cache](dev-container.md#set-up-a-second-workspace-from-the-local-cache).

### Prebuilt Dev Container image

Your build can reuse an image that your organisation publishes: [Use a prebuilt image](dev-container.md#use-a-prebuilt-image).

## 7. If you use a board

Most work needs no board.
Linux tests, `native_sim` runs and board cross-builds run without one, and none of them proves physical operation.

**Any operation on a board, such as connecting a probe, a reset or a download, needs approval for the task** ([AGENTS.md](../AGENTS.md#safety-and-workspace-boundaries)).

You need the board's debug probe and a USB connection for its console.
The page for your board under [Boards](boards/README.md) says which probe, which connectors and which host have been used, and holds every board procedure.

So that a debug probe works without a second configuration, the Dev Container binds the host's `/dev/bus/usb`; the USB warning of [the normal path](#the-normal-path) applies.
[The Dev Container and the board](board-jlink-usbipd.md#the-dev-container-and-the-board) gives the details and the choice when a security policy does not allow this.

For a SEGGER J-Link, do these steps by hand; the container cannot do them:

1. **On Windows with WSL2: attach the probe.** On native Linux, skip this step.
   Install [usbipd-win](https://github.com/dorssel/usbipd-win) first.
   In PowerShell on Windows, list the devices:

   ~~~powershell
   usbipd list
   ~~~

   It shows each device's `BUSID` and `STATE`; the J-Link has vendor ID `1366`.
   Only when its STATE is `Not shared`, run this in an administrator PowerShell, once per device (it persists across reboots):

   ~~~powershell
   usbipd bind --busid <BUSID>
   ~~~

   Unless the STATE is already `Attached`, attach it; after the bind this needs no administrator ([Microsoft Learn](https://learn.microsoft.com/en-us/windows/wsl/connect-usb)):

   ~~~powershell
   usbipd attach --wsl --busid <BUSID>
   ~~~

2. **Only where the container cannot open the probe**, for example on native Linux without the udev rule: in a shell on the host, in the repository checkout (not in the container), run:

   ~~~sh
   scripts/bootstrap.sh board-host
   ~~~

   It installs the udev rule and checks the probe's device node.
   It uses `sudo` for the privileged commands, so your user needs `sudo` rights on the host.
   [Step 2 of the J-Link board route](board-jlink-usbipd.md#steps) says what it needs and prints.

3. **Optional: choose where the J-Link software comes from.**
   By default there is nothing to do.
   Every Dev Container build, with or without a board, downloads the J-Link version pinned in the Dockerfile from SEGGER (about 75 MB) and installs it only if its SHA-256 matches.

   **That download accepts SEGGER's terms of use for you.**
   To prevent it, choose one of these before the container is built, or choose it later and run **Dev Containers: Rebuild Container**:

   - Your own copy: put `JLink_Linux_<version>_x86_64.deb` in `.devcontainer/jlink/packages/`.
   - A copy that your organisation hosts: set the build arguments `CRUX_JLINK_URL` and `CRUX_JLINK_DEB_SHA256` in `.devcontainer/devcontainer.json`.
   - No J-Link software: set the build argument `CRUX_JLINK` to `0` in the same file.

   CI and other automated image builds always pass `--build-arg CRUX_JLINK=0` ([CI and automated image builds](board-jlink-usbipd.md#ci-and-automated-image-builds)).

   If the J-Link download fails, the build finishes without the J-Link software and the container works for everything except flashing and debugging.
   `scripts/bootstrap.sh status` says how to add a package, and [Rebuild the container](dev-container.md#rebuild-the-container) says which rebuild tries the download again.

Then [Part C of the Tutorial](tutorial.md#part-c-run-on-your-board) builds a sample for your board and flashes it.
The [J-Link board route](board-jlink-usbipd.md) has the checks, the VS Code tasks and debug profiles, and what to do when a step fails.

## 8. Supported environments

| Environment | Scope |
| --- | --- |
| Linux (amd64) | Development and tests, including sanitizer builds and source-tree consumers. Not an Embedded Linux product variant |
| Zephyr `native_sim` | Zephyr component and integration tests without hardware |
| MIMXRT1060-EVKB Rev B (`mimxrt1060_evk@B//qspi`) | First physical target. Results are limited to the documented firmware and configurations |
| RT1170-EVK Rev A1, Cortex-M7 | Software only: cross-build, probe identification and review. Not verified on hardware |
| Embedded Linux | Not implemented |

A Linux test, a `native_sim` run, a target cross-build and a physical-board run each prove different things, and none implies another.
[Component readiness](component-readiness.md) records which of them exist for each component.
