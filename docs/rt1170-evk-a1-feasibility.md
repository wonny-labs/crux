# RT1170-EVK Rev A1 Cortex-M7 software feasibility

Status: software scope of M6 and M7 by owner decision of 2 November 2026 (Issue #33). This record is
software-only evidence. Hardware verification is deferred to Issue #155, and the board is not a
qualified or supported physical target until that evidence exists.

Note of 15 November 2026: the project owner set the RT1170-EVK aside for now (see the
[boot overview](boot-overview.md)). This record stays as software-only evidence and is not a
current work item.

## Scope and evidence boundary

This is a source and build-configuration review for Issue #33. No RT1170 board,
probe, serial adapter, flash, reset, or other physical hardware was accessed.
The issue maps the PCB marked Rev A1 to Zephyr's board revision `A`; the board
marking was not independently checked in this task.

The project pins Zephyr at
[`684c9e8f32e4373a21098559f748f06915f950c9`](https://github.com/zephyrproject-rtos/zephyr/tree/684c9e8f32e4373a21098559f748f06915f950c9),
and pins `hal_nxp` at
`2c2f28ac333e995d7279777409817c4b4f92c1ec` in `west.yml`. At that Zephyr
revision, `boards/nxp/mimxrt1170_evk/board.yml` declares revisions A and B and
defaults to B. The exact target for the requested software configuration is
`mimxrt1170_evk@A/mimxrt1176/cm7`: revision A, MIMXRT1176 SoC, Cortex-M7.
Rev B / EVKB and the Cortex-M4 targets are separate configurations.

## Rev A board defaults

The pinned Rev A CM7 DTS selects:

- `lpuart1` for the console and shell at 115200 baud;
- the board's 64 MiB SDRAM node at `0x80000000` as `zephyr,sram`, plus the
  SoC-defined ITCM and DTCM;
- `ext_flash_ctrl`, `is25wp128`, and the board-defined `slot0_partition` as the
  Flash controller, Flash, and code partition;
- `wdog1` as the board `watchdog0` alias.

The Rev A board inherits its Flash layout from the shared `mimxrt1170_evk.dtsi`:
a 128 KiB boot partition, two 7 MiB image slots, and a storage partition in the
16 MiB device. The Rev B overlay replaces it. These are upstream source
settings and were not changed here. They are not copied
from the RT1060 target and do not prove the fitted device or qualify erase,
program, or persistence behavior on a physical board.

The board Kconfig defaults external memory configuration data (XMCD) and NXP
external SDRAM support for the M7. The board CMake file selects
`evkmimxrt1170_flexspi_nor_config.c` for revision A when the NXP boot header and
FlexSPI NOR options are enabled. This is the Rev A boot configuration source;
it differs from the EVKB-specific
`evkbmimxrt1170_flexspi_nor_config.c`.

Rev B's overlay replaces the flash with a 64 MiB W25Q512NW and defines a
separate Mcuboot/image-0/image-1/storage layout. The pinned Zephyr feature
table says “XIP only” for the EVKB's W25Q512, not for the Rev A IS25WP128. That
overlay and qualification note are not Rev A configuration. This assessment
does not copy the EVKB overlay or the RT1060 QSPI layout into the Rev A target.

The board's source configuration is evidence for a candidate software
composition; it does not prove the fitted flash part, board straps, boot mode,
debug path, persistence behavior, or physical operation of a particular PCB.
NXP's [RT1170 documentation page](https://www.nxp.com/products/i.MX-RT1170?linkline=Data-Sheet&tab=Documentation_Tab)
lists the Rev 3.0 EVK hardware guide. It was not available through the browser
session because NXP redirects the guide to account sign-in.

## Crux integration gaps

The current Crux tree qualifies the RT1060-EVKB integration probe composition in several
places:

| Area | Current assumption | RT1170 consequence |
| --- | --- | --- |
| System/watchdog | The opt-in `CRUX_SYSTEM` provider accepts native_sim or any board with the RT1062 SoC (`CONFIG_SOC_MIMXRT1062`, by SoC and devicetree, not by board name); the RT1062 branch requires `crux-watchdog0` to be `wdog0` at `0x400b8000` and reads its running state through `WDOG_GetStatusFlags`. | A separate System-enabled RT1170 app needs an explicit binding for Rev A's `wdog1` at `0x40030000`. The pinned Zephyr `nxp,imx-wdog` driver also uses `WDOG_GetStatusFlags`, but the Crux System provider rejects every SoC other than the RT1062 and native_sim outright with a build error (`#error "Crux System unsupported SoC or watchdog resource"`, `components/system/ports/zephyr/system_binding.c`), before any watchdog address check. This is outside the probe-only candidate below. |
| Serial | `serial_binding.c` only allows the qualified RT1060 LPUART3 resource or native_sim. | A Rev A UART resource and any external connector route need an explicit composition decision. The board console is LPUART1, already owned by console output. |
| Logging | `logging_binding.c` only allows the qualified RT1060 LPUART1 resource or native_sim, with RT1060-specific console sharing constraints. | The Rev A default console also uses LPUART1. A compatible logging selection and owner-conflict policy have not been established for this board. |
| GPIO | The portable GPIO capability cross-builds for this target with the board's own `user_button` (`sw0`, GPIO13 pin 0) selected by an alias overlay; see its contract. | Compile and link evidence only. RT1170 is not an accepted GPIO target for physical use, and a cross-build does not establish pin routing, polarity or behavior. |
| I2C | The portable TMP117 consumer cross-builds for this target with `crux-i2c0` bound to `arduino_i2c` (`lpi2c5`) by an overlay in `tests/i2c/evkb/boards`. | Compile and link evidence only. `lpi2c5` is also the MIPI display bus and carries the board's `nxp,fxos8700` accelerometer child (the board's own DTS comment says zero-ohm resistors R256 and R270 isolate the sensor's interrupt lines, and that fitting them conflicts with the camera and Ethernet PHY resets), so a physical bus has other users. Repeated start on the native driver is not observed. |
| SPI | The portable flash-identification consumer cross-builds for this target with `crux-spi0` bound to a generic peripheral node on `arduino_spi` (`lpspi1`, with eDMA channels) by an overlay in `tests/spi/evkb/boards`. | Compile and link evidence only. No part is assumed to be fitted, chip-select behaviour is not observed, and the Arduino header pins used by `lpspi1` have not been checked for conflicts on this board. |
| Network | Crux NetIf uses Zephyr's default interface. | Upstream board support lists Ethernet, but PHY/link and fixture suitability are unverified for this Rev A board. No Crux network qualification is claimed. |

The probe-only profile in this assessment enables `CONFIG_CRUX_INTEGRATION_PROBE`
and uses the sample's Zephyr watchdog and hardware-info APIs. It does not
enable the opt-in Crux System, Serial, Logging, or NetIf components. Its
`device_input.c` wrapper uses Zephyr GPIO directly; the controller core and
Crux Time consumer are common project sources. The System binding therefore
does not block this probe-only build candidate. A separate System-enabled app
still needs a reviewed RT1170 binding, and System's CMake composition rejects
coexistence with the native probe watchdog owner.

## Reproducible build target and current limit

The upstream board target to use for a future clean Crux build is:

```sh
repo="$(git rev-parse --show-toplevel)"
: "${CRUX_WORKSPACE:?Set this to the root of the pinned west workspace containing zephyr/}"
workspace="$CRUX_WORKSPACE"
export ZEPHYR_BASE="$workspace/zephyr"
cd "$workspace"
west build -p always \
  -b 'mimxrt1170_evk@A/mimxrt1176/cm7' \
  -d "$repo/build/zephyr/rt1170-evk-a1-m3" \
  "$repo/tests/board_images/integration_probe" -- \
  -DZEPHYR_EXTRA_MODULES="$repo" \
  -DEXTRA_CONF_FILE="$repo/tests/board_images/integration_probe/device_health_probe.conf" \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
```

This is a software build target only. It does not invoke flash, reset, or debug
commands. It uses the upstream Rev A board Flash, memory, and boot
configuration without an application overlay. Set `CRUX_WORKSPACE` to the
west workspace root when Crux is a sibling worktree; the usual `dirname(repo)`
default only applies when Crux is nested directly in that workspace.

`scripts/test-integration-probe-rt1170.sh` contains this build, and the Zephyr GitHub workflow
now invokes it and uploads the generated configuration, DTS, map, ELF, binary,
and compile commands. A focused Host-side composition test checks the target
and guards against explicit or automatically discovered RT1170 application
overlays replacing the upstream Rev A defaults.

The direct cross-build command and the final runner were attempted locally;
both stopped before configuration because `west` is not installed. CMake and
an Arm Zephyr toolchain are also absent from the host, so nothing was built
locally. Local checks passed for the composition test, runner shell syntax,
and Python syntax; these do not replace the target cross-build.

The Zephyr workflow step "Cross-build RT1170-EVK Rev A CM7 composition
(software-only)" succeeded in CI, first at head
`baf2ae1ae45e2e23d0f06e4c64fdfd880a6f6531` (GitHub Actions run 41118849856), so
the probe-only candidate configures and links for this target. The step runs again
on every push. The identification below was read from a later run of the same
step.

### Recorded build identification

Read on 1 November 2026 from the job log and the uploaded artifacts of GitHub
Actions run 41314067098 (job `zephyr`, 14:01 to 14:36 UTC). CI built the merge
reference `5df5d09` of PR #124, which merges the PR head
`565689ee0d2888a0db8865f89dcea41e9b0871f7` into
`8fe1a964c12186f2b17d44fb18201ff50c39748c`. PR #124 was merged afterwards as
`cd34fa0`. The merge reference is not a commit on `main`, so the values below
identify this CI output and not a build of current `main`.

| Item | Value |
| --- | --- |
| Target | `mimxrt1170_evk@A/mimxrt1176/cm7`: board `mimxrt1170_evk`, revision `A`, qualifiers `mimxrt1176/cm7` |
| SoC as configured | `CONFIG_SOC="mimxrt1176"`, series `imxrt11xx`, part number `MIMXRT1176DVMAA`, Cortex-M7 |
| Zephyr and NXP HAL | Zephyr 4.4.0 (`684c9e8f32e4373a21098559f748f06915f950c9`, the pin in `west.yml`); NXP device files for `MIMXRT1176` from the `hal_nxp` module (`mcux-sdk-ng`) |
| Toolchain and tools | Zephyr SDK 1.0.1; GCC 14.3.0 (`arm-zephyr-eabi`); GNU ld 2.43.1; dtc 1.7.0; CMake 3.28.4; west 1.4.0; Python 3.12.15 |
| Configuration inputs | the board defconfig, `tests/board_images/integration_probe/prj.conf` and `device_health_probe.conf`; the probe's enabling symbol set to `y` (`CONFIG_CRUX_INTEGRATION_PROBE` today; that run used its former milestone name); C17; no application overlay |
| Memory and boot | XIP; Flash base `0x30000000`, 16 MiB; SDRAM (`zephyr,sram`) base `0x80000000`, 64 MiB; NXP boot header and FlexSPI NOR boot, XMCD and external SDRAM enabled |
| Linker regions | FLASH `0x30000000` 16 MiB; RAM `0x80000000` 64 MiB; OCRAM `0x20200000` 256 KiB; ITCM `0x00000000` 256 KiB; DTCM `0x20000000` 256 KiB |
| Image size | FLASH 65,324 B (0.39 %); RAM 14,016 B (0.02 %); ELF 1,241,236 B; binary 65,324 B |
| Image identity | ELF SHA-256 `22bdc424506a61056f7475b92dffa08951f0dc468d0fc7a112a8e5cc1de1e6f4`; binary SHA-256 `998a391e452bcf21dd8cd0d23c4bbf6f4bde55697fc5f2243ffb792bfa7070a5`; ARM, entry `0x30005175` |

These values identify what CI produced. They do not show that the image boots,
that the fitted Flash part matches the board configuration, or that the PCB
marking Rev A1 corresponds to Zephyr revision `A`. The part number is Zephyr's
configuration, not a reading of a physical part. The hashes identify this CI
output; how they compare with other builds is recorded next. The CI artifacts
expire on 15 November 2026, which is why the values are copied here.

### Comparison with other CI builds

Three CI runs of the same build-relevant source (heads `baf2ae1`, `150646b` and
`565689e` of PR #124, runs 41118849856, 41305559734 and 41314067098, which differ
only in documentation, the runner's environment guard, which changes nothing in
CI because none of those variables is set there, and a Host test) produced
identical linker map, devicetree and `.config` files but different ELF and
binary hashes. A byte comparison of the binaries of runs 41305559734 and
41314067098 found 12 differing bytes out of 65,324, at offset `0xeb14` in the
read-only data. They are the 12-character source revision that
`tests/board_images/integration_probe/CMakeLists.txt` takes from `git rev-parse --short=12 HEAD`
and the probe boot banner prints (`M3_BOOT source=...`): the commit CI checked out,
which is `5df5d09cefc5` for the recorded run. Every other section with contents
in the two ELF files was identical. So the images were identical apart from that
embedded revision, and each hash also identifies the commit CI checked out.
Builds of different commits are expected to differ in those bytes.

Later runs on `main` changed `.config`, in the first two by one added line
(`# CONFIG_CRUX_GPIO is not set`) and in the third also the map, because other
changes had been merged by then; they do not test reproducibility. A rebuild of the same
commit was not run.

## Review of boot, Flash, fitted devices and debug path

Criterion 2 of Issue #33, from the pinned Zephyr 4.4.0 sources only. Nothing here was observed on a
board, and no probe, programming or erase was attempted.

| Topic | RT1060-EVKB Rev B (`mimxrt1060_evk@B//qspi`) | RT1170-EVK Rev A (`mimxrt1170_evk@A/mimxrt1176/cm7`) |
| --- | --- | --- |
| Board variant | The target needs a Flash variant qualifier (`qspi` or `hyperflash`); the board CMake file stops the build without one. | No variant qualifier; the revision and core select the configuration. |
| External Flash window | The QSPI variant's DTS maps an 8 MiB `is25wp064` at `0x60000000`, and the J-Link loader uses bank address `0x60000000`. | The shared DTS maps the 16 MiB `is25wp128` node at `0x30000000` (FlexSPI NOR). |
| Flash layout | Defined by the RT1060 board files. | Inherited from `mimxrt1170_evk.dtsi`: 128 KiB `mcuboot`, two 7 MiB image slots, and a 1.875 MiB `storage` partition. Rev B replaces it, so the Rev B layout must not be reused. |
| Boot configuration | RT1060 boot header and flash configuration. | `evkmimxrt1170_flexspi_nor_config.c` for revision A (the EVKB file differs); XMCD and external SDRAM are enabled by default for the M7. The 64 MiB SDRAM is `zephyr,sram`, so the main RAM is external SDRAM. |
| Boot mode and recovery | Pinned board documentation: SW7 DIP switches select boot from QSPI or not, and give the documented recovery after a corrupted boot header. | Pinned board documentation: SW1 is set to `0001b` before flashing and changed to `0010b` for the boot step after flashing; the documentation does not name the boot modes these values select. It gives no erase or recovery procedure (searched for erase); recovery from a bad boot image is therefore not documented for Rev A and must be established before any programming. |
| Debug probe | OpenSDA or probe choice depends on the board revision; runner defaults cover pyOCD, J-Link and LinkServer. | On-board OpenSDA/DAPLink debugger on Rev A (USB port J11 per the pinned documentation); runner defaults are LinkServer (device `MIMXRT1176xxxxx:MIMXRT1170-EVK`, core `cm7`, no reset), J-Link (`MIMXRT1176xxxA_M7`, no reset) and pyOCD (target `mimxrt1170_cm7`; the upstream documentation says it does not test or support pyOCD). |
| Console | LPUART1 through OpenSDA; jumpers J45 and J46. | LPUART1 through the on-board debugger; J31 and J32 shorted by default. The console owns LPUART1. |
| Fitted devices | Not assumed. | Not assumed. The Flash part name `is25wp128` and the sensor, display and Ethernet nodes come from the shared DTS; none was read from the board. |

Reading for the later hardware item (#155), not for this Issue:

- `west flash` and `west debug` erase and program the board's Flash. With the Rev A defaults above, an image written with the wrong boot configuration or at the wrong address can leave the board unable to boot, and the pinned documentation offers no recovery procedure for that case. No programming is approved by this review.
- Before any programming, identify the PCB revision and silkscreen, confirm that SW1 and the J31/J32 jumpers are as described, record which probe firmware is on the on-board debugger, and decide the recovery path (an external probe or a different boot mode) in advance.
- The debug runners default to no reset, which is a property of the runner arguments, not a statement about what a debug session does to the target.

## Recorded limits

Criterion 5 of Issue #33. What this software scope does not establish for the RT1170-EVK:

- No physical evidence of any kind (boot, serial, GPIO, I2C, SPI, network, timing). Hardware verification is Issue #155.
- Cross-builds compile and link only. The GPIO, I2C and SPI consumers are built with overlays that use the board's own labels (`user_button`, `arduino_i2c`, `arduino_spi`); no pin routing, polarity, bus, chip-select or repeated-start behaviour was observed.
- The SoC part number is Zephyr's configuration, and the mapping from the PCB marking Rev A1 to Zephyr revision `A` is not independently verified.
- Fitted components, the Flash part, board straps, boot mode and debug path are source assumptions.
- Flash persistence, erase and program behaviour, and recovery are not qualified. No Flash or boot overlay is used, and the RT1060 partitions are not copied.
- Crux System, Serial, Logging and NetIf are not enabled for this board; their bindings accept only RT1060-EVK and `native_sim`, as the integration gaps above record.
- Target timings, stack and memory use under load were not measured.
- Image hashes differ across CI builds of the same source, and a same-commit rebuild was not run.
- Upstream board support (Ethernet, display, camera, sensors) is not evidence that those peripherals are usable through Crux.

## Remaining evidence

- Rebuild the same commit, on a developer machine or in another CI run, and
  confirm that the image hashes are identical; the comparison above covers
  different commits of the same build-relevant source only. Record the
  identification again when the Zephyr pin, the toolchain or the configuration
  changes. Review a watchdog binding only if a separate System-enabled application
  becomes part of the target scope; it does not block this probe-only build.
- Verify the selected Rev A hardware revision and fitted components before any
  physical test. Confirm boot mode, image format/address, debug path, and
  programming/erase risks before requesting any board operation.
- Establish which UART, GPIO, and network resources are routed and safe for
  the intended consumer; do not infer this from SoC peripherals or EVKB data.
- After separate authorization, record boot, serial, network, GPIO, and timing
  evidence on the physical board. Simulator and cross-build results are
  software evidence only.
- Keep RT1060 and RT1170 consumers on common portable source and rerun the
  native-interface checks after the RT1170 port is added.

Of the criteria of Issue #33, criteria 2 and 5 are addressed by the review and limits above with software evidence only; criterion 3 (physical evidence) is deferred to Issue #155 and is not claimed.
