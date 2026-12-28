# Getting started

Purpose: set up the environment for a first working build, on native Linux or on Windows with WSL2. Then follow the [Tutorial](tutorial.md).

## Prerequisites

Git, Docker, VS Code with the Dev Containers extension, and 30 to 40 GiB of free disk (see [Disk and memory](#5-disk-and-memory)). On Windows, use WSL2 ([section 3](#3-windows-with-wsl2)). Network access to the hosts in [section 4](#4-network-and-proxy-prerequisites).

## The normal path

On Windows, set up WSL2 first ([section 3](#3-windows-with-wsl2)).

1. Clone the repository into an empty parent folder ([section 1](#1-use-a-git-clone), [section 2](#2-folder-layout)).
2. If your network's proxy re-signs TLS ([section 4](#4-network-and-proxy-prerequisites) gives the symptom), add your organisation's root CA to `.devcontainer/certs/` in the clone, as [its README](../.devcontainer/certs/README.md) says.
   Do it before the first container build, because the image build downloads through the proxy.
3. Before you open the container, note its USB access: it can open any USB device of the host, and its user can use `sudo`.
   Use the container only with code you trust ([details](board-jlink-usbipd.md#the-dev-container-and-the-board)).
   Then open the clone in VS Code and choose **Dev Containers: Reopen in Container**.
4. Let the container set itself up ([section 6](#6-the-dev-container-sets-itself-up)).
   `scripts/bootstrap.sh status` shows each step.
5. Choose your first run. Take either one, or both in any order; neither needs the other:
   - Linux development and tests: [check the Linux build](tutorial.md#1-check-that-the-linux-build-is-ready), then [Run Hello Crux on Linux](tutorial.md#2-run-hello-crux-on-linux).
     Today the Linux providers serve development and tests; a Linux product environment is not yet implemented ([section 8](#8-supported-environments)).
   - Zephyr on `native_sim`: [check that the Zephyr workspace is ready](tutorial.md#6-check-that-the-zephyr-workspace-is-ready), then [Run Hello Crux on native_sim](tutorial.md#7-run-hello-crux-on-native_sim).
     It needs no Linux tutorial step, and `native_sim` needs no board.
6. Continue with the rest of that part of the [Tutorial](tutorial.md).
   After your first `native_sim` run, you can [run the base image interactively on your computer](framework/native-sim-interactive.md), for development only.
   It first needs the framework's west manifest and the west group `crux-secure-management`, from [steps 3 and 4 of the framework tutorial](framework/tutorial.md#3-switch-the-workspace-to-the-frameworks-manifest).

The Dev Container is the supported set-up route for Crux.
Outside it, only the framework has a guide: [Set up without the Dev Container](framework/native-setup.md).

## 1. Use a Git clone

Crux must be a Git working tree, because the scripts use Git to find the repository. Without `.git`, the first command stops with `fatal: not a git repository`.

Make a real clone inside Linux or WSL2. It keeps the executable bits and the LF line endings:

~~~sh
mkdir -p ~/crux-workspace
git clone <repository-url> ~/crux-workspace/crux
~~~

Replace `<repository-url>` with the clone address of the Crux repository you work from, as its Git host shows it.

If you received an archive instead of a clone, the [Tutorial's troubleshooting](tutorial.md#troubleshooting) says how to make it a Git repository.

## 2. Folder layout

| Who | Creates |
| --- | --- |
| You | The parent folder, with `mkdir -p`, and the clone inside it. The parent folder can have any name, for example `~/crux-workspace`. Use a folder that holds only Crux |
| The Dev Container | Nothing in the parent folder. It mounts the parent folder (`workspaceMount` is `${localWorkspaceFolder}/..` in [`devcontainer.json`](../.devcontainer/devcontainer.json)) at `/workspace` and opens the repository inside it |
| `scripts/bootstrap.sh`, which the Dev Container runs (through `scripts/bootstrap-zephyr.sh`) | `.west/`, `zephyr/` and `modules/` in the parent folder. It runs `west init -l` there and then `west update`. `bootloader/` appears only when the optional west group `crux-boot` is enabled (for example by `scripts/test-boot-composition.sh`), because `west.yml` filters that group out by default |

[`bootstrap-zephyr.sh`](../scripts/bootstrap-zephyr.sh) stops with `Expected repo at <workspace>/crux` if the repository folder has another name. So:

- Name the clone folder `crux`. A folder such as `crux-main` does not work.
- Make the parent folder an empty folder that is used only for Crux.
- Do not clone directly into your home directory. Its parent would be your whole home directory, which would be mounted into the container and filled with west checkouts.

Before the container is created, and again each time it starts, [`scripts/check-devcontainer-parent.sh`](../scripts/check-devcontainer-parent.sh) (the `initializeCommand` of `devcontainer.json`) checks the parent folder on the host. It stops with a message if the parent folder is `/`, your home directory or a folder that holds it, or the Windows system drive, such as `/mnt/c`. It also stops if the parent folder, or a folder in it, holds home-directory files such as `.ssh`, `.bashrc` or `NTUSER.DAT`, or if a folder in it cannot be searched. Move the clone as the message says, then open the container again.

A clone in a folder named `crux-pilot` also works, with a note; [Old name crux-pilot](product-composition.md#old-name-crux-pilot) says how to rename it.

One layout, on the host and in the container:

~~~text
~/crux-workspace/          # on the host: you create it; becomes the west workspace
  crux/                    # you clone the repository here
  .west/  zephyr/  modules/    # created by the bootstrap (bootloader/ only with the crux-boot group)

/workspace/                # the same folder inside the Dev Container
  crux/  zephyr/  modules/    # never /workspace/crux/crux
~~~

Then open `~/crux-workspace/crux` in the container as [the normal path](#the-normal-path) says (steps 2 and 3). Crux has one Dev Container, for work with and without a board and for the optional [framework](#the-framework) ([section 6](#6-the-dev-container-sets-itself-up)). The container's pinned Ubuntu 24.04 amd64 environment, its tools and the arm64 caveat are described in the [Build and Integration Guide](build.md#development-environment).

## 3. Windows with WSL2

- Check with `wsl -l -v` in PowerShell that the distribution shows `VERSION` `2`; USB passthrough and Docker's WSL integration need it ([Comparing WSL versions](https://learn.microsoft.com/en-us/windows/wsl/compare-versions), [Connect USB devices](https://learn.microsoft.com/en-us/windows/wsl/connect-usb)).
- Use Docker Engine inside the WSL2 distribution; the board route needs it. Docker Desktop with the WSL2 backend may also work without a board; the Dev Container's `/dev/bus/usb` binding has not been tried with it on Windows.
- Clone inside the WSL2 file system, for example under `~/crux-workspace`. Do not clone under `/mnt/c`: builds are slow there, and file modes and line endings are not reliable.
- Set `git config --global core.autocrlf false` in WSL2 before cloning. `.gitattributes` keeps LF line endings for shell scripts and the other files that run in Linux.
- In VS Code on Windows, turn off **Dev › Containers: Mount Wayland Socket** in your user settings (it cannot be set in the repository). The container needs no display, and with the setting on it can fail to start with `bind source path does not exist: /run/user/1000/wayland-0`; after turning it off, run **Dev Containers: Rebuild Container** once.
- Start VS Code from WSL2 (`code ~/crux-workspace/crux`) with the Dev Containers extension, then reopen in the container.
- The container uses the processors and memory of the WSL2 virtual machine (see section 5). Set them in `%UserProfile%\.wslconfig`.

## 4. Network and proxy prerequisites

The first set-up downloads from these places. Each one has to be reachable, directly or through a proxy.

| What | Where from | Used by |
| --- | --- | --- |
| Dev Container base image | `mcr.microsoft.com` (`.devcontainer/Dockerfile`) | Building the container |
| Ubuntu packages | The Ubuntu archive | The Dockerfile (`apt-get`) |
| Python packages | PyPI | The Dockerfile's own `pip install` (west, pytest), the tools step of `scripts/bootstrap.sh`, and the pip installs in `scripts/bootstrap-zephyr.sh` (Zephyr requirements) and `scripts/test-boot-composition.sh` (MCUboot requirements) |
| west projects | `github.com` (`zephyrproject-rtos` by default; the `wolfSSL` and `tuxera` projects only when their optional west groups are enabled, see `west.yml`) | `west update` in `scripts/bootstrap-zephyr.sh` |
| GoogleTest | A source archive from `github.com/google/googletest`, fetched by CMake (`CMakeLists.txt`) | The first Linux configure, in the host step of `scripts/bootstrap.sh` (`scripts/bootstrap-host.sh`) |
| Zephyr SDK | Zephyr SDK release assets on GitHub. `west sdk install` looks the release up through the GitHub REST API | The zephyr step of `scripts/bootstrap.sh` (`scripts/bootstrap-zephyr.sh --install-sdk`) |
| J-Link software | `www.segger.com` (the pinned version, downloaded by the image build unless a placed package or `CRUX_JLINK_URL` overrides it, or `CRUX_JLINK=0` skips it) | The image build ([board route](board-jlink-usbipd.md#steps), step 3) |

What the code does about the network:

- `scripts/check-host.sh` runs with dependency resolution off, so it needs the `host` step of the bootstrap to have fetched GoogleTest.
- `scripts/bootstrap-zephyr.sh` reads `CRUX_GITHUB_TOKEN`. When it is set, the script passes it to `west sdk install` as `--personal-access-token`. Use it when the unauthenticated GitHub API rate limit stops the SDK download:

  ~~~sh
  export CRUX_GITHUB_TOKEN=<read-only token>
  scripts/bootstrap.sh zephyr
  ~~~

- Behind a proxy, the scripts set no proxy for you: [Network behind a proxy](build.md#network-behind-a-proxy) lists what to configure.
- If downloads fail with `curl: (60) SSL certificate problem: unable to get local issuer certificate` (or a similar certificate error from pip, Git or west), it usually means that a proxy re-signs TLS. Add your organisation's root CA as [`.devcontainer/certs/README.md`](../.devcontainer/certs/README.md) says.

## 5. Disk and memory

These figures are estimates. No minimum has been measured.

- **Processors and memory.** `devcontainer.json` sets no CPU or memory limit, so the container can use all that Docker Desktop or the WSL2 virtual machine offers; a Docker container has no resource limit unless one is set ([Docker resource constraints](https://docs.docker.com/engine/containers/resource_constraints/)). Full Zephyr suites are slow on few processors. CI can run them instead, in the full tier: on GitHub, mark the pull request ready for review; on Jenkins, a change request build runs it, and a draft may not get one ([Drafts on Jenkins](ci.md#drafts-on-jenkins)).
- **Disk.** Plan for 30 to 40 GiB free before the SDK installation, and more if you keep several build directories.
- **WSL2.** The Docker disk lives in a virtual disk file that grows and does not shrink by itself. Check the free space of the Windows drive that holds it.
- **Where it goes.** The SDK, the Python virtual environment and the caches are in the Docker volume `crux-host-cache`, mounted at `/opt/crux-cache`. The west checkouts are in the parent folder of the repository. Builds go to `build/` in the repository, which Git ignores.

## 6. The Dev Container sets itself up

After the container is created, it runs `scripts/bootstrap.sh` by itself (`postCreateCommand` in `devcontainer.json`). You do not run a set-up command. The set-up prepares the environment and builds nothing; your first build is a step of the [Tutorial](tutorial.md). In order, it:

1. `tools`: adds the west workspace folders to Git's `safe.directory` list and installs the pinned CMake, Ninja, clang-format, west, pytest and gitlint into a Python environment in the cache volume;
2. `host`: configures the Linux preset `host-debug` (`scripts/bootstrap-host.sh --configure-only`), which fetches GoogleTest once and gives the editor's clangd its compilation database. `scripts/check-host.sh` then builds and tests it;
3. `zephyr`: creates the west workspace in the parent folder, installs Zephyr's Python requirements and the Zephyr SDK with the `arm-zephyr-eabi` toolchain (`scripts/bootstrap-zephyr.sh --install-sdk`), then writes west's bash Tab completion; a failure there only prints a warning.

A step that finished is skipped the next time, so reopening or rebuilding the container is quick; a step whose inputs change (the tool pins, `west.yml`, a deleted build folder, a deleted cache volume) runs again. Each step writes its output to `/opt/crux-cache/bootstrap/<step>.log`.

If a download fails, the container still opens. The terminal shows which step failed, its log, and the command that runs it again. Each time VS Code attaches, `scripts/bootstrap.sh status` prints the state of every step. From `/workspace/crux`:

~~~sh
scripts/bootstrap.sh status      # ok, running, needs rerun, FAILED or not run, with the command to rerun it
scripts/bootstrap.sh             # run every unfinished step again
scripts/bootstrap.sh zephyr      # one step: host or zephyr
CRUX_BOOTSTRAP_FORCE=1 scripts/bootstrap.sh   # run every step again, finished or not
~~~

To set up less, set `CRUX_BOOTSTRAP` to `host` or `zephyr` in the shell that starts VS Code before the container is created; the default is `all`. Linux work needs only the `host` step; the Zephyr samples on `native_sim` and a board need `zephyr`.

| What you want | Needs | Then |
| --- | --- | --- |
| Linux tests and samples | The `host` step | `scripts/check-host.sh`, as Part A of the [Tutorial](tutorial.md) starts |
| Zephyr samples on `native_sim`, Twister, board cross-builds | The zephyr step. The west checkouts and the SDK are large downloads | Part B of the [Tutorial](tutorial.md#part-b-zephyr) |
| A board | Both steps, the J-Link package and the Linux side ([section 7](#7-if-you-use-a-board)) | Part C of the [Tutorial](tutorial.md#part-c-run-on-your-board) |
| Before a pull request | The `host` step, for the GoogleTest that `scripts/check-host.sh` needs offline ([section 4](#4-network-and-proxy-prerequisites)) | `scripts/check-host.sh`, then the [test guide](../tests/README.md#before-you-open-a-pull-request) |

The time of the steps has not been measured; [Follow the progress](#follow-the-progress) gives the download sizes. None of these commands programs or resets a board.

### Follow the progress

The first **Reopen in Container** builds the image, then runs the set-up in a terminal that VS Code shows. If you closed it, run **Dev Containers: Show Container Log** from the Command Palette to see the output again.

- Each step, and each phase of the zephyr step, starts with a numbered line that says what it fetches and from where, for example `== bootstrap [3/3] zephyr: ...` or `== zephyr [3/3] Zephyr SDK 1.0.1 ...`. It ends with `ok` or `FAILED` and the time it took.
- A phase that prints nothing, such as the SDK toolchain download, still prints a `still running` line about every 30 seconds, with the time so far and the size of the folder it fills.
- At the end, `bootstrap: summary` gives the total time, the result of each step, the command that runs the set-up again and where the step logs are.

Download sizes for the pins in `west.yml` (Zephyr v4.5.0). The Python packages and the image have not been measured.

| Download | Size | Source |
| --- | --- | --- |
| West projects, first fetch (pinned commit only) | About 215 MB of Git data; about 1.5 GB on disk with the checked-out files | Measured: the `.git` folders of `zephyr` (154 MB), `modules/hal/nxp` (51 MB) and the other four projects (10 MB) |
| West projects with full history | About 1.4 GB for `zephyr` and `hal_nxp` alone | Read: the repository sizes that GitHub reports for both |
| Zephyr SDK 1.0.1, Linux x86_64 | About 172 MB: the minimal bundle (71 MB) and the `arm-zephyr-eabi` toolchain (102 MB) | Read: the release assets of the SDK on GitHub |

### Git history of the west projects

The first `west update` fetches only the pinned commit of each project (`git fetch --depth=1`). If a project in the workspace already has its full history, the update keeps full history, so a complete clone is never made shallow. The script then fetches Zephyr's release tag of the pin, so that `git describe` gives the version; Zephyr's build version and its SBOM read it. Builds, `west crux-pins` and later `west update` runs work in a shallow workspace.

For `git log` or `git bisect` across the history of the projects, fetch the full history once, from `/workspace/crux`:

~~~sh
CRUX_WEST_FULL_HISTORY=1 scripts/bootstrap-zephyr.sh
~~~

It completes every shallow project of the workspace; later updates then keep full history.

### Seed a new workspace

A second workspace on the same computer copies the west projects from a local cache instead of downloading them again. You do nothing for it:

- The `zephyr` set-up step keeps the pinned commit of each west project, with its tags, in `/opt/crux-cache/west-cache`, the default of `CRUX_WEST_CACHE` in `devcontainer.json`; set `CRUX_WEST_CACHE` in the shell that starts VS Code to name another folder in the container. The default folder is in the cache volume `crux-host-cache`, which every Crux Dev Container on the computer mounts and which a rebuild keeps.
- In a new workspace, `west update` clones each project from that cache (`west update --path-cache`; `west update --help` describes the caches), then points its remote to GitHub again. Only a pin that the cache does not hold is fetched from GitHub.
- The cache holds one pin per project, the one of the workspace that ran the step last, at depth 1: about 215 MB of Git data for the pins in `west.yml` ([Follow the progress](#follow-the-progress)). Delete the folder to free the space; the next set-up fills it again.
- The set-up replaces only cache entries that it made. It never replaces another folder at an entry's path, such as a workspace checkout; it prints a warning instead. `CRUX_WEST_CACHE` must be an absolute path.

To fill the cache from a workspace that was set up before the cache existed, run this once from `/workspace/crux`. It fetches no west project that the workspace already has:

~~~sh
scripts/bootstrap-zephyr.sh
~~~

### Open and rebuild the container

Run these commands from the VS Code Command Palette:

- If VS Code asks to rebuild the container, choose **Rebuild**.
- After you take a new version, or after you delete and recreate the folder, run **Dev Containers: Rebuild Container**. It reuses Docker's cached image steps whose inputs did not change, and the set-up skips each finished step whose results are still there: the tools and the SDK in the cache volume, the west workspace in the parent folder, and the Linux build folder in the clone. Deleting the folder keeps the container and the cache volume, so after you recreate it only the steps whose results were in the folder run again.
- **Dev Containers: Rebuild Container Without Cache** builds every image step again, downloads included. Use it only when a cached image step holds a download that has to be repeated, such as a failed J-Link download ([section 7](#7-if-you-use-a-board)).

### Prebuilt Dev Container image

Optional. When your organisation publishes the Dev Container image to its registry, your build takes the image steps from there instead of building them. Without it, the container builds on your computer as before.

To use it, in the shell that starts VS Code, before you build or rebuild the container:

~~~sh
docker login registry.example.com                       # your organisation's registry
export CRUX_DEVCONTAINER_IMAGE=registry.example.com/team/crux-dev:main
~~~

`devcontainer.json` passes the image as `build.cacheFrom`, so the build still runs from the Dockerfile of your clone. Docker reuses the steps of the published image up to the first step whose inputs differ; that step and every later one build on your computer. So a published image that is older than your clone only saves less time. The reused steps come from the registry, so use only a registry your organisation controls. The J-Link step always runs on your computer, because the published image holds no SEGGER software. If your `.devcontainer/certs/` differs from the publisher's, the steps from the organisation CA step on can run on your computer as well. If the build stops at the registry, unset `CRUX_DEVCONTAINER_IMAGE` and build again.

To publish the image, from the clone at the revision to publish, after `docker login` with an account that may push (Docker with BuildKit):

~~~sh
CRUX_DEVCONTAINER_IMAGE=registry.example.com/team/crux-dev:main scripts/devcontainer-image.sh publish
~~~

It builds the `dev` stage for `linux/amd64` without the layer cache, so the image gets the current Ubuntu packages, stores the build cache data in the image (`BUILDKIT_INLINE_CACHE=1`) and pushes it. It builds with `CRUX_JLINK=0` and stops if `.devcontainer/jlink/` holds any file other than those the repository keeps there, such as a J-Link package, even one staged or committed with `git add -f`, because the image must not carry SEGGER software. An organisation CA in `.devcontainer/certs/` is installed in the image. `scripts/devcontainer-image.sh build` builds the same image without the push and with the layer cache. Publish again after a change under `.devcontainer/` reaches the branch your team uses, and at least once a month for security updates. The registry, its address and its accounts are your organisation's; the repository holds none of them.

### The framework

The optional framework uses this Dev Container. Its [Tutorial](framework/tutorial.md) switches the west workspace to the framework's manifest once; [the framework's Getting started](framework/getting-started.md) says what else it needs.

## 7. If you use a board

Most work needs no board. Linux tests, `native_sim` runs and board cross-builds run without one, and none of them proves physical operation.

To run Crux on a board you need the board's debug probe and a USB connection for its console. The page for your board under [Boards](boards/README.md) says which probe, which connectors and which host have been used, and holds every board procedure. Any operation on a board needs approval for the task. [Part C of the Tutorial](tutorial.md#part-c-run-on-your-board) builds a sample for your board and flashes it.

So that a debug probe works without a second configuration, the Dev Container binds the host's `/dev/bus/usb`; the USB warning of [the normal path](#the-normal-path) applies.
[The Dev Container and the board](board-jlink-usbipd.md#the-dev-container-and-the-board) gives the details and the choice when a security policy does not allow this.

For a SEGGER J-Link on Windows with WSL2, the Dev Container is already set up for the probe and its build installs the J-Link software; the attach is yours, and two more steps are optional or need only a check:

1. In PowerShell on Windows (install [usbipd-win](https://github.com/dorssel/usbipd-win) first; `bind` needs an administrator PowerShell, once per device):

   ~~~powershell
   usbipd list
   usbipd bind --busid <BUSID>
   usbipd attach --wsl --busid <BUSID>
   ~~~

   `usbipd list` shows each device's `BUSID` and `STATE`; the J-Link has vendor ID `1366`. Run `bind` only when the STATE is `Not shared` (it persists across reboots); skip it when `Shared`; with `Attached` there is nothing to do. `attach` needs no administrator after the bind ([Microsoft Learn](https://learn.microsoft.com/en-us/windows/wsl/connect-usb)).

2. Only where the container cannot open the probe, for example on native Linux without the udev rule: in a shell on the host, in the repository checkout (not in the container), run `scripts/bootstrap.sh board-host`. It installs the udev rule and checks the probe's device node. It uses `sudo` for the privileged commands, so your user needs `sudo` rights on the host. [Step 2 of the J-Link board route](board-jlink-usbipd.md#steps) says what it needs and prints.

   ~~~sh
   scripts/bootstrap.sh board-host
   ~~~

3. Optional: nothing to do for the J-Link software.
   Every Dev Container build, with or without a board, downloads the J-Link version pinned in the Dockerfile from SEGGER (about 75 MB) and installs it only if its SHA-256 matches.

   **That download accepts SEGGER's terms of use for you.**
   To use your own copy instead, put `JLink_Linux_<version>_x86_64.deb` in `.devcontainer/jlink/packages/`, or set `CRUX_JLINK_URL` and `CRUX_JLINK_DEB_SHA256` to a copy your organisation hosts, then run **Dev Containers: Rebuild Container**; the build argument `CRUX_JLINK=0` skips the J-Link software.
   CI and other automated image builds always pass `--build-arg CRUX_JLINK=0` ([CI and automated image builds](board-jlink-usbipd.md#ci-and-automated-image-builds)).

The attach and the host set-up are manual; the container cannot do them. After them, building, flashing and debugging run from VS Code tasks and debug profiles ([J-Link board route](board-jlink-usbipd.md)).

On native Linux skip step 1. The [J-Link board route](board-jlink-usbipd.md) has the checks, the flash and what to do when a step fails. If the J-Link download fails, the build finishes without the J-Link software and the container works for everything except flashing and debugging; `scripts/bootstrap.sh status` says how to add a package, and [Open and rebuild the container](#open-and-rebuild-the-container) says which rebuild tries the download again.

## 8. Supported environments

| Environment | Scope |
| --- | --- |
| Linux (amd64) | Development and tests, including sanitizer builds and source-tree consumers. Not an Embedded Linux product variant |
| Zephyr `native_sim` | Zephyr component and integration tests without hardware |
| MIMXRT1060-EVKB Rev B (`mimxrt1060_evk@B//qspi`) | First physical target. Results are limited to the documented firmware and configurations |
| RT1170-EVK Rev A1, Cortex-M7 | Software only: cross-build, probe identification and review. Not verified on hardware |
| Embedded Linux | Not implemented |

A Linux test, a `native_sim` run, a target cross-build and a physical-board run each prove different things, and none implies another. Each board has its own page under [Boards](boards/README.md). [Component readiness](component-readiness.md) records which of them exist for each component.
