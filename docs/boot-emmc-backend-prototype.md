# eMMC backend prototype: a flash-API driver over the MMC disk

> **Status:** Prototype, merged (#435) and off by default. D1 to D9 adopted as recommended on 2026-12-04, and a third choice for D3 and the [adopted workarounds](#adopted-workarounds) later (see [Decisions](#decisions)); D6 and D9 wait for a board measurement. The adoption is no eMMC support claim.
> **Verified:** By `native_sim` run against the eMMC simulator (a model): the driver cases in five profiles, the build guard tests, and the power-cut replay over the driver's real write trace (P1 to P6); commands and results are in this page.
> **Not verified:** Any eMMC device or board; MCUboot running on top of the driver, with or without `CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE`; an upload in MCUboot's serial recovery to this driver; serial recovery with the zcbor module that `west.yml` pins, which has no nesting limit (GHSA-jchr-4hhc-j9gj); the stack peak and boot time of an RT1060 bootloader with the driver (its static size is measured by build only, see D5); the device's timeouts; the five prepared mutants (not run).
> **Read this first / then:** [boot overview](boot-overview.md), then the [eMMC boot and update feasibility](boot-emmc-investigation.md) record and the [trailer replay record](evidence/boot-emmc/trailer-replay/README.md), then "What it is", "What was not done" and "Decisions".

| Field | Value |
| --- | --- |
| Claim | **No eMMC support claim.** The driver was built and tested on `native_sim` against the eMMC simulator, which is a model. No hardware, flash, reset or fuse operation was run. |
| Issue context | [#298](https://github.com/wonny-labs/crux/issues/298) section 2, "What a backend would be", and [#310](https://github.com/wonny-labs/crux/issues/310). The model results that shape the driver are in the [trailer replay record](evidence/boot-emmc/trailer-replay/README.md). |
| Code | `zephyr/drivers/flash/` (driver, Kconfig, CMake), `zephyr/boot/hooks/` (MCUboot's status and start hooks), `zephyr/dts/bindings/flash/crux,flash-disk.yaml`, `tests/native/emmc_flash_disk/`, `tests/native/emmc_flash_replay/` |
| Default | Off. `CONFIG_CRUX_FLASH_DISK` is `n` unless an image selects it. |

## What it is

A Zephyr flash driver, `compatible = "crux,flash-disk"`, that exposes a `disk_access` disk (the MMC disk of an
eMMC) as `flash_read`, `flash_write` and `flash_erase`, with a page layout, a write block size and an erase value.
A `fixed-partitions` child of the node holds the image slots, so MCUboot's port reads and writes slots through the
flash map the way it does on NOR. The port picks one flash device from the chosen node `zephyr,flash-controller`, so
a product points that chosen node at this device. That the port works with its one-device assumption when the bootloader runs from RAM and the slots are on this device is **Not verified** (#298 row 2), and so is its use of the flash base address with a device that is not memory mapped. Neither is exercised here: see [What was not done](#what-was-not-done).

What it does, each point a result of the trailer replay's models and tested against the simulator:

| Behaviour | Why | Test |
| --- | --- | --- |
| Write block of one 512-byte sector. A write or erase that is not whole blocks or pages, or leaves the device, is refused with `-EINVAL` before any command | A smaller block would be a sector read-modify-write that is not atomic | `test_write_rejects_misaligned_and_out_of_range_access`, `test_erase_rejects_misaligned_and_out_of_range_access` |
| Erase is emulated by writing `0xFF` over whole pages, and the device reports an erase value of `0xFF` although the medium reads `0x00` when erased | MCUboot decodes a trailer field equal to the reported erase value as unset, and anything else as bad | `test_erase_writes_the_erase_value_over_whole_pages`, `test_unwritten_medium_reads_zero_not_the_reported_erase_value` |
| Every write and erase call ends with one cache flush (`DISK_IOCTL_CTRL_SYNC`) before it returns, one for the call and not one for each command. An erase of several chunks is also flushed after its first chunk, upwards from the start, so the first 4 KiB of the range (the whole first page with the default page size) is on the medium first | MCUboot orders its trailer writes by assuming that a returned write is durable. The trailer record shows that on a device with no order guarantee the page with an image header has to be erased on the medium before the pages that hold the trailer | `test_each_write_and_erase_call_is_flushed_before_it_returns`, `test_a_multi_page_erase_puts_its_first_page_on_the_medium_first` |
| A failed command, or a failed flush, fails the call with `-EIO`, no command follows a failed one, and a failed command is not followed by a flush. A call that fails part way leaves its range undefined | A call must be acknowledged only when its data is on the medium | `test_a_failed_command_fails_the_call_stops_it_and_is_not_flushed`, `test_a_failed_flush_fails_the_call`, `test_a_failed_read_in_the_middle_of_a_long_read_stops_it` |
| Reads have no alignment restriction. An aligned read goes straight into the destination in commands of at most 128 sectors, any other through a bounce buffer of 8 sectors | The flash API says so, and loading a whole image should not be a copy | `test_read_has_no_alignment_restrictions`, `test_direct_reads_are_limited_and_the_tail_goes_through_the_buffer`, `test_buffered_reads_move_a_bounce_buffer_at_a_time`, `test_access_succeeds_up_to_the_last_byte_of_the_device` |
| Partitions must start and end on a page, checked at build time, and must end inside the disk, checked when the device starts (a failed init leaves the device refusing all access). A write from a NULL source or of length 0 is refused, and the cursor of a call is 64 bits wide whatever `off_t` is | So that no erase of one slot reaches the next, and no caller bug turns a write into an erase | `test_build_guards.py`, `tests/native/emmc_flash_disk_init`, `test_a_write_of_nothing_or_from_no_buffer_is_refused` |
| `CONFIG_CRUX_FLASH_DISK_READ_ONLY` refuses write and erase with `-ENOTSUP` | A bootloader that only reads slots needs no flush. **Plain RAM load is not read only at the pinned MCUboot:** it scrambles a slot that holds an invalid image or one that cannot be loaded (`boot_validate_slot`, `boot_remove_image_from_flash`), through erases whose results it ignores, so a read-only device keeps such a slot and validates it again on every boot (see D3) | `test_read_only_driver_refuses_write_and_erase` |
| `CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE`, for a bootloader image only, refuses erase with `-ENOTSUP` and one warning, and changes no byte. Read and write work as before, and the device still reports explicit erase | It keeps the images in place: MCUboot skips a slot that it cannot start, and only the update agent erases a slot. D3 gives the costs and the two conditions | `test_a_refused_erase_leaves_every_byte_of_the_slot`, `test_a_block_that_holds_data_is_overwritten_without_an_erase`, `test_build_guards.py` |
| `CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY` adds one exception to the refusal: erase works from the start of a serial recovery session of MCUboot until the next restart | An upload erases before it writes, so it fails while erase is refused. See [erase in a serial recovery session](#erase-in-a-serial-recovery-session) | `tests/build/test_flash_disk_recovery.py`, `tests/native/emmc_flash_disk_recovery` |
| `CONFIG_CRUX_FLASH_DISK_BOOT_PROTECTION` reads the write protection of the eMMC boot partitions once at init, with one read command, and keeps it for `crux_flash_disk_boot_protection()`. A failed read does not fail init | For the [boot protection report](update-agent-contract.md#boot-protection-report) of the update agent, whose option selects it | `tests/native/emmc_boot_protection` |
| The driver requires the MMC disk driver, and the build refuses a writing driver without `CONFIG_CRUX_MMC_CACHE_FLUSH=y` | Without that build-local correction a disk sync does not flush the eMMC cache, and no other disk driver is known to flush on a sync. Nothing checks that `disk-name` names the MMC disk | `test_build_guards.py` |

## Results

Software only, on `native_sim/native/64` with `ZEPHYR_TOOLCHAIN_VARIANT=host`. The driver cases ran in CI on Zephyr
v4.5.0, the revision that `west.yml` pins. The replay and the mutants ran in a native arm64 container on Zephyr v4.4.2
(`dccb09599635bdff17633fa7e9dab014b91dce90`). The commands are in [How to run the tests](#how-to-run-the-tests).

- `tests/native/emmc_flash_disk`: the driver against the simulator in five profiles (cached, no cache, read only,
  refuse erase, and a control without the flush): 24 cases; 21 run in the cached profile and 3 skip (the other
  profiles skip the cases they do not apply to). `tests/native/emmc_flash_disk_init` holds the case of a partition
  beyond the disk, and `test_build_guards.py` checks that the build stops for each unsafe configuration.
- `tests/native/emmc_flash_disk_fault`: the driver when the simulator fails a chosen read or write of an image trailer
  (`emmc_sim_fail_range` in `tests/support/emmc_sim/emmc_sim.h`), before or after the data of the write is stored.
  A fault meets every user of the sectors, not only the driver: this is a limit of the simulator.
- `tests/native/emmc_flash_replay`: the update steps of RAM load with revert (a test request or a `--pad` image,
  then confirm or revert) run through the flash map and the driver, with the simulator's trace read back.
  The driver's disk writes and flushes equal, event for event, the write path that the trailer record models, and
  the record's power-cut replay over the real trace holds P1 to P6 on both device behaviours. A build with
  `CONFIG_CRUX_FLASH_DISK_FLUSH_CONTROL=y` never flushes, and the same replay then loses acknowledged confirms (P3).
- Mutants of the driver, run on an earlier revision of it: no flush, flush before the data, erase value 0 (each
  fails the cases and the replay), and flush after a failed write (fails the cases only, because the replay has no
  failure injection). Five more were prepared (no alignment check, a wrapping range check, an ignored read error, an
  ignored flush failure, an unchecked erase alignment) and **were not run**, because the free disk of the Mac fell
  under the margin for more local builds. The cases added after the review were not run against mutants.

Every result is an observation of the simulator and of the models of the trailer record. None is evidence about an
eMMC device.

## What was not done

| Item | Why |
| --- | --- |
| Any hardware, flash, reset, fuse or board operation | Not approved for this work |
| The stack peak and boot time of MCUboot with the driver on the RT1060 | They need a board with an eMMC. The static size and RAM come from the build-only cross-build of the [eMMC boot path](boot-emmc-boot-path.md) and are in the [MCUboot size record](evidence/boot-emmc/mcuboot-size/README.md) (D5) |
| Timeouts from EXT_CSD | The wait for a flush is the stack's, bounded by `CONFIG_SD_DATA_TIMEOUT` in the build-local correction of `subsys/sd/mmc.c`. The stack does not read the device's own timing values, and a driver on top cannot change that. It would be a change to the correction |
| MCUboot running on top of the driver | The replay issues the `flash_area` calls that MCUboot's functions issue, and is not MCUboot |
| Swap modes, reliable write, the boot partitions | Out of scope (see the trailer record) |
| A 32-bit `off_t`, a disk over 2 GiB, concurrent callers, a page size other than 4096 | `native_sim` has a 64-bit `off_t` and a 4 MiB medium. The cursor is 64 bits wide, which is untested on a 32-bit target. The mutex is not tested with two threads |
| What the `flush_control` profile proves | It shows that a returned write stays in the cache without the flush. What would catch a missing flush in the driver as built is the flush-count and durability cases, the replay control, and the mutants that were run on an earlier revision |
| Zero-length calls | A zero-length write or erase is refused with `-EINVAL`, where many Zephyr flash drivers return 0. MCUboot issues none |
| That slots avoid a file-system volume on the same disk that is not a partition of the device | The build refuses partitions of the device that overlap, a second device on its disk, a FAT or ext2 entry of the devicetree on its disk ([File contract](file-contract.md#littlefs-on-a-flash-disk-partition)), and a Reliance Edge volume over a slot ([File contract](file-contract.md#reliance-edge-on-a-flash-disk-partition)). It does not see another volume that C code mounts. This is for the composition |
| That `disk-name` names the MMC disk | The Kconfig symbol needs the MMC disk driver, which does not prove the node names it. A device with another disk name would give no durability |

## Decisions

**Owner decision, 2026-12-04:** adopt D1 to D9 as recommended, with the start of the disk reserved and the slots on
8 MiB multiples. The owner also asked for a review against industry standards and practice and against the CRA
requirements, and for its result to be reflected here. The "Owner decision" column says what each adoption means now.

**Later owner decision on D3:** adopt the third choice, a bootloader whose driver refuses erase. The pull request that
adds `CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE` records the approval.

The label says whether the recommendation is *standard*, *documented but optional* or a *project-specific
workaround*, or that it is *not verified*. Zephyr sources are at v4.4.2 and MCUboot sources at
`725d63c9d5bc1bb572d802e7a768daf504186daf` (2.5.0, the revision pinned when this review was written). The CRA column names the Annex I Part I point that a decision supports,
from the unofficial text: an engineering mapping, not a legal conclusion.

| # | Decision | Options | Recommendation | Label and source | CRA | Owner decision |
| --- | --- | --- | --- | --- | --- | --- |
| D1 | Where the driver lives | The Crux Zephyr module (as here), Zephyr upstream, or out of tree | **Keep it in the Crux module.** It depends on a build-local correction of the MMC stack (`CONFIG_CRUX_MMC_CACHE_FLUSH`), which upstream does not have, and the module already holds the file system adapter that depends on the same correction. | *Documented but optional.* Zephyr `doc/develop/modules.rst` documents how a module adds Kconfig, CMake and roots through `zephyr/module.yml`. The same page asks that code written only for Zephyr go into the Zephyr tree, for modules in Zephyr's default manifest, which this module is not. | None directly | Adopted as recommended |
| D2 | Upstreaming | Propose the driver and the flush correction to Zephyr, or keep both | **Not now.** Propose them only after the correction is accepted upstream and a test on a real eMMC exists. The driver is small, so a later proposal is cheap. | *Project-specific workaround.* Zephyr `doc/develop/modules.rst` points code written only for Zephyr at the Zephyr tree. Keeping it here deviates from that until the correction it depends on is upstream. | None directly | Adopted as recommended |
| D3 | Read only or full | Read-only (plain RAM load, no revert), full (test, confirm, revert), or full without erase in the bootloader (`CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE`) | **Full without erase for a product's bootloader, full for the image with the update agent, and the read-only build kept.** #141 ranks RAM load with revert first because it provides revert, which needs `copy_done` writes and a whole-slot scramble. All builds share the driver, so the choice is a Kconfig symbol of the product. **The read-only build has a cost:** plain RAM load also scrambles a slot with an invalid image or one that cannot be loaded (`loader.c` `boot_validate_slot`, `ram_load.c` `boot_remove_image_from_flash`), ignoring the result, so on a read-only device such a slot stays and is read and validated on every boot. See [the bootloader without erase](#d3-the-bootloader-without-erase) for the third choice. | *Documented but optional.* MCUboot `docs/design.md`, "Revert mechanism in direct-xip and ram-load mode", and `boot/zephyr/Kconfig` `BOOT_RAM_LOAD_REVERT`: revert in RAM load is an option that needs a trailer in the signed image. The bootloader without erase: *project-specific workaround*. | (2)(c) security updates and (2)(h) availability: revert returns to the last confirmed image after a failed update | Adopted as recommended; the bootloader without erase adopted later |
| D4 | Slot layout and `BOOT_MAX_ALIGN` | A write block and `BOOT_MAX_ALIGN` of 512 (a 2560-byte trailer, no swap mode), 4096 (a 20480-byte trailer, each field in its own native unit, no swap mode), or reliable write (not in the pinned stack). Note that 4096 puts three 4 KiB buffers on the bootloader's stack (the trailer record) | **512 now, with slots on 8 MiB multiples outside any file system volume**, and a page size to be measured (see D6). The trailer record shows that 512 keeps safety in its models and can cancel an unacknowledged step under a native-unit tear, and that 4096 isolates the fields. **Blocking for the `--pad` flow:** the `imgtool` of the pinned MCUboot (`d7a6b3d9`) limits the alignment to 128, so it cannot sign a padded image whose trailer matches a `BOOT_MAX_ALIGN` of 512 or 4096. `make_emmc_boot_image.py confirm` pads an image only as a confirmed one. M8 test images signed with `--pad` and not confirmed (owner decision 13 of the update investigation) would need a signing step that does not exist, or the application-driven request of M9 would be used on eMMC instead. | *Project-specific workaround.* MCUboot `docs/design.md`, "Image trailer", pads each trailer field to `BOOT_MAX_ALIGN` and encodes any value other than 8 in the magic, so 512 fits the documented layout. Emulating flash with a 512-byte write block on eMMC is Crux's choice. The `imgtool` limit: `scripts/imgtool/main.py` at `d7a6b3d9`; 2.5.0 stopped at 32. Slots at non-zero offsets: *documented but optional*, Zephyr `dts/bindings/mtd/fixed-partitions.yaml` (v4.5.0) gives each partition's `reg` as an offset from the parent memory. The 8 MiB boundary: *project-specific workaround*; a match with the eMMC erase or write-protect group sizes is not verified (the JEDEC eMMC standard was not read). | None directly | Adopted. Slots at 8 MiB and 16 MiB, 3 MiB each, the first 8 MiB reserved. The values are provisional until the product's eMMC inputs of plan decision D8 arrive; see the [boot path](boot-emmc-boot-path.md#slots) |
| D5 | Bootloader size and RAM budget | Measure before committing, or commit first | **Measure first.** #141 measured 51,760 B for MCUboot with RAM load and revert on NOR. The SD/MMC stack, the SD host controller driver and this driver add an amount that no source here shows. A build-only RT1060 sysbuild of MCUboot with the driver and the correction would give it, and needs the SDK and the HAL. A page of 4096 makes `BOOT_MAX_IMG_SECTORS` at least 2048 for an 8 MiB slot, which is bootloader RAM too. | *Not verified.* No external source was checked for the order of measuring and committing. MCUboot `boot/zephyr/Kconfig` `BOOT_MAX_IMG_SECTORS` says that fewer sectors use less memory. | None directly | Adopted. Measured by build only: see the [MCUboot size record](evidence/boot-emmc/mcuboot-size/README.md) |
| D6 | The page size, which sets how many erase calls and flushes a slot erase costs | 4096 (as the tests use), 512 KiB, 4 MiB | **Measure on a board, then choose; expect a larger page.** MCUboot erases a slot one page at a time, and every call here flushes once, so an 8 MiB slot is 2048 calls at 4096 and 16 at 512 KiB. A larger page also means that the first chunk of an erase, which is flushed first, is the first 4 KiB of the page and not the whole page, which is still enough because the image header is in it. A page must be a multiple of the native unit, and the slot boundaries a multiple of the page. | *Documented but optional.* Zephyr `include/zephyr/drivers/flash.h` lets a driver report its page sizes (`struct flash_pages_layout`) and describes erase emulated by filling with the erase value on a device without explicit erase. Which size suits an eMMC part is not verified. | None directly | Adopted: decide after a board measurement, which needs its own approval |
| D7 | Flush policy | A flush after every call (as here), or only after calls that touch a trailer and every erase | **After every call.** The cheaper policy needs the driver to know where each slot's trailer is, which a flash driver does not, and the replay shows it is safe only on a device that drains in order. | *Project-specific workaround.* Zephyr `include/zephyr/drivers/disk.h` defines `DISK_IOCTL_CTRL_SYNC` as a commit of cached writes, and the flash API has no flush, so the driver issues one per call. That MCUboot relies on a returned write being durable comes from the trailer record, not from an MCUboot document. | (2)(f) integrity: an acknowledged write is on the medium, so a power cut does not leave a trailer that disagrees with the image | Adopted as recommended |
| D8 | The `dts_root` setting added to `zephyr/module.yml` | Keep it, or let each application add the root | **Keep it.** It makes the binding visible to every image that builds the module, and a module with no node of this compatible is unaffected. | *Standard.* Zephyr `doc/develop/modules.rst`, "Build settings", lists `dts_root`, and `doc/build/dts/bindings-intro.rst`, "Where bindings are located", searches `dts/bindings` of a module that sets it. | None directly | Adopted as recommended |
| D9 | Timeouts | Leave the stack's constant, or change the build-local correction to read the device's values | **Leave it for the prototype**, and decide after a device is measured. The device's values are only worth reading if the constant turns out to be wrong for a real part. | *Documented but optional.* Zephyr `subsys/sd/Kconfig` `SD_DATA_TIMEOUT` (default 10000 ms) is the stack's documented setting. Whether it suits a real part is not verified. | None directly | Adopted: decide after a board measurement, which needs its own approval |

### D3: the bootloader without erase

`CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE=y` in the MCUboot image keeps the images in place. MCUboot in RAM load skips a slot
that it cannot start and goes on to the other one, and only the update agent erases a slot. Revert still works: an
image that was tried and not confirmed has `copy_done` set and `image_ok` unset, and MCUboot refuses it on these two
flags. The read-only build cannot do this, because it also refuses the write of `copy_done`.

**Costs:**

- An image that failed its trial stays in its slot until the next update replaces it. Until then only its two trailer
  flags, read again at each boot, keep it from starting; an erased slot cannot start at all.
- A slot that MCUboot refuses is checked again at every boot, and each refused erase writes one warning to the log. A
  trial image whose signature is wrong is loaded once, and after that refused on its flags. A confirmed image that no
  longer validates, or any invalid image without revert, is loaded and validated at every boot, which costs boot time.
- After a failed load MCUboot logs that it removes the image, although nothing is erased.

**Conditions:**

1. **Asserts are off in the whole bootloader image** (`NDEBUG`). In RAM load with revert, bootutil asserts that the
   erase of a refused slot succeeded (`boot_select_or_erase`), so with asserts on the boot would stop there. The driver
   does not compile with `CONFIG_BOOT_RAM_LOAD_REVERT=y`, or with `CONFIG_BOOT_DIRECT_XIP_REVERT=y`, which runs the
   same code, and without `NDEBUG`. No Kconfig symbol says whether `NDEBUG` is defined, so the compiler checks it. That
   check sees only the flags with which the driver itself is compiled, so define `NDEBUG` for the whole image and not
   for single files. On NXP parts Zephyr's HAL module does so when `CONFIG_ASSERT=n`.
2. **The device still reports explicit erase**, and MCUboot is built for such devices
   (`MCUBOOT_STORAGE_WITH_ERASE`, the default). Otherwise bootutil overwrites the slot by writes instead of erasing it.
   The driver always selects `FLASH_HAS_EXPLICIT_ERASE`, and the build stops for an MCUboot without that support.

The build also stops when the option is set outside a bootloader (`IS_BOOTLOADER`), together with the update agent, or
together with the read-only build. These are errors in the driver's CMake file and not Kconfig dependencies, because
Zephyr only warns about an unmet dependency (`check_assigned_sym_values()` in `scripts/kconfig/kconfig.py`, v4.5.0) and
would go on with a driver that erases. The build does not check the mode of MCUboot: do not set the option for swap or
overwrite, which have to erase. An upload in serial recovery also erases, and fails with this option alone.

**Label:** *project-specific workaround*. MCUboot documents the erase as its normal behaviour (`docs/design.md`,
"Revert mechanism in direct-xip and ram-load mode"), and its `boot/zephyr/Kconfig` has no option to skip it; the
nearest one, `MCUBOOT_STORAGE_MINIMAL_SCRAMBLE`, still removes the header and the trailer. Read at `725d63c9` and, for
the Kconfig and `loader.c`, at the pinned `d7a6b3d9`. Rejected alternatives: a patch to MCUboot, which Crux would have
to carry at each update, and an erase that reports success without erasing, which would break the flash API and hide
the refusal.

#### Erase in a serial recovery session

`CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY=y` lets MCUboot erase a slot in a serial recovery session only. The refusal
protects the images from a read error in a start that runs an image. In a session only a received command erases.
The switch opens the whole device; MCUboot's upload reaches only image slots.

- **How:** MCUboot reports `MCUBOOT_STATUS_SERIAL_DFU_ENTERED` when a session starts, and Crux's status hook
  (`zephyr/boot/hooks/boot_status.c`) then calls `crux_flash_disk_allow_erase()` for each `crux,flash-disk` device. No
  other status does. Nothing closes the erase again: a session ends in a restart, and never in the start of an image
  (`boot_serial_enter()`, `boot/zephyr/main.c` at the pinned MCUboot).
- **Needs** `CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE`, `CONFIG_MCUBOOT_SERIAL`, `CONFIG_MCUBOOT_ACTION_HOOKS` and a
  `CONFIG_BOOT_SERIAL_UNALIGNED_BUFFER_SIZE` that is a multiple of 512 and not 0; the build stops otherwise. MCUboot's
  upload writes pieces of that size and refuses a write block larger than it (`bs_upload()`, pinned MCUboot
  `d7a6b3d9`). The image cannot have a `mcuboot_status_change()` of its own.
- **Not for `CONFIG_BOOT_SERIAL_WAIT_FOR_DFU`:** MCUboot can start an image after that window and does not report the
  status for it, so an upload in the window still fails.
- **With RAM load, MCUboot needs a patch:** the pinned revision does not compile with RAM load and serial recovery
  together. [The patch](../zephyr/patches/README.md) is applied with `west patch`, for development builds only. No
  bootloader with this option was built for a target.
- **Development builds only, also without RAM load, until the zcbor pin moves:** any MCUboot with serial recovery
  stays exposed to GHSA-jchr-4hhc-j9gj, although MCUboot is at 2.5.2. A deeply nested command, sent without a login,
  can overflow the bootloader's stack. MCUboot 2.5.2 limits the nesting in its own copy of zcbor (`any_skip()`,
  `boot/zcbor/src/zcbor_decode.c`). A Zephyr build uses the module that `west.yml` pins instead, and
  `zcbor_any_skip()` of that revision (`9164bd18`) has no limit.

**Label:** *project-specific workaround*, on a hook that is *documented but optional* (`MCUBOOT_ACTION_HOOKS` in
`boot/zephyr/Kconfig`). The erase during an upload is MCUboot's normal behaviour (`bs_upload()`,
`boot/boot_serial/src/boot_serial.c`). Rejected alternatives: no refusal in a bootloader with serial recovery, which
would erase slots after a read error again; and a device that reports no explicit erase, because bootutil would then
overwrite a refused slot by writes.

#### Without an image that starts

By itself, MCUboot stops when it finds no image that it can start, or waits in serial recovery without a limit. With
`CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE=y` in the bootloader the unit keeps trying (`zephyr/boot/hooks/boot_go.c`):

| MCUboot | First failure | The next failure |
| --- | --- | --- |
| Without serial recovery | Waits 10 s and restarts | The same, for as long as no image starts |
| With serial recovery | Waits 1 s and restarts | Opens serial recovery. The session ends `CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT` after the last command, and the unit restarts and tries the images again |

- **How:** `boot_go_hook()` calls `boot_go()` itself. "The next failure" means that the reset cause shows a restart by
  software, so nothing is stored. An application that restarted the unit just before hides the first try, and so does a
  driver that keeps old reset causes: recovery then opens one start earlier. To open it with the time limit, the hook
  sets Zephyr's retained boot mode, which MCUboot reads next.
- **A request for recovery** by the boot mode skips `boot_go()`, so it does not use up the trial of a new image. The
  application makes it with [`update recovery`](update-agent-contract.md#request-for-serial-recovery).
- **Each session checks the slots.** After `boot_go()` MCUboot would check the copy in the RAM in every session that
  `boot_serial_start()` does not open: the boot mode with a time limit, and `CONFIG_BOOT_SERIAL_WAIT_FOR_DFU`. The hook
  calls `boot_set_image_data_in_nvm()` before each of them. A session that the request opens has no
  `boot_go()` before it and needs the call too, because the patched initial value is "in RAM".
- **Needs** `CONFIG_BOOT_RAM_LOAD` and `CONFIG_BOOT_GO_HOOKS`; with serial recovery also
  `CONFIG_BOOT_SERIAL_BOOT_MODE`, `CONFIG_BOOT_SERIAL_NO_APPLICATION`, an inactivity timeout above 0, and a retained
  boot mode in the devicetree. The build checks the options. The image cannot have a `boot_go_hook()` of its own.
- **The chosen node `zephyr,boot-mode` needs a `prefix` and a `checksum`**, the same in both images; the build stops
  otherwise. Both properties are optional in Zephyr's binding `zephyr,retention`. Without them Zephyr takes any byte
  in the retained RAM for the boot mode (`bootmode_check()`), and the value 1, left there by a power-on, opens
  recovery.
- **Settings:** recovery stays off by default. A build with it needs the profile `with-serial-recovery` and
  `scripts/check-secure-boot-settings.py --allow-serial-recovery` ([test suites](../tests/suites.md)). Both are for
  builds that do not ship. No shipped build with recovery can pass until the zcbor pin moves
  ([boot profiles](boot-overview.md#boot-profiles)).
- **Not covered:** a fault inside `boot_go()`, and a recovery port that does not start (`boot_console_init()` fails).
  MCUboot panics in both cases, and only a running watchdog ends that; without the port the unit cannot be repaired
  over it. Also a boot mode that cannot be stored, after which the session has no time limit.
- **Risk, to check on the board:** the hook trusts the reset cause. If a restart by software is missing from it, also
  after many restarts in a row, each failure looks like the first one. The unit then restarts for ever and never opens
  recovery.
- **Not verified:** a build for a target, the reset cause and the retained boot mode on a board, and the watchdog there.
  The host tests run MCUboot's own `main.c`, loader and upload code over slots in memory. They cut an upload in each
  write and erase, with and without `CONFIG_BOOT_ERASE_PROGRESSIVELY`, and send damaged images and images with a wrong
  ECDSA P-256 signature. A cut leaves half of a write or an erase; how a flash device or an eMMC fails is not in them.
  They build MCUboot's own copy of zcbor and not the pinned module, so a pass says nothing about
  [the missing nesting limit](#erase-in-a-serial-recovery-session).

**Label:** the hook, the boot mode and the timeout are *documented but optional* (`boot/zephyr/Kconfig` and
`boot/zephyr/Kconfig.serial_recovery` of the pinned MCUboot); the rule when to restart is *project-specific*. Rejected
alternatives: a patch of `main.c`, which Crux would have to carry at each update; and a stored count of failures, a
second record that can be lost or wrong.

#### Watchdog from MCUboot on

`CONFIG_CRUX_BOOT_WATCHDOG=y` in the bootloader starts the hardware watchdog of the devicetree alias `watchdog0`
(`zephyr/boot/hooks/boot_watchdog.c`). It is off by default. Nothing can stop the watchdog before the next reset.

**An application with Crux System needs** `CONFIG_CRUX_SYSTEM_WATCHDOG_HAND_OVER=y`
([System health](design/system-health-design.md#watchdog-lifecycle-and-ownership)), the devicetree aliases `watchdog0`
and `crux-watchdog0` on the same node, and its `crux_watchdog_start()` before the bootloader's time ends. Every image
that MCUboot can start, including the one it reverts to, must do that. If one of the three is missing, the unit restarts
for ever and a good new image goes back to the old one. The result of the call does not always show it:

- Without the option it is `CRUX_ERR_IO`, or `CRUX_ERR_INVALID_STATE` after a call of `crux_system_status_get()`.
- With the aliases on different nodes it is `CRUX_OK`: the call starts the other watchdog, and nothing feeds the
  bootloader's.

Details of the option:

- **Why MCUboot's own setup is not enough:** Zephyr's driver for `nxp,imx-wdog` refuses more than 64.5 s
  (`mcux_wdog_install_timeout()` in `drivers/watchdog/wdt_mcux_imx_wdog.c` compares the time in half seconds with 128).
  MCUboot logs the error and starts the image with the watchdog off. The hardware counts 128 s.
- **How:** the hook replaces MCUboot's weak `mcuboot_watchdog_setup()` and sets the registers with the vendor's driver.
  MCUboot still feeds the watchdog through Zephyr's driver. The watchdog pauses while a debugger stops the processor.
- **Time:** `CONFIG_BOOT_WATCHDOG_TIMEOUT_MS`, 10000 to 128000 in steps of 500. The build stops otherwise, also with
  MCUboot's default of 300000. The lower limit is ten times the second that `boot_go.c` sleeps between two feeds.
- **Errors** go to MCUboot's log, and the start goes on: when Zephyr's device is not ready, the watchdog stays off,
  because MCUboot could not feed it; and when the control register does not hold the settings.
- **Before an image may set it,** every image that MCUboot can start must feed the watchdog from its start and through
  each of its waits, and an image with Crux System must take it over as described above.
- **One failing read can outlast the lower limit.** Zephyr's SD stack sets the time to wait for the data,
  `CONFIG_SD_DATA_TIMEOUT` (default 10000 ms), and the retry count, `CONFIG_SD_DATA_RETRIES` (default 3). The USDHC
  driver repeats the read (`imx_usdhc_request()`), so with the defaults one read can take 40 s or more. MCUboot does
  not feed the watchdog during a read, and RAM load reads a whole image in one call. So `CONFIG_SD_DATA_TIMEOUT` x (`CONFIG_SD_DATA_RETRIES` + 1) is only a lower bound for the watchdog's
  time; the build does not check it.
- **A core lockup looks like a restart by software.** The RT1062 has one status bit for both, and Zephyr reports both
  causes for it (`drivers/hwinfo/hwinfo_nxp_src.c`). After a lockup, a failure to find an image therefore opens serial
  recovery at once, [one start earlier](#without-an-image-that-starts). A reset by the watchdog has its own cause.
- **Not verified:** the watchdog and its hand-over to Crux System on real hardware, and the longest time between two
  feeds in MCUboot.

**Label:** replacing the weak function is *documented but optional* (`boot/zephyr/Kconfig` of the pinned MCUboot). The
direct use of the vendor's driver is a *project-specific workaround* for the limit of Zephyr's driver. Rejected
alternatives: a time of at most 64.5 s through Zephyr's driver, which leaves less time for a slow start; and a patch of
that driver, which Crux would have to carry and which would change every image.

### Adopted workarounds

**Owner decision:** adopt the 512-byte alignment and the flash node for the slots on an eMMC. Use the MCUboot patch in
development builds only. The pull request that adds this section records the approval and its date. Each one is a
*project-specific workaround* and stays only until its condition for removal is met.

| | 512-byte alignment | Flash node | MCUboot patch |
| --- | --- | --- | --- |
| What | `write-block-size = <512>` and `CONFIG_MCUBOOT_BOOT_MAX_ALIGN=512` in both images | In MCUboot, the chosen nodes `zephyr,flash` and `zephyr,flash-controller` are both the `crux,flash-disk` node, with `reg = <0>` and a sector count set by hand | [`ram-load-serial-recovery.patch`](../zephyr/patches/README.md), applied with `west patch` |
| Why | An eMMC writes whole 512-byte sectors. With a smaller block, a trailer flag would need a read, a change and a write, which is not atomic | MCUboot's port takes one flash device and expects memory-mapped flash. A NOR in `zephyr,flash` would also select execution from the NOR | The pinned MCUboot does not compile with RAM load and serial recovery together |
| Where it may be used | Every build with slots on an eMMC, also one that ships | As the alignment | Development builds. A release build refuses the changed checkout, so a shipped unit has no serial recovery with RAM load |
| Cost | A trailer of 2560 bytes and no swap mode: MCUboot allows 128 at most there. `imgtool` stops at 128 too, so `make_emmc_boot_image.py confirm` makes the confirmed image | The sector count must follow the slot size by hand | It is checked again at each new MCUboot |
| Rejected | 4096: more stack in the bootloader. Reliable write: not in the pinned Zephyr. A block of 8 with a read, a change and a write: one torn sector can hit every flag ([record](evidence/boot-emmc/trailer-replay/README.md)) | A patch of MCUboot's port for a disk, which Crux would have to carry at each update | No serial recovery in development, which would leave it untested; a copy of MCUboot in a fork, which hides the difference from upstream |
| Tests | `tests/native/emmc_flash_disk`, `emmc_flash_disk_fault` and `emmc_flash_replay`; `tests/build/test_emmc_boot_image.py`, also for two images with different values | `scripts/test-boot-composition-emmc.sh`: MCUboot builds, and without execution from the NOR | `tests/build/test_mcuboot_ram_load_patch.py` |
| Remove when | The slots leave the eMMC, or MCUboot reads slots from a block device. The tool's `confirm` goes earlier, when `imgtool` takes 512 | MCUboot's port takes a device that is not memory mapped without these settings | The pinned MCUboot has a correction of [mcu-tools/mcuboot#3071](https://github.com/mcu-tools/mcuboot/issues/3071). Check its initial value [first](../zephyr/patches/README.md#mcubootram-load-serial-recoverypatch) |

**Not verified:** any of the three on a board with an eMMC. **Upstream:** mcu-tools/mcuboot#3071 is reported and
open. No question about the other two has been sent.

**Sources**, all at `d7a6b3d9`: the limits in `boot/bootutil/include/bootutil/bootutil_public.h` and
`scripts/imgtool/main.py`. For the flash device, finding P19 of the
[pinned sources](evidence/boot-emmc/pinned-source-findings.md), read at an earlier MCUboot, and for the NOR
`soc/nxp/common/Kconfig.flexspi_xip` of Zephyr v4.5.0. The settings are in the
[boot path](boot-emmc-boot-path.md#slots).

## How to run the tests

The tests need `native_sim` and a Zephyr tree at the revision that `west.yml` pins. The driver cases above ran at that revision; the replay and the mutants ran on v4.4.2, and a run of them on the pinned revision is not recorded on this page. In a west workspace with the module discovered:

```sh
west build -b native_sim/native/64 tests/native/emmc_flash_disk
./build/zephyr/zephyr.exe
```

Repeat with `-- -DCONFIG_CRUX_EMMC_SIM_CACHE_KB=0`, `-- -DCONFIG_CRUX_FLASH_DISK_READ_ONLY=y`,
`-- -DCONFIG_IS_BOOTLOADER=y -DCONFIG_CRUX_FLASH_DISK_REFUSE_ERASE=y` and
`-- -DCONFIG_CRUX_FLASH_DISK_FLUSH_CONTROL=y`. `tests/native/emmc_flash_disk/testcase.yaml` names the five profiles
for Twister. `tests/native/emmc_flash_disk_fault` and `tests/native/emmc_flash_disk_recovery` are built the same way,
without options.
`python3 -m unittest discover -s tests/build -p test_flash_disk_recovery.py` checks the same exception on the host,
and `test_boot_go_hook.py` checks the restart without an image.

For the replay, build `tests/native/emmc_flash_replay` twice, the second time with
`-DCONFIG_CRUX_FLASH_DISK_FLUSH_CONTROL=y`, and run:

```sh
python3 tests/native/emmc_flash_replay/run_driver_replay.py \
    --exe build-replay/zephyr/zephyr.exe --exe-nofix build-replay-control/zephyr/zephyr.exe
```

`scripts/test-emmc-flash-disk.sh` runs all of these except the two host tests, and the build guards, on Linux. It fails
when a configuration's number of passed or skipped cases, or the number of build guard or replay harness tests, differs
from the expected one. CI runs it as the check `emmc-flash-disk-native-sim` of the `zephyr-storage` job.
