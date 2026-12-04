# MCUboot size of the eMMC and NOR boot compositions, build only

For developers who budget MCUboot's flash and RAM on an i.MX RT1062 board. It records the static size of MCUboot in the eMMC composition (RAM-resident, slots on the `crux,flash-disk` driver) and in the NOR composition, both in RAM load with revert. It answers decision D5 of the [eMMC backend prototype](../../../boot-emmc-backend-prototype.md#decisions) by build only.

**Result:** the eMMC MCUboot uses 85,760 B of its 458,496 B RAM region (18.70%), code included, and its padded eMMC boot image is 67,584 B. The NOR MCUboot uses 55,004 B of its 128 KiB flash partition, 14,784 B of RAM and 10 KiB of ITCM.

**No eMMC support claim.** These are linker results of cross-builds. No image ran on a board.

## What ran

| Field | Value |
| --- | --- |
| CI run | [47257285641](https://github.com/wonny-labs/crux/actions/runs/47257285641), workflow `ci`, scheduled run on `main`, 2026-12-04, conclusion success |
| Head of that run | `9732a13cf3a1dd6e61a3e4fd62d3c5c2569a3b7a` |
| Zephyr | v4.5.0, `41d10b59730406bbab4ca9f1fbbe9e96aafb4966` (`west.yml` at that head) |
| MCUboot | `725d63c9d5bc1bb572d802e7a768daf504186daf` (`west.yml` at that head) |
| Board | `mimxrt1060_evk@B//qspi`, with the eMMC overlays for the eMMC composition (the reference board has no eMMC) |
| eMMC build | Check `boot-composition-emmc` of job `zephyr / zephyr storage`: `scripts/test-boot-composition-emmc.sh` |
| NOR build | Check `boot-composition` of job `zephyr / zephyr runtime`: `scripts/test-boot-composition.sh` |

Both scripts run `west build --sysbuild -p always` with `SB_CONFIG_BOOTLOADER_MCUBOOT=y`, `SB_CONFIG_MCUBOOT_MODE_RAM_LOAD_WITH_REVERT=y` and `SB_CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=y`; the eMMC script adds the four files in `zephyr/boot/boards/mimxrt1060_evk_mimxrt1062_qspi_B/emmc/`. The table below is the linker's memory table of the MCUboot image in each log.

Between that head and the commit that adds this record, the sources of the MCUboot build did not change: `west.yml`, the Zephyr SDK version (1.0.1) and `tests/boot_fixture/` are the same, and under `zephyr/` and the two build scripts `git diff 9732a13c..` touches only `zephyr/boot/make_emmc_boot_image.py`, the `--allow-test-key` flag of `scripts/test-boot-composition-emmc.sh`, and the slot offsets of the two eMMC overlays. CI tooling changed in that range. The offsets move the slots on the eMMC and do not change MCUboot's code or RAM (Inference: the sector count and slot size stay the same).

## Results

| Image | Region | Used | Region size | Use |
| --- | --- | --- | --- | --- |
| eMMC MCUboot | RAM (`mcuboot_sram`, OCRAM2) | 85,760 B | 458,496 B | 18.70% |
| eMMC MCUboot | FLASH | 0 B | 128 KiB | 0% (no XIP; the image runs from RAM) |
| eMMC MCUboot | ITCM, DTCM | 0 B | 128 KiB each | 0% |
| eMMC boot image | `mcuboot.emmc.bin`, padded to 512 B | 67,584 B | — | — |
| NOR MCUboot | FLASH (boot partition) | 55,004 B | 128 KiB | 41.96% |
| NOR MCUboot | RAM | 14,784 B | 524,032 B | 2.82% |
| NOR MCUboot | ITCM | 10 KiB | 128 KiB | 7.81% |

The eMMC MCUboot's RAM figure holds its code, data, stack and bss in one region, so it does not compare one-to-one with the NOR MCUboot's flash and RAM. A per-symbol split needs `ram_report` and `rom_report` (see below).

## How to repeat

In the Dev Container, with a west workspace as `README.md` describes (a local build needs about 10 GiB of free disk):

```sh
scripts/test-boot-composition-emmc.sh
scripts/test-boot-composition.sh
west build -d build/zephyr/boot-composition-emmc/mcuboot -t ram_report
west build -d build/zephyr/boot-composition-emmc/mcuboot -t rom_report
```

**Label:** standard. The memory table is the linker's `--print-memory-usage` output, which Zephyr passes with `CONFIG_OUTPUT_PRINT_MEMORY_USAGE` (`CMakeLists.txt` and `cmake/linker/ld/linker_flags.cmake` at v4.5.0). `ram_report` and `rom_report` are Zephyr's footprint targets (`doc/develop/optimizations/tools.rst` at v4.5.0), which a sysbuild runs per image. The two report targets were not run for this record.

## What this does not cover

- The stack peak and heap use at run time, the boot time, and MCUboot reading slots on an eMMC. They need a board with an eMMC and their own approval; never the EVKB, which has no eMMC.
- The page size (prototype D6) and the device's timeouts (prototype D9).
- A per-symbol split of the size.
