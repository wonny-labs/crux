# Boot composition: MCUboot with an application (build only)

> **Status:** Current. The documented interface of the MCUboot RAM load composition for the RT1060-EVK Rev B. The argument set and the file paths are the documented interface; the slot sizes are provisional (see the WP1a evidence record), and neither the update mode nor MCUboot's crypto backend is an adopted decision (see the plan). The RT1170-EVK is not covered.
> **Verified:** By build, in CI: the published argument set configures, builds, signs the application with MCUboot's public test key and passes `imgtool verify`. Evidence: the [WP1a evidence record](evidence/boot-composition/wp1a-evidence.md) and the CI job named in the first table row.
> **Not verified:** Anything on a board. Nothing was programmed or booted, so the boot ROM, the jump into the image, confirm, revert and how MCUboot treats the padded confirmed image are Not verified (see the end of this page).
> **Read this first / then:** the [boot overview](boot-overview.md), then the table below, then the [secure boot development plan](plans/secure-boot-development-plan.md).

This page is a build recipe for work package WP1a of [issue #296](https://github.com/wonny-labs/crux/issues/296). It is **build-only**: nothing here was programmed, booted or run on a board, and a successful build does not show that the boot loader accepts the image. The evidence, with the source line of every sysbuild mechanism it relies on, is in [the WP1a evidence record](evidence/boot-composition/wp1a-evidence.md). Statements carry one of these labels: **Verified by build** (read from the output of a build that exited 0), **Verified by command** (the same for a `west` command, a configure or a test), **Inference** (derived, not run) and **Not verified**.

## What this is

A product that wants a boot loader builds its application with [sysbuild](https://docs.zephyrproject.org/latest/build/sysbuild/index.html), which builds MCUboot and the application as two images and signs the application. The composition is a set of arguments to `west build`. It adds files that Crux keeps in this repository, so the product copies nothing. It does not change the [reference composition](../tests/time_periodic/README.md), which keeps building without a boot loader.

The first composition is RAM load with revert on the RT1060-EVK Rev B (`mimxrt1060_evk@B//qspi`): MCUboot is configured to run from the QSPI Flash, validate the signed image in slot 0, copy it to the SDRAM, jump to it and revert an image that is not confirmed. That behaviour is the intent of the configuration and is **Not verified** (see the end of this page).

## Prerequisites

| Need | How | Status |
| --- | --- | --- |
| MCUboot source at the revision Zephyr pins | Either `west config manifest.group-filter -- +crux-boot` in the workspace, or `group-filter: [+crux-boot]` in the product's own manifest, then `west update mcuboot`. Both **replace** a filter set the same way, so a workspace that also uses the secure management stacks lists both groups, for example `+crux-secure-management,+crux-boot` for `west config`. The group is in [`west.yml`](../west.yml) and described in the [Product Composition Guide](product-composition.md#composition) (pull request #339). Do not add a plain `mcuboot` entry to the manifest, and do not pass MCUboot as an extra Zephyr module: MCUboot comes only through the west group, as `scripts/test-boot-composition.sh` does. Crux itself is a different case: the argument set below passes it with `-DZEPHYR_EXTRA_MODULES=<crux>`, the older spelling of `EXTRA_ZEPHYR_MODULES` that Crux's scripts use ([build guide](build.md)). | **Verified by command:** the group, its fetch and `west crux-pins` in a scratch workspace, and a sysbuild `--cmake-only` configure with no MCUboot module argument, which exits 0 with the group on and exits 1 with it off. **Verified by build:** the published argument set below (group route, no key argument, no module argument), built by [`scripts/test-boot-composition.sh`](../scripts/test-boot-composition.sh) (which also passes `-p always` and `-DPython3_EXECUTABLE`, neither of which changes the composition) in the `runtime` shard of CI at `58d012393555` ([run 43665141488, job 132662729107](https://github.com/wonny-labs/crux/actions/runs/43665141488/job/132662729107)): MCUboot 51668 bytes, signed application 33051 bytes, `imgtool verify` with the public test key succeeds. The earlier full build used `-DEXTRA_ZEPHYR_MODULES`, a plain MCUboot clone at the same revision and the key argument. |
| imgtool and its Python packages | A Python environment that has what imgtool imports, for example `cryptography`, `cbor2`, `intelhex` and `click`, besides what `west` needs. | **Inference:** the Python of the unmodified Dev Container bootstrap has no `cryptography` and no `cbor2`, which imgtool imports, so the signing step would fail there. The builds below used a separate virtual environment. `scripts/test-boot-composition.sh` instead runs `python3 -m pip install -r <workspace>/bootloader/mcuboot/scripts/requirements.txt` (`CRUX_PYTHON` selects another interpreter) after `west update mcuboot`; run outside CI it also adds `+crux-boot` to `manifest.group-filter`, so it changes the local workspace. |
| Zephyr SDK | The Dev Container's. | **Verified by build:** the builds below ran on Zephyr v4.4.2 with SDK 1.0.1, `arm-zephyr-eabi-gcc` 14.3.0. |

## The argument set

The arguments below are the interface of the composition. The four files live in the Crux module, in `zephyr/boot/boards/<board>/` ([evidence, section 4](evidence/boot-composition/wp1a-evidence.md#4-layout-of-the-composition-files-owner-decision)). `<crux>` is the checkout of this repository, `<app>` is the application directory of the product and `<image>` is the **base name of that directory**: sysbuild names the main image after it (`share/sysbuild/cmake/modules/sysbuild_images.cmake:29-30` in the pinned Zephyr), so the boot fixture in `tests/boot_fixture/zephyr`, which the check script builds, is the image `zephyr`.

```text
west build --sysbuild -b 'mimxrt1060_evk@B//qspi' <app> -d <build> -- \
  -DZEPHYR_EXTRA_MODULES=<crux> \
  -DSB_CONFIG_BOOTLOADER_MCUBOOT=y \
  -DSB_CONFIG_MCUBOOT_MODE_RAM_LOAD_WITH_REVERT=y \
  -DSB_CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=y \
  -Dmcuboot_EXTRA_CONF_FILE=<crux>/zephyr/boot/boards/mimxrt1060_evk_mimxrt1062_qspi_B/mcuboot.conf \
  -Dmcuboot_EXTRA_DTC_OVERLAY_FILE=<crux>/zephyr/boot/boards/mimxrt1060_evk_mimxrt1062_qspi_B/mcuboot.overlay \
  -D<image>_EXTRA_CONF_FILE=<crux>/zephyr/boot/boards/mimxrt1060_evk_mimxrt1062_qspi_B/app.conf \
  -D<image>_EXTRA_DTC_OVERLAY_FILE=<crux>/zephyr/boot/boards/mimxrt1060_evk_mimxrt1062_qspi_B/app.overlay
```

- **Files.** The four files exist at these paths. Their content is identical to the files of [`evidence/boot-update/trial-inputs/`](evidence/boot-update/trial-inputs/) that the earlier builds used, and a test in `tests/build/test_boot_composition.py` keeps it so. The `.conf` and `.overlay` files are board-level: they place the boot-information region, move MCUboot's RAM to OCRAM2 and point its executable window at the SDRAM. They hold nothing of an application.
- **A product's own files.** The two `EXTRA` lists are merged with the image's own files, so a product adds its own files to the same argument, separated by a semicolon. Sysbuild's automatic pick-up of files beside the application (`sysbuild/<image>.conf` and `sysbuild/<image>.overlay`, `share/sysbuild/cmake/modules/sysbuild_extensions.cmake:314-357` at the pinned Zephyr v4.5.0) is skipped as a whole when `<image>_CONF_FILE` is set. Otherwise the two files are guarded separately. The `.conf` fragment is picked up only when neither `<image>_OVERLAY_CONFIG` nor `<image>_EXTRA_CONF_FILE` is set (lines 331-337), so naming Crux's `.conf` drops a product's own `sysbuild/<image>.conf` unless the product lists it too. The `.overlay` is picked up when `<image>_DTC_OVERLAY_FILE` is not set (lines 339-356), and `<image>_EXTRA_DTC_OVERLAY_FILE` does not switch that off, so a product that keeps `sysbuild/<image>.overlay` beside its application and also names it in the argument gets that overlay twice. This is **Inference** from the source; no build exercised it.
- **No key argument.** At the pinned Zephyr v4.5.0 the key option defaults to MCUboot's published test key `root-ec-p256.pem` (`share/sysbuild/images/bootloader/Kconfig:203-208`). **Verified by command:** a `--cmake-only` configure without the key argument exits 0 and logs the warning that the default key is for debug use. **Verified by build:** the full signing build without the key argument, in the CI run named in the first row of this table: the job log has the line "WARNING: Using default MCUboot signing key file, this file is for debug use" (02:15:10 UTC) and the signed image verifies with `root-ec-p256.pem`. The check also refused the image when it was verified with a key of another type (`root-rsa-2048.pem`) and when one byte of the header padding or of the payload was changed, which checks the signing tool on the build output, not a boot result. **That key is public. Images signed with it must never be programmed to a board, and no release is signed with it.** A product signs with its own key, generated and kept outside every repository, and passes it with `-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"<path>\"`. This repository holds no key and no key-generation step.
- **Board.** Only the RT1060-EVK Rev B is composed. Another board needs its own four files, and a build for it is a separate result.

## What the build produces

For the controller sample at `1447750` and Zephyr v4.4.2, built with the explicit key argument and a plain MCUboot clone (Verified by build, exit 0, 373 s in the emulated Dev Container):

| Output | Value |
| --- | --- |
| MCUboot Flash use against the 128 KiB `mcuboot` partition | 51,668 B of 131,072 B (39.42 %), headroom 79,404 B |
| MCUboot RAM | 14,656 B in OCRAM2, `0x20200000` to `0x20203940` |
| Application | 0 B Flash, 41,536 B RAM at `0x80000000` |
| Signed application image | 33,051 B (`zephyr.signed.bin`), RAM-load flag set, load address `0x80000000`, key hash of the public test key |
| `zephyr.signed.confirmed.bin` | 3,145,728 B, the slot size |

**The build also writes a padded, confirmed image.** At the pinned Zephyr v4.5.0, RAM load with revert implies `MCUBOOT_GENERATE_CONFIRMED_IMAGE` (`modules/Kconfig.mcuboot:269`), so the build runs a second imgtool command with `--pad --confirm`. The result has MCUboot's trailer magic and the confirm flag at the end of the slot, so MCUboot is expected to treat it as already confirmed (**Inference**). Neither this file nor `zephyr.signed.bin` has been booted, so how MCUboot treats either is **Not verified**. A flow that tests revert must use the unconfirmed `zephyr.signed.bin`. The [boot and update investigation](boot-update-investigation.md) relies in three places (Stage 5 section 9, decision 13 and the "Programming and debug" row) on the v4.4.0 behaviour that the default build writes no confirmed image and that RAM load with revert does not imply one. They describe Zephyr v4.4.0, where that was so. From v4.4.2 on it is not: the change is commit `81b4f441469` of 1 July 2026, which v4.4.2 carries as `c219dde148e`. The investigation carries an erratum that says so and marks those three places.

## Checking that the reference composition is untouched

The reference composition configurations of [`scripts/test-time-periodic.sh`](../scripts/test-time-periodic.sh) and [`scripts/test-controller-integration.sh`](../scripts/test-controller-integration.sh) are the guard. At revision `1447750dd3f0`, ten EVKB configurations and two `native_sim` configurations built with exit 0. The `zephyr.bin` SHA-256 and the `firmware_identity` of the EVKB images are in [the evidence record](evidence/boot-composition/wp1a-evidence.md#6-the-m7-baseline) and in [`m7-baseline-1447750.json`](evidence/boot-composition/m7-baseline-1447750.json). Rebuilding two of them at another build path gave identical hashes.

- **EVKB images:** compare `zephyr.bin` and `image_sha256` with the record. The record holds `crux-firmware-identity-v1`, so compare its `configuration_sha256` with the SHA-256 of your `.config` after `normalised_config` of `scripts/record-build-provenance.py` (the v1 step), not with the v2 field. Its digest also differs from a v2 digest ([Identity](product-composition.md#identity)).
- **`native_sim` images:** there is no `zephyr.bin`, and `zephyr.exe` differs with the build path. Compare `configuration_sha256` and the result of `scripts/check-time-periodic.py`.

## Not verified

- Booting: the ROM accepting the MCUboot layout, the jump into the application, the shared boot information, confirm and revert, and the padded image. They need a board.
- Rejection of an oversized or misaligned image by `imgtool` and MCUboot. The inspector's `fit` decision on synthetic images is a model decision ([boot image inspection](boot-image-inspection.md)), and the check against the real build output (`tests/target/check_boot_images.sh`) is called by the composition script since the change that adds this sentence (approved by the owner on 2026-11-16, #489) and has not yet run on a real build.
- Reproducibility of the bootloader and the signed output of this composition. Two clean builds of an older trial tree reproduced the unsigned binaries ([Stage 8](evidence/boot-update/stage8-reproducibility-and-signing.md)); a check of two builds of this composition is prepared and not wired ([boot reproducibility](boot-reproducibility.md)).
- The RT1170-EVK composition.
