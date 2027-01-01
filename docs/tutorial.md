# Tutorial: your first build and sample

This tutorial takes you from a working Dev Container to running Crux samples, changing a build, and running a sample on
your board. Each step gives the command and what you should see.
After the shared set-up, start with either part, or do both in any order; neither needs the other:

- [Part A. Linux](#part-a-linux): Linux development and tests. Today the Linux providers serve development and tests;
  a Linux product environment is not yet implemented.
- [Part B. Zephyr](#part-b-zephyr): Zephyr samples on `native_sim`.

Parts A and B need no board. [Part C](#part-c-run-on-your-board) runs a Part B sample on your board.
The [Build and Integration Guide](build.md) goes deeper, and [Troubleshooting](#troubleshooting) lists the usual failures.

## Prerequisites and the Dev Container

Finish steps 1 to 6 of [the normal path](getting-started.md#the-normal-path) of Getting started first: the clone, the USB warning, the Dev Container and its set-up.

Run every command in a terminal of the Dev Container, from `/workspace/crux`, where the VS Code terminal opens.

## Part A. Linux

### 1. Check that the Linux build is ready

The Dev Container configures the Linux build when it is created. Check that its `host` step finished, then build and test:

```sh
scripts/bootstrap.sh status
scripts/check-host.sh
```

`status` shows `bootstrap: host    ok`; otherwise see [If a set-up step fails](getting-started.md#if-a-set-up-step-fails).

`scripts/check-host.sh` builds the preset `host-debug` without network access and runs its tests.
It shows the CTest summary, `100% tests passed`, and ends with this line:

```text
Host sample stdin/stdout scenario passed (host-debug).
```

The later steps of Part A use this build.

### 2. Run Hello Crux on Linux

Your first success on Linux: build and run `samples/hello_crux`, the smallest application that uses Crux.
It needs the CMake and Ninja that the container set-up installs: [step 1](#1-check-that-the-linux-build-is-ready) checks that its `host` step finished.
Expected output (the version is that of your checkout):

```text
Hello from Crux 0.1.0-dev on host
CRUX_HELLO_READY composition=host
```

Its Linux program is its own CMake project:

```sh
cmake -S samples/hello_crux/linux -B build/samples/hello_crux_host -G Ninja -DCRUX_SOURCE_DIR="$PWD"
cmake --build build/samples/hello_crux_host --target run_hello_crux
```

The `run_hello_crux` target prints the two lines above. [Its README](../samples/hello_crux/README.md) explains what the sample shows.

### 3. Run the networking sample on Linux

`samples/networking/echo_client` exchanges one TCP and one UDP echo; the `run_echo_client` target starts a local peer
and runs it once:

```sh
cmake --build --preset host-debug --target run_echo_client
```

It prints this line, where `0` means that the exchange succeeded ([its README](../samples/networking/echo_client/README.md)):

```text
NETWORK tcp=0 udp=0
```

### 4. Run every Linux sample with CTest

CTest runs each Linux sample of the root build once and checks its output:

```sh
ctest --preset host-debug -L sample
```

It runs `Sample.TimeShellHost` and `Sample.EchoClientHost` and shows `100% tests passed`.
It does not run `hello_crux`, which is its own CMake project (step 2).

To build, test and run the Linux samples from VS Code instead, see [Linux in VS Code](build.md#linux-host-in-vs-code).

### 5. Change a Linux build

CMake options configure the build itself. The Linux build selects Crux components and samples with `CRUX_BUILD_*` options.
List the options and their help:

```sh
cmake -LH build/linux/debug | grep -B1 '^CRUX_'
```

Turn off one of them, the periodic Time scenario, then ask CTest for its test:

```sh
cmake --preset host-debug -DCRUX_BUILD_TIME_PERIODIC_SCENARIO=OFF
cmake --build --preset host-debug
ctest --preset host-debug -R TimePeriodic.HostScenario -N
```

The last command prints `Total Tests: 0`, because this build does not have that test. Go back to the default:

```sh
cmake --preset host-debug -DCRUX_BUILD_TIME_PERIODIC_SCENARIO=ON
cmake --build --preset host-debug
```

The same `ctest` command then lists the test and prints `Total Tests: 1`.

The [capability and provider selection](build.md#capability-and-provider-selection) section lists the options that
matter for products.

## Part B. Zephyr

Part B uses Zephyr, and this tutorial does not teach it.
It needs none of the Part A steps and not the `host` step of the container set-up: only the `zephyr` step and the shared `tools` step before it, which step 6 checks.
Before you start, know these Zephyr basics from the official documentation:

- [west](https://docs.zephyrproject.org/latest/develop/west/index.html), the tool that manages the workspace and builds, flashes and tests.
- [Kconfig](https://docs.zephyrproject.org/latest/build/kconfig/index.html), the `CONFIG_...` options that select features.
- [Devicetree](https://docs.zephyrproject.org/latest/build/dts/index.html), the description of the hardware and its overlays.
- [Board targets](https://docs.zephyrproject.org/latest/hardware/porting/board_porting.html#board-terminology), the `-b` names such as `native_sim/native/64` and `mimxrt1060_evk@B//qspi`.

### 6. Check that the Zephyr workspace is ready

The Dev Container also creates the west workspace and installs the Zephyr SDK when it is created:

```sh
scripts/bootstrap.sh status
```

It shows `bootstrap: zephyr  ok`; otherwise see [If a set-up step fails](getting-started.md#if-a-set-up-step-fails).

### 7. Run Hello Crux on native_sim

Your first success on Zephyr: build and run `samples/hello_crux`, the smallest application that uses Crux, on `native_sim`.
The physical board is optional: `native_sim` runs on your computer and needs no board.
It needs the west workspace and the Zephyr SDK that the container set-up installs: [step 6](#6-check-that-the-zephyr-workspace-is-ready) checks that its `zephyr` step finished.
Expected output, after the boot banner:

```text
Hello from Crux 0.1.0-dev on zephyr
CRUX_HELLO_READY composition=zephyr
```

Build and run it:

```sh
west build -p always -b native_sim/native/64 -d build/hello_crux samples/hello_crux/zephyr -t run
```

Stop it with Ctrl+C. The sample's [README](../samples/hello_crux/README.md) explains how it uses Crux.
Next, you can [run the base image interactively on your computer](framework/native-sim-interactive.md) on `native_sim`, for development only.
That page first needs the framework's west manifest and the west group `crux-secure-management` in the workspace, as [steps 3 and 4 of the framework tutorial](framework/tutorial.md#3-switch-the-workspace-to-the-frameworks-manifest) set them up.

### 8. Run the Time shell

The Time sample is a Zephyr shell with Crux Time commands:

```sh
west build -p always -b native_sim/native/64 -d build/time samples/time/shell/zephyr -t run
```

It prints `CRUX_TIME_READY composition=zephyr` and then waits. Its shell is on a pseudo-terminal, as the first output
line says. To type commands in your own terminal, stop it with Ctrl+C and start the built program with its UART on
stdin and stdout:

```sh
build/time/zephyr/zephyr.exe -uart_stdinout
```

Type the commands after the prompt `uart:~$`. You should see:

```text
uart:~$ time get
ERR NOT_SET
uart:~$ time set 2026-10-16T14:30:00
OK
uart:~$ time get
2026-10-16T14:30:00 UTC
```

The simulated clock does not follow real time, so the last line can show a later time. Stop with Ctrl+C.

### 9. Select a provider by configuration

`samples/file/basic` writes a file through the Crux File API and reads it back. The application source does not
know where the file lives: the Kconfig fragment and the devicetree overlay of the build choose the File provider. The
default build uses LittleFS on the flash simulator:

```sh
west build -p always -b native_sim/native/64 -d build/basic samples/file/basic/zephyr -t run
```

It ends with `CRUX_FILE_WRITE_READ_OK provider=simulator`; stop it with Ctrl+C. The same source, built with another fragment and overlay,
uses FatFs on a RAM disk:

```sh
west build -p always -b native_sim/native/64 -d build/basic_fatfs \
    samples/file/basic/zephyr -t run -- \
    -DEXTRA_CONF_FILE=fatfs_ram_disk.conf -DEXTRA_DTC_OVERLAY_FILE=fatfs_ram_disk.overlay
```

and ends with `CRUX_FILE_WRITE_READ_OK provider=fatfs_ram_disk`. Stop it with Ctrl+C too. Step 11 explains the two options after `--`.

### 10. Run every Zephyr sample with Twister

[Twister](https://docs.zephyrproject.org/latest/develop/twister/index.html) builds each runnable Zephyr sample, runs it and checks its output against its `sample.yaml`:

```sh
west twister -T samples -p native_sim/native/64 -t sample
```

Its summary line, `... executed test configurations passed (100.00%)`, reports how many configurations passed.
Output and logs are under `twister-out/`. `-t sample` selects the runnable samples.

### 11. Change a Zephyr build

Every change in this step is a standard Zephyr or CMake mechanism. Options after `--` on a `west build` command line
go to CMake. They stay in the build directory's cache, so use `-p always` when you drop one again.

#### Kconfig

A build merges Kconfig options from these places:

| Place | Use it for |
| --- | --- |
| `prj.conf` | The application's own settings |
| `boards/<board target>.conf` in the application folder, such as `templates/product/app/boards/native_sim_native_64.conf` for `-b native_sim/native/64`. Zephyr does not read a file named `native_sim.conf` for that target | The settings of one board |
| `-DEXTRA_CONF_FILE=<file>[;<file>...]` | A variant, such as a debug profile, without editing the application |
| `-DCONFIG_<NAME>=<value>` | A quick experiment |

[Setting Kconfig configuration values](https://docs.zephyrproject.org/latest/build/kconfig/setting.html) gives the order, and [Important build system variables](https://docs.zephyrproject.org/latest/develop/application/index.html#important-build-system-variables) the options.

For example, turn off Zephyr's boot banner for one build:

```sh
west build -p always -b native_sim/native/64 -d build/time samples/time/shell/zephyr -- -DCONFIG_BOOT_BANNER=n
grep CONFIG_BOOT_BANNER build/time/zephyr/.config
build/time/zephyr/zephyr.exe -uart_stdinout
```

The `grep` prints `# CONFIG_BOOT_BANNER is not set`, and the program starts without the `*** Booting Zephyr OS ***`
line. The same setting in a file has the same effect:

```sh
printf 'CONFIG_BOOT_BANNER=n\n' > build/no-banner.conf
west build -p always -b native_sim/native/64 -d build/time samples/time/shell/zephyr -- -DEXTRA_CONF_FILE=$PWD/build/no-banner.conf
```

`build/<dir>/zephyr/.config` is the merged result.
Check it whenever an option seems to have no effect, because Kconfig drops a value whose dependencies are not met and only warns.
`west build -d build/time -t menuconfig` (or `-t guiconfig`) changes options interactively ([Interactive Kconfig interfaces](https://docs.zephyrproject.org/latest/build/kconfig/menuconfig.html)).
It saves into that `.config`, which the next pristine build replaces, so copy a setting you want to keep into `prj.conf` or a `.conf` file.

#### Devicetree overlays

An overlay changes the devicetree for one build.
Zephyr picks up `app.overlay` or `boards/<board>.overlay` from the application folder, and `-DEXTRA_DTC_OVERLAY_FILE=<file>` adds one from anywhere ([Set devicetree overlays](https://docs.zephyrproject.org/latest/build/dts/howtos.html#set-devicetree-overlays)).
For example, build the Time sample with the simulated RTC disabled:

```sh
west build -p always -b native_sim/native/64 -d build/time samples/time/shell/zephyr \
  -- -DEXTRA_DTC_OVERLAY_FILE=$PWD/tests/time/zephyr/boards/native_sim_no_rtc.overlay
grep -A3 'rtc: rtc' build/time/zephyr/zephyr.dts
```

The `grep` shows `status = "disabled"` from the overlay.
`build/<dir>/zephyr/zephyr.dts` is the final devicetree, with the file and line that set each property.

## Part C. Run on your board

No board? Parts A and B need none, and you can stop here.

**Any operation on a board, such as connecting a probe, a reset or a download, needs approval for the task** ([AGENTS.md](../AGENTS.md#safety-and-workspace-boundaries)).
Before you connect, reset or download, confirm the exact board, the probe, the image that matches the board and the recovery plan.

The board is a parameter: the same build takes the board's `-b` target, and each board has a guide with its switches,
probe, connections and recovery. Pick your board:

| Board | `-b` target | Probe | Board guide |
| --- | --- | --- | --- |
| NXP MIMXRT1060-EVKB, revision B | `mimxrt1060_evk@B//qspi` | SEGGER J-Link on J2; console on the DAPLink USB serial port | [MIMXRT1060-EVKB](boards/mimxrt1060_evkb.md) |

[Component readiness](component-readiness.md) records which components have evidence on each board.

Before you start, set the board up as its guide says, including its power ([switches and jumpers](boards/mimxrt1060_evkb.md#switches-and-jumpers)).

The steps below use the J-Link software in the Dev Container (Linux and WSL2); the route is in the
[board guide](boards/mimxrt1060_evkb.md#flash-and-debug), and its [known limits](boards/mimxrt1060_evkb.md#known-limits) cover other hosts.

### 12. Connect the probe to the Dev Container

The J-Link software runs in the Dev Container, so attach the probe to it first, as [Getting started, section 7](getting-started.md#7-if-you-use-a-board) says for Windows with WSL2 (`usbipd`) and for native Linux. Then check it in the Dev Container:

```sh
lsusb -d 1366:
```

It lists the J-Link. If it does not, step 13 fails too: see [Troubleshooting](#troubleshooting).

### 13. Check the J-Link connection

This step connects to the target and may halt it. In the Dev Container, with the switches and jumpers of the board guide:

```sh
printf 'exit\n' | JLinkExe -nogui 1 -if swd -speed 100 -device MIMXRT1062xxx6A -autoconnect 1
```

It should show a `VTref` of about 3.3 V and `Found Cortex-M7`. Do not go on without both:

- `Cannot connect to the probe/programmer`, or no J-Link found: the probe is not attached to the container. Repeat step 12.
- `VTref=0.000V` (the target has no power) or another failure: use the board guide's [recovery section](boards/mimxrt1060_evkb.md#recovery).

Then open the board's console, the DAPLink serial port, at 115200 baud, 8-N-1, in a serial terminal on the computer the board's USB cable is plugged into.
On Windows it is the COM port that Device Manager lists under Ports.

### 14. Flash Hello Crux

The first Crux image on the board is the application from step 7. Zephyr's own `west build` and `west flash` build and flash
it. Build it first; the build needs no board:

```sh
west build -p always -b 'mimxrt1060_evk@B//qspi' -d build/hello_crux_evkb samples/hello_crux/zephyr
```

The next command replaces the image on the board and starts the new one.
Flash only with an approval that names the operation and the image.
**Do not add `--erase`: it mass-erases the flash.**

```sh
west flash -d build/hello_crux_evkb -r jlink
```

`-r jlink` selects the J-Link runner, because Zephyr's default runner for this board is a different one.
The command ends without an error. If the download fails, run `west -v flash -d build/hello_crux_evkb -r jlink` for more
output; the [J-Link board route](board-jlink-usbipd.md#if-a-step-fails) lists the speeds to try and the usual
failures.

### 15. See the console line

Once the image is running, the console of step 13 shows the Zephyr boot banner and then the two lines of step 7,
ending with `CRUX_HELLO_READY composition=zephyr`. If the board does nothing, [Troubleshooting](#troubleshooting)
checks board and probe with Zephyr's `blinky`.

### 16. Debug on the board

In VS Code, press F5 (**Run and Debug**) and pick the profile **Board: Debug**. VS Code asks for the sample directory to debug: press Enter to accept `samples/hello_crux/zephyr`, or type another sample directory, such as `samples/time/shell/zephyr`. The profile builds that sample with `scripts/build-debug-target.sh`, flashes it to the board in place of the image of step 14, and stops at `main`. [VS Code debug profiles](boards/mimxrt1060_evkb.md#vs-code-debug-profiles) describes the profiles and the build they debug.

## Troubleshooting

| Symptom | Check |
| --- | --- |
| Downloads in the image build or the container fail with a certificate error (for example `curl: (60) SSL certificate problem`, or the same from pip, Git or west), behind a proxy that re-signs TLS | The image does not trust your organisation's root CA. Add it to `.devcontainer/certs/` and rebuild the container; the [folder README](../.devcontainer/certs/README.md) gives the steps |
| An archive copy of the repository: a script stops with `fatal: not a git repository` | The scripts need a Git working tree. Clone the repository instead, or make the archive a Git repository from its root with `git init -q && git add -A && git commit -qm import`. In a fresh WSL2 distribution set `git config --global user.name` and `user.email` first, or the commit fails |
| An archive copy of the repository: `scripts/...` fails with `Permission denied` | The executable bits (`100755`) were lost. `chmod +x scripts/*.sh` covers only part of them. In a real clone, `git ls-files -s \| awk '$1==100755'` lists the files; or clone again |
| An archive copy of the repository: scripts fail on CRLF line endings | `.gitattributes` applies only to a fresh checkout: clone again; do not convert the files by hand |
| `hello_crux` fails at configure or build on `native_sim` | Build Zephyr's own `hello_world`: `west build -p always -b native_sim/native/64 -d build/hello ../zephyr/samples/hello_world -t run`. You should see `Hello World! native_sim/native/64`. If this fails too, the Zephyr install is the problem (rerun the Zephyr bootstrap of step 6); if only `hello_crux` fails, the problem is in the Crux module or its configuration |
| **Board: Flash** reports `required program JLinkExe not found`, or **Board: Debug** reports `spawn JLinkGDBServer ENOENT` | The image has no J-Link software; `scripts/bootstrap.sh status` says so. The usual cause is a download blocked by a proxy that re-signs TLS (the certificate row above); `CRUX_JLINK=0` and a missing placed package are the others. Fixes: [J-Link board route, step 3](board-jlink-usbipd.md#steps) |
| `No J-Link probe found`; `JLinkExe` or `west flash` reports `Cannot connect to the probe/programmer`; `west flash` stops with `command exited with status 1: ... JLinkExe`; or **Board: Debug** or **Board: Attach** shows `jlink: GDB Server Quit Unexpectedly` | The probe is not attached to the Dev Container: `usbipd list` on Windows does not show it as `Attached`, and `lsusb -d 1366:` in the container lists nothing. Repeat step 12; the attach is lost when the probe re-enumerates or WSL2 restarts. [If a step fails](board-jlink-usbipd.md#if-a-step-fails) lists the other causes |
| The board does nothing after a download | Build Zephyr's `blinky` for the board: `west build -p always -b 'mimxrt1060_evk@B//qspi' -d build/blinky ../zephyr/samples/basic/blinky`, then flash it with the J-Link runner as in step 14: `west flash -d build/blinky -r jlink`. The user LED should blink. If it does, the board and probe work and the problem is in the image; if not, use the board guide's recovery section |

## Next steps

- [Samples](../samples/README.md): what each sample folder is for.
- [Boards](boards/README.md): every board page.
- [J-Link board route](board-jlink-usbipd.md): the other ways to debug, `west debug`, `west attach` and the VS Code profile **Board: Attach**.
- [Choosing an API](choosing-an-api.md): where each kind of product code goes.
- [Framework tutorial](framework/tutorial.md): the first build and run of the optional framework.
- [Application template](../templates/product/README.md) and [Product Composition Guide](product-composition.md): start your own product repository, and the choices behind it.
- [Test guide](../tests/README.md): every suite and the checks to run before a pull request.
- [Documentation map](README.md): every other page, by task.
