# Trailer replay with the revert variant of MCUboot 2.5.2 — 13 December 2026

For reviewers of the MCUboot 2.5.2 pin and of the eMMC write path. It repeats the
[trailer replay record](../trailer-replay/README.md) after the trailer model moved to the request that MCUboot 2.5.2
builds for RAM load with revert.

**Conclusion: the outcomes stated in the earlier record still hold in the models.** P1 and P2 (safety) held in all
559,700 cases. With a flush after every call, or after every step, no acknowledgement property failed, as before. P7
still fails only for the `rmw` and `sector` layouts without reliable write. Every control came out as required. All
results are observations of models, as the earlier record explains; none of it is evidence about MCUboot on a device or
about an eMMC part.

## What changed in the model

MCUboot 2.5.2 at `d7a6b3d9f4e3c3781c27bf7b6c401fff9c6d4b46` (Zephyr's `v4.5-branch`) contains MCUboot commit
`37dbc31b61f1eabd9abafd7a7d119c288c62c207`. Its `boot/zephyr/include/mcuboot_config/mcuboot_config.h` defines
`MCUBOOT_BOOTUTIL_LIB_FOR_REVERT` when `CONFIG_MCUBOOT_BOOTUTIL_LIB_FOR_REVERT` is set. Zephyr v4.5.0's
`modules/Kconfig.mcuboot` selects that option for an application built for RAM load with revert. The application's
bootutil library then builds the revert variant of `boot_set_next` (`boot/bootutil/src/bootutil_public.c` at
`d7a6b3d9`). The earlier record modelled the swap variant, which the pin before (`725d63c9`) built.

| Call | Swap variant (earlier record) | Revert variant (this record) |
| --- | --- | --- |
| Test request on an unset trailer | magic, then `swap_info` (test) | magic |
| Permanent request on an unset trailer | magic, `image_ok`, then `swap_info` (permanent) | magic, `copy_done`, then `image_ok` |
| Confirm on a good magic | `image_ok` when it is unset | `copy_done` when it is unset, then `image_ok` when it is unset |
| Bad magic | an error, no write | an error, no write |

In the update paths the confirm follows the bootloader's trial, which has already written `copy_done`, so the confirm
still writes `image_ok` alone. The test request is one write shorter. The C replay through the flash-API driver
(`tests/native/emmc_flash_replay/main.c`) was changed the same way, because `run_driver_replay.py` compares its trace
with this model event by event.

## What ran

- Base: `origin/main` at `369cabdc`. The exact head is in the pull request and its review record.
- Environment: a macOS arm64 host, Python 3.9. No Docker, no `native_sim` build, no board. The driver replay on
  `native_sim` (`scripts/test-emmc-flash-disk.sh`) needs Linux and was **not** run for this record; CI runs it.
- Command, from the repository root. Exit 0, "559700 cases in 80.2 s; all required outcomes hold", 108 rows:

  ```sh
  python3 tests/native/emmc_trailer/run_trailer_replay.py --seeds 8 \
      --out docs/evidence/boot-emmc/trailer-replay-mcuboot-2.5.2/trailer-replay.json
  ```

- [`trailer-replay.json`](trailer-replay.json) is that run's output, in the format of the earlier record.
- Tests: `python3 -m unittest discover -s tests/native/emmc_trailer -p "test_*.py"`, 47 tests, OK, 114.6 s.

## Result

Failure counts per property over all cases of the group (both paths, padded and not, all models). The properties P1 to
P7, the layouts, the flush policies and the device behaviours are those of the
[earlier record](../trailer-replay/README.md#what-is-modelled).

| Flush policy | Reliable write | Layout | Device | Cases | P1 | P2 | P3 | P4 | P5 | P6 | P7 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| flush | no | native | fifo-barrier | 20858 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| flush | no | native | unordered | 22902 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| flush | no | rmw | fifo-barrier | 18914 | 0 | 0 | 0 | 0 | 0 | 0 | 128 |
| flush | no | rmw | unordered | 20922 | 0 | 0 | 0 | 0 | 0 | 0 | 128 |
| flush | no | sector | fifo-barrier | 18914 | 0 | 0 | 0 | 0 | 0 | 0 | 64 |
| flush | no | sector | unordered | 20922 | 0 | 0 | 0 | 0 | 0 | 0 | 64 |
| flush | yes | native | fifo-barrier | 1776 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| flush | yes | native | unordered | 2637 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| flush | yes | rmw | fifo-barrier | 1454 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| flush | yes | rmw | unordered | 2286 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| flush | yes | sector | fifo-barrier | 1454 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| flush | yes | sector | unordered | 2286 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| steps | no | native | fifo-barrier | 21628 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| steps | no | native | unordered | 22638 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| steps | no | rmw | fifo-barrier | 22126 | 0 | 0 | 0 | 0 | 0 | 0 | 128 |
| steps | no | rmw | unordered | 20394 | 0 | 0 | 0 | 0 | 0 | 0 | 128 |
| steps | no | sector | fifo-barrier | 22126 | 0 | 0 | 0 | 0 | 0 | 0 | 64 |
| steps | no | sector | unordered | 20394 | 0 | 0 | 0 | 0 | 0 | 0 | 64 |
| trailer | no | native | fifo-barrier | 23512 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| trailer | no | native | unordered | 22044 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| trailer | no | rmw | fifo-barrier | 31797 | 0 | 0 | 0 | 0 | 0 | 0 | 128 |
| trailer | no | rmw | unordered | 19008 | 0 | 0 | 0 | 0 | 0 | 0 | 128 |
| trailer | no | sector | fifo-barrier | 31797 | 0 | 0 | 0 | 0 | 0 | 0 | 64 |
| trailer | no | sector | unordered | 19008 | 0 | 0 | 0 | **4** | 0 | 0 | 64 |
| none | no | native | fifo-barrier | 32301 | 0 | 0 | **49** | **158** | **104** | **3** | 0 |
| none | no | native | unordered | 20460 | 0 | 0 | **66** | 0 | **36** | 0 | 0 |
| none | no | rmw | fifo-barrier | 29091 | 0 | 0 | **53** | **273** | **86** | **4** | 128 |
| none | no | rmw | unordered | 18480 | 0 | 0 | **66** | 0 | **36** | 0 | 148 |
| none | no | sector | fifo-barrier | 29091 | 0 | 0 | **53** | **273** | **86** | **4** | 64 |
| none | no | sector | unordered | 18480 | 0 | 0 | **66** | 0 | **36** | 0 | 64 |

Against the earlier record, the same groups fail the same properties. The counts are lower or equal in every group
except `none`, `native`, `fifo-barrier`, where P5 rose from 98 to 104 and P6 from 2 to 3. Without a flush an
acknowledged step is not durable under either variant, so this group already required a flush in the earlier record.

### Controls

| Control | Required | Result |
| --- | --- | --- |
| Each mark before its step (early acknowledgement), `flush`, `fifo-barrier` | P3 fails | 24 failures |
| Slot A starting at 2048, inside a native unit, `torn-native` | P1 and P2 fail | 64 and 64 failures |
| `revert` path with no flush, `unordered`, 4096 draws right after the trial mark | P4 fails | 18 of 4096 draws |
| Request on a natively erased slot (reads `0x00`) with no driver erase | The request fails and image 1 boots | `BOOT_EBADIMAGE` (3), image 1 boots |
| 8 MiB slots against erase groups of 512 KiB and 4 MiB and write-protect groups of 4 and 8 MiB | 0 problems in each | 0, 0, 0, 0 |

## What this does not show

The limits of the [earlier record](../trailer-replay/README.md#what-this-does-not-show) apply unchanged. In addition:

- At `d7a6b3d9`, `boot_select_or_erase` and `boot_load_and_validate_images` (`boot/bootutil/src/loader.c`) were read
  again. Under RAM load with revert they decide on the magic, `copy_done` and `image_ok` only, as the model does, so
  a slot whose trailer holds the magic alone is tried. One difference is not modelled: when the trailer cannot be
  read, 2.5.2 neither selects nor erases the slot. The model's reads never fail.
- `find_slot_with_highest_version`, `boot_validate_slot` and `bootutil_area.c` were not read again; the model follows
  the earlier revision for them.
- Nothing here ran MCUboot itself or used a board.
