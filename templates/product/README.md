# Application template

This page is for a product team that starts a product on Crux. Copy this folder once, follow [Start a product](#start-a-product), and you have a product repository that builds and runs on `native_sim` and builds for the reference board.
The application is framework based: `app/` passes the product's descriptor to the framework, which is part of the Zephyr module `crux`. The copy imports Crux with west at a pinned commit, so a Crux fix reaches the product when it moves that pin.
A product that builds on Crux Core without the framework has no template of its own: [Choose a starting point](#choose-a-starting-point) compares the two.

The [Product Composition Guide](https://github.com/wonny-labs/crux/blob/main/docs/product-composition.md) (`docs/product-composition.md` in `crux`) explains the choices.
The links to `crux` on this page point at its `main` branch, which may be newer than the Crux revision that a copy pins in `west.yml`; read the page at that revision in the workspace's `crux` folder.

## Choose a starting point

Crux has two starting points for a product: this application template, and the [Core product sample](https://github.com/wonny-labs/crux/blob/main/samples/core_product/README.md) (`samples/core_product` in `crux`) for a product that uses Crux Core without the framework.

| | Application template | Core product sample |
| --- | --- | --- |
| Application example | `app/`: `main()` passes the product's descriptor to the framework, which starts the services | `common/` holds a plain C domain with one port; `zephyr/` is a Zephyr application that owns the threads and is the only caller of the domain. No framework |
| Own repository layout | Yes: the folder is copied once as the product repository ([What the copy holds](#what-the-copy-holds)) | No: it is a folder of `crux`, built from the root of the Crux repository |
| West manifest and pin | `west.yml` imports Crux's manifest, and `update-crux-pin.py` pins Crux by a full commit SHA | None: it builds in Crux's own west workspace |
| Steps to create the product repository | [Start a product](#start-a-product) | None |
| Board support | One application for every board, with board files for `native_sim` and the RT1060-EVKB; a new board needs the devicetree roles in [Boards](#boards) | Runs on `native_sim/native/64`. CI also builds it for the board under test (`scripts/test-product-template.sh`). It has no board files |

## What the copy holds

| File | Purpose |
| --- | --- |
| `west.yml` | The west manifest of the product repository: Crux, which holds the framework, with Zephyr and the modules through Crux's manifest, and comments for a product-only module and an override |
| `app/src/main.c` | `main()`, which passes the product's descriptor to the start function of `<crux/framework.h>` |
| `app/src/app.c`, `app/src/app.h` | The product's descriptor with its four entries (`init`, `start`, `stop`, `safe_state`): the place for the product's own work |
| `app/prj.conf` | The configuration on every board: the framework's Kconfig symbol and the services |
| `app/prj_wolf_ssh.conf`, `app/boards/native_sim_native_64_wolf_ssh.conf` | The configuration on the Wolf profile, in place of `prj.conf` and the `native_sim` board file: SSH with the command line and SFTP, and no web management. See [Serve SSH and SFTP](#serve-ssh-and-sftp) |
| `app/boards/native_sim_native_64.conf`, `.overlay` | The values of `native_sim`, for development and CI only |
| `app/boards/mimxrt1060_evk_mimxrt1062_qspi.conf`, `.overlay` | The values of the reference board, the RT1060-EVKB (`mimxrt1060_evk@B/mimxrt1062/qspi`) |
| `app/sysbuild.conf`, `app/sysbuild/mcuboot.conf`, `.overlay` | The [signed build](#build-a-signed-image) with MCUboot on the reference board, read only by `west build --sysbuild` |
| `app/testcase.yaml` | The first test, a starting point for the product's own: Twister runs the application on `native_sim` and checks that `init` and `start` ran |
| `check_domain_includes.py` | The include check of the whole product repository (`--product`), described in [Check the whole product repository](#check-the-whole-product-repository) |
| `RELEASE.md` | A [release record](RELEASE.md) to copy for each release: dependency inventory, routes for modified upstreams, vendor kits, build environment, support period, release steps, bundle contents, revision and checks |
| `.gitignore` | Keeps `build/` out of the source tree that the build record hashes |
| `zephyr/module.yml`, `drivers/`, `dts/bindings/`, `boards/`, `tests/` | The driver kit: the repository as a Zephyr module with an example driver, its emulator and tests, and an example board. See [drivers/README.md](drivers/README.md) and [Writing a product driver](https://github.com/wonny-labs/crux/blob/main/docs/writing-a-product-driver.md) |

## Start a product

You need the tools of Crux's [Getting started](https://github.com/wonny-labs/crux/blob/main/docs/getting-started.md) page and a clone of `crux` at the commit to start from, in a folder named `crux`.

- **Where.** Make a new, empty folder, for example `~/products`, clone `crux` into it, and run the commands below in it.
  That folder must not be inside another west workspace: otherwise `west init` stops with "already initialized".
  So do not use the parent folder of a Crux development clone: the set-up of Crux makes that folder a west workspace.
  Unset `ZEPHYR_BASE` if it points into a west workspace: west also searches from it, and stops with "already initialized" when it does.
- **Not in the Dev Container.** In Crux's Dev Container, `/workspace` is Crux's own west workspace, so the product workspace cannot be under it.
  The container keeps only `/workspace` and its named volumes across a rebuild (`workspaceMount` and `mounts` in `.devcontainer/devcontainer.json` in `crux`): a product workspace anywhere else in the container, such as the home folder of the container's user, is lost when the container is rebuilt.
- **Where Crux comes from.** The copy's `west.yml` has the `crux` remote, whose `url-base` is `https://github.com/wonny-labs`, and west fetches Crux from `<url-base>/crux` (west v1.5.0, `west/manifest.py`).
  If your clone of `crux` comes from another server, set that `url-base` in `product-workspace/product-x/west.yml` to the address that holds the `crux` repository there, without `/crux`. Do it after the `cp` command and before `west update`.
  The commented `acme` remote in the same file shows the form.

```sh
mkdir product-workspace
cp -R crux/templates/product product-workspace/product-x
python3 crux/scripts/update-crux-pin.py --manifest product-workspace/product-x/west.yml --to "$(git -C crux rev-parse HEAD)"
cd product-workspace
git -C product-x init
git -C product-x add .
git -C product-x commit -m "feat: start product-x"
west init -l product-x
west update
```

The third command pins the copy before anything is built: it writes the full commit SHA of your clone as the revision of `crux` in `product-x/west.yml`. The first time, it also writes that SHA as `template-revision` under `self: userdata`, the record of the Crux commit that the copy was made from.
`west update` then fetches Crux, with its framework, at that commit, and Zephyr and the modules at the commits that Crux's own `west.yml` pins.

Check the pins, then build and run, from `product-workspace`:

```sh
west crux-pins
west build -b native_sim/native/64 -d product-x/build/native_sim product-x/app -t run
west build -b 'mimxrt1060_evk@B//qspi' -d product-x/build/evkb product-x/app -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON
west twister -T product-x/app -p native_sim/native/64
```

`west crux-pins` compares the workspace with the revisions Crux pins, and fails on a difference with no declared reason.
On `native_sim` the log shows `product: init` and `product: start` after the framework's start-up steps; stop the program with Ctrl+C.
The build warns if the workspace uses another Zephyr release, and `-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON` stops it.
To give the product another name, rename `product-x` in `west.yml` (`self: path`), in `zephyr/module.yml` and in the commands.

## Move the Crux pin

Run the same script with the new commit, then `west update`, or let the pin bot of [Keeping the Crux pin current](https://github.com/wonny-labs/crux/blob/main/docs/product-dependencies.md#keeping-the-crux-pin-current) do it:

```sh
python3 crux/scripts/update-crux-pin.py --manifest product-x/west.yml --to "$(git -C crux rev-parse HEAD)"
```

It moves the revision and keeps `template-revision`. Without `--to` it takes the head of `main` of the Crux remote.
Read the Crux commits between the two revisions first (`git -C crux log OLD..NEW`): an incompatible change carries a `BREAKING CHANGE:` footer with its upgrade steps.
For each release, copy `RELEASE.md` and fill it in. For a product that compiles vendor kits, its kit section follows [Vendor kits across repositories](https://github.com/wonny-labs/crux/blob/main/docs/vendor-kits.md) (`docs/vendor-kits.md` in `crux`).

## What reaches a copy

- The framework reaches the copy with Crux, when the product moves its pin.
- Later changes to this template folder never reach a copy. A copy has no Git link to `crux`, as a repository made from a GitHub template repository has none to its template.
- The copy depends on the framework only through `<crux/app.h>` and the other headers of `framework/include/`, the start function, the Kconfig symbol `CONFIG_CRUX_FRAMEWORK` and the build options. They are a framework interface ([ADR-0032](https://github.com/wonny-labs/crux/blob/main/docs/decisions/0032-one-repository-for-crux-and-its-framework.md#decisions) M4). Their tier is in the framework row of [Component readiness](https://github.com/wonny-labs/crux/blob/main/docs/component-readiness.md#readiness-table) (`docs/component-readiness.md` in `crux`), and what each tier lets change is in [ADR-0001 section 4.1](https://github.com/wonny-labs/crux/blob/main/docs/decisions/0001-application-boundary-and-api-stability.md#41-tiers). No framework header carries a `Status:` line yet.
- `template-revision` tells you which version of this folder to compare when you want to adopt a later template change by hand.

## Boards

The application is the same for every board: the board is the `-b` argument of `west build`, and `west config build.board <board>` sets a default for a workspace.
Put what one board needs in `app/boards/<board>.conf` and `app/boards/<board>.overlay`, where `<board>` is the board target with `/` replaced by `_` and without the revision, for example `native_sim_native_64` for `native_sim/native/64` and `mimxrt1060_evk_mimxrt1062_qspi` for `mimxrt1060_evk@B/mimxrt1062/qspi`. The build command above writes it as `mimxrt1060_evk@B//qspi`: a board with one SoC may leave the SoC out, and Zephyr fills it in (Zephyr "Board terminology"). Zephyr ignores a file under any other name, such as `native_sim.conf` (Zephyr `cmake/modules/extensions.cmake`, `zephyr_build_string()`). Keep `prj.conf` free of board values.
A new board needs the devicetree roles that the framework looks up: the aliases `crux-serial0` (console) and `crux-watchdog0` (watchdog), the `chosen` node `zephyr,log-uart` (logging) and the fstab node label `crux_framework_storage` (storage).
Kconfig in this repository depends on generic or `DT_HAS_<compatible>_ENABLED` symbols, as `drivers/sensor/example_temp/Kconfig` does, never on a board or SoC symbol.
The [porting guide](https://github.com/wonny-labs/crux/blob/main/docs/porting-to-a-new-board.md#board-neutral-conventions) (`docs/porting-to-a-new-board.md` in `crux`) lists the conventions with their Zephyr references.

## Serve SSH and SFTP

SSH runs only on Crux's Wolf profile, so it replaces web management: `app/prj_wolf_ssh.conf` is the whole configuration, in place of `prj.conf`.
With it the framework starts the Crux SSH server after the serial command line, with the command line over SSH and an SFTP area named `files` (`CONFIG_CRUX_FRAMEWORK_SSH`).
An SSH session has the built-in commands of Crux (`help`, `logout`, `passwd` and the account commands). The framework's own commands, such as `status`, `reboot` and `factory reset`, run on the serial console only.
The framework adds the file permissions to two kinds of role only: a role with `access.manage`, such as the administrator, reads and writes the area, and a role with `status.read`, such as the read-only role, reads it. A product may grant `file.read` or `file.write` to any role itself, in its policy; otherwise any other role has no access to the area.
A factory reset stops SSH, which ends every session, and then removes everything below the area's directory, subdirectories included.

- **Licence.** wolfSSL, wolfPSA and wolfSSH are GPL-3.0-or-later or commercial. An image that links them is under GPL-3.0-or-later unless the product holds a commercial licence for all three. Decide this before you ship.
- **Manifest.** Remove `wolfssl`, `wolfssh` and `wolfpsa` from `name-blocklist` in `west.yml`, then run `west update`.
- **Build.** `west build -b native_sim/native/64 -d product-x/build/ssh product-x/app -- -DFILE_SUFFIX=wolf_ssh`. Zephyr then takes `prj_wolf_ssh.conf` and `boards/native_sim_native_64_wolf_ssh.conf` in place of `prj.conf` and `boards/native_sim_native_64.conf`, and keeps the board overlay. Do not use `-DCONF_FILE`: Zephyr then reads no board file.
- **Other boards.** Only `native_sim` has a `_wolf_ssh` board file. The reference board's file sets the web listen address, so a board build needs its own `boards/<board>_wolf_ssh.conf` without it first. No board image with SSH has been built from this template.
- **First login.** On the device's serial console, make the first account with `!setup`, then compare the host key fingerprint in the log line `ssh started on port 22 host key SHA256:...` with what the SSH client shows. On `native_sim` the console is an emulated UART that no terminal reaches, so the template's `native_sim` build cannot make the first account; Crux's scenario `tests/framework/ssh` types the setup from its own source.

## Make a product build

`app/prj.conf` is a development configuration: with `boards/native_sim_native_64.conf` it runs with the simulator's test entropy (`CONFIG_FAKE_ENTROPY_NATIVE_SIM`) and starts without a watchdog (`CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG`).
A product build, on the product's board, follows criteria 19 and 38 of the framework specification:

- It has none of `CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG`, `CONFIG_FAKE_ENTROPY_NATIVE_SIM`, `CONFIG_TEST_RANDOM_GENERATOR`, `CONFIG_CRUX_DEVELOPMENT_IMAGE`, `CONFIG_SHELL`, `CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS` and the debug snippet.
- It keeps `CONFIG_TASK_WDT_HW_FALLBACK=n`, `CONFIG_STACK_CANARIES=y` and, where the SoC supports it, `CONFIG_HW_STACK_PROTECTION=y`, with a watchdog timeout inside the range of its watchdog.
- It stores its data on a persistent medium in place of the RAM disk, and sets its own MAC address, IP address and SNTP server.

The reference board files already meet the first two rules; the `native_sim` files never do.

## Build a signed image

A product image boots through MCUboot, which checks the signature of the application before it runs it. Sysbuild builds MCUboot and the application as two images and signs the application, from `product-workspace`:

```sh
west build --sysbuild -b 'mimxrt1060_evk@B//qspi' -d product-x/build/signed product-x/app -- \
    -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON
```

- **What it reads.** `app/sysbuild.conf` turns MCUboot on in RAM load with revert, with ECDSA P-256 signatures, the mode of Crux's [boot composition](https://github.com/wonny-labs/crux/blob/main/docs/boot-composition.md) for this board. `app/sysbuild/mcuboot.conf` and `app/sysbuild/mcuboot.overlay` hold MCUboot's values on the RT1060-EVKB. `app/sysbuild/mcuboot.conf` also sets `CONFIG_BUILD_OUTPUT_META=y`, so the MCUboot image writes the build record `zephyr.meta` that its SBOM needs ([MCUboot image](https://github.com/wonny-labs/crux/blob/main/docs/product-composition.md#mcuboot-image)). MCUboot runs from the QSPI Flash and keeps its RAM in OCRAM2, so copying the application into the SDRAM cannot overwrite it. MCUboot shares no boot data with the application, because Crux's boot composition keeps that data where the template keeps the framework's retained region. `west.yml` switches on the group `crux-boot`, which fetches MCUboot.
- **What it writes.** `build/signed/mcuboot/zephyr/zephyr.bin` is MCUboot. `build/signed/app/zephyr/zephyr.signed.bin` is the signed application, and `zephyr.signed.confirmed.bin` beside it is the same image padded to its slot and marked confirmed.
- **The key.** This command names no key, so Zephyr signs with MCUboot's published development key and logs a warning. That key is public: never program or ship an image signed with it. A product signs with its own key, kept outside every repository, and adds `-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"<key>\"` with the key's absolute path. [Signed release](https://github.com/wonny-labs/crux/blob/main/docs/product-release.md#signed-release-with-sysbuild-and-mcuboot) has the release commands.
- **Only with `--sysbuild`, only on the board.** Sysbuild reads these files only for `west build --sysbuild`, so the `native_sim` build and its Twister test stay as they are. There is no MCUboot for `native_sim`, so do not set `west config build.sysbuild True` in a workspace that builds for `native_sim`.
- **Another board.** The values in `app/sysbuild/` are the RT1060-EVKB's. A product on another board replaces them with its own, as [porting to a new board](https://github.com/wonny-labs/crux/blob/main/docs/porting-to-a-new-board.md) says for the boot files.

Build only: no board has booted, loaded or reverted these images, and CI signs them only with the development key; see "Not verified" in [Signed release](https://github.com/wonny-labs/crux/blob/main/docs/product-release.md#signed-release-with-sysbuild-and-mcuboot).

## Check the whole product repository

A product repository checks all its C and C++ sources with `--product`. Run it from the repository root, in CI and before a review. It needs Python 3.9 or later and nothing else.

```sh
python3 check_domain_includes.py --product .
```

It reads every C and C++ source file under the root, lexically, and applies two rules:

- **Everywhere** it fails on `<crux/thread.h>`, `<crux/sync.h>`, `<crux/queue.h>` and `<crux/serial.h>`. Other code may include `<zephyr/...>` headers, the composition interfaces and the other public Crux headers.
- **In `domain/`**, a folder of plain C product logic with no thread and no lock, it also fails on every `<zephyr/...>` header, the composition interfaces `<crux/NAME_zephyr.h>` and `<crux/NAME_linux.h>` and includes it cannot read. `domain/` is the default and is used only if it exists; the application template has none. Name other plain C directories with `--domain DIR`, once for each. The [Core product sample](https://github.com/wonny-labs/crux/blob/main/samples/core_product/README.md) shows such a domain; the script's header comment has the full rules.

Code that already uses a frozen header and has not moved yet is listed once with `--exclude PATH`, relative to the root, so that the check can run in CI and still catches every new use. Remove the entry when the code moves to Zephyr.

```sh
python3 check_domain_includes.py --product . --exclude app/src/legacy_threads.c
```

The check is lexical. For code that is compiled, the opt-in compiler warning of the frozen headers is the second layer: it sees what the preprocessor sees, including a header that a macro or another header pulls in. Define `CRUX_WARN_FROZEN_HEADERS` for a target that compiles only the product's own sources, as in [Choosing an API](https://github.com/wonny-labs/crux/blob/main/docs/choosing-an-api.md#frozen-for-new-product-code-thread-sync-and-serial).

```cmake
target_compile_definitions(product_adapters PRIVATE CRUX_WARN_FROZEN_HEADERS)
```

The warning is silent in the targets that Crux's own CMake creates. A Zephyr image usually adds the sources of Crux services to `app`. Those sources include frozen headers on purpose, so they warn if you define the macro on `app` (and fail under the template's `-Werror`). Put the product's adapters in their own library, or accept the warnings from Crux's sources, and rely on `--product` for `app`.

An adapter that calls Zephyr kernel objects (for example `k_msgq_*`) is the exception to that advice. Make it a source of the `app` target (`target_sources(app PRIVATE ...)`) and rely on `--product` for it, because the warning guard cannot be defined on `app`. Built as a plain `STATIC` library it can fail to link; see [Writing a product driver](https://github.com/wonny-labs/crux/blob/main/docs/writing-a-product-driver.md#static-libraries-and-kernel-objects).

`--domain DIR` resolves a quoted include only relative to the including file and to `DIR`, never through an include path. A layout with `include/` beside `src/`, where `#include "name.h"` is found through an include path, therefore fails, even though the header is inside `DIR`. Either spell the include relative to `DIR` (`"include/name.h"`), or leave that directory out of `--domain`. Leaving it out keeps only the frozen-header rule for it, so `<zephyr/...>` includes there are not caught.

## Why the application template is shaped this way

| Choice | Basis |
| --- | --- |
| The product repository is the west manifest repository and names everything it builds with | *Standard*: west "Workspaces", topology T2; Zephyr "Application Development" recommends starting from the `example-application` workspace application |
| A product workspace sits outside every other west workspace | *Standard*: west looks for a workspace from the current folder upwards and then at `ZEPHYR_BASE` (west "Basics"), and `west init` stops with "already initialized" when it finds one (west v1.5.0, `west/app/project.py`) |
| Crux, with the framework, is pinned by a full commit SHA before the first build | *Standard*: the west manifest documentation says that a branch revision does not give reproducible `west update` results ("Manifest Imports") |
| Zephyr and the modules come through the import of Crux's manifest | Decision (framework specification section 7.5): the copy builds with the Zephyr that Crux verified, as the framework's product integration check does |
| The template follows `main` and the first step pins it | *Project-specific workaround*: a manifest cannot name the commit that holds it |
| The Mbed TLS group is switched on in the manifest | *Standard*: west `group-filter`; the import of Crux blocks the wolf projects of that group by name |
| Board values live in `app/boards/<board>.conf` and `.overlay` | *Standard*: Zephyr "Setting Kconfig configuration values", `boards/<BOARD>.conf` of the application |
| The signed build is a sysbuild build with MCUboot, configured by `app/sysbuild.conf` | *Standard*: Zephyr "Sysbuild" (v4.5.0): sysbuild reads `sysbuild.conf` in the application folder, `SB_CONFIG_BOOTLOADER_MCUBOOT=y` adds MCUboot, and `sysbuild/mcuboot.conf` and `sysbuild/mcuboot.overlay` beside the application configure it |
| RAM load with revert and ECDSA P-256 | *Documented but optional*: two of the modes and signature types of Zephyr's `share/sysbuild/images/bootloader/Kconfig`. Chosen to match Crux's [boot composition](https://github.com/wonny-labs/crux/blob/main/docs/boot-composition.md), which builds them for the reference board; its update mode is not an adopted decision |
| No key in the repository; the product passes its own with `SB_CONFIG_BOOT_SIGNATURE_KEY_FILE` | *Standard*: the sysbuild key option of Zephyr v4.5.0 (`share/sysbuild/images/bootloader/Kconfig`), whose default is MCUboot's published development key |
| MCUboot shares no boot data with the application | *Project-specific workaround*: Crux's boot composition keeps the shared data where the template keeps the framework's retained region, and the template has no update agent that would read it |
| The first test is a Twister console harness | *Standard*: Zephyr "Test Runner (Twister)", `harness: console` |
| The copy records `template-revision` under `self: userdata` | Decision; *documented but optional*: west manifest `userdata` |
| Template application sources include only the framework's interface headers, ISO C and public Crux headers | Decision (framework specification sections 7.3 and 7.5, criterion 48) |
| One template application, `app/` with `src/main.c` and `src/app.c` | Decision (ADR-0032 M2) |

The rules behind these choices are in the framework's [specification](https://github.com/wonny-labs/crux/blob/main/docs/framework/design/framework-spec.md), section 7.5, and its [overview](https://github.com/wonny-labs/crux/blob/main/docs/framework/design/framework.md#how-a-product-joins).

## Style checks and contribution guide

Format, patch-style and include checks that run from a product root, and an advisory clang-tidy run on target code, are in [style/README.md](style/README.md). [CONTRIBUTING.md](CONTRIBUTING.md) is a contribution guide to copy to the product root: commits, pull requests, checks, independent review, protected paths and hardware operations.
