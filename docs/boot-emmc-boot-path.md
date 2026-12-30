# eMMC boot path: first-stage image and RAM-resident MCUboot

This page is for developers who compose MCUboot for an i.MX RT1062 board that boots from eMMC. It explains how Crux builds the first-stage boot image and the bootloader that runs from RAM, and what it leaves out. **Decision:** Zephyr builds MCUboot without execute-in-place (XIP), linked into on-chip RAM, with its own boot header moved to the eMMC offset `0x400`. A Crux post-build tool then turns that binary into the device image, and the HAB structure checker checks it. MCUboot reads its slots through the eMMC flash-API driver.

> **Status:** Design, build only. Owner: the project owner. It adds no eMMC support claim and no exit criterion to the boot or update work ([plan, section 2](plans/secure-boot-development-plan.md)).
> **Verified:** The post-build tool, the layout rules, the test-key refusal, the confirmed slot image and the secondary copy by tests on synthetic images (`tests/build/test_emmc_boot_image.py`, `tests/build/test_boot_partition_image.py`; signed copies in `tests/build/boot_partition_image_spsdk/test_hab_signing.py`, which needs SPSDK). The statements about Zephyr were read in the pinned Zephyr v4.5.0 source (`41d10b597304`).
> **Verified by build:** the `boot-composition-emmc` CI check cross-builds this composition, makes the eMMC image, and runs the structure checker and `imgtool verify`. It then HAB-signs a temporary copy of the image with throwaway keys and verifies it ([HAB signing check](../tests/suites.md#secure-boot-settings-and-hab-signing-checks)).
> **Not verified:** Anything on a board: that the boot ROM accepts the image, runs the DCD before the copy, or leaves the RAM region free, and that MCUboot reads slots on an eMMC.
> **Read this first / then:** the [eMMC investigation](boot-emmc-investigation.md) (sections 1, 2 and 4), the [boot composition](boot-composition.md), then this page, then the [backend prototype](boot-emmc-backend-prototype.md).

## Labels and CRA mapping

Labels follow the boot records: **Verified on pinned source**, **Verified by public vendor document** (the reference manual statements as the [eMMC evidence](evidence/boot-emmc/vendor-documents.md) records them, rows R and V), **Inference**, **Not verified**. Each design choice also carries one of **standard**, **documented but optional** or **project-specific workaround**.

Where a design choice names a point of Annex I of the EU Cyber Resilience Act (CRA, Regulation (EU) 2024/2847), read in the Official Journal text, that is an engineering mapping, not legal advice. The CRA states goals, not mechanisms. Part I point (1) always applies. The manufacturer's cybersecurity risk assessment decides which requirements of Part I point (2) apply and how (Article 13(3)). A requirement judged not applicable needs a justification in the technical documentation (Article 13(4)). Part II applies in full (Article 13(8)). The product owner's legal check decides whether the mapping holds. The [update agent contract](update-agent-contract.md) uses the same rule.

## Image layout

The device image is written so that its byte 0 is the first byte the boot ROM reads from the boot area. The ROM reads the first 4 KB, checks the IVT, runs the DCD and then copies `length` bytes from byte 0 to `start` (R3).

| Offset | Content | Source of the rule |
| --- | --- | --- |
| `0x000` to `0x3FF` | Zero, except the optional secondary image table at `0x200` (see [Secondary copy](#secondary-copy)) | The IVT offset is the only fixed layout rule (R4). Zephyr writes a FlexSPI NOR configuration block here; the tool clears it, because it describes a NOR part and means nothing on eMMC. |
| `0x400` | IVT, 32 bytes: entry = vector table, `dcd`, `boot_data`, `self` = `start + 0x400`, `csf` = 0 | R4 (offset `0x400` for SD and eMMC). Field values: Zephyr `soc/nxp/imxrt/imxrt10xx/soc.c`, Verified on pinned source. |
| `0x420` | Boot data: `start` = MCUboot's RAM base, `length` = the padded image size, `plugin` = 0 | R3, V3. The length is set by the tool (see below). |
| `0x430` | DCD of the board, at most 1,768 bytes, ending below `0x1000` | R3 (in the first 4 KB), R10 (size). Zephyr places it after the boot data; `elftosb` uses `0x440` (V7). Either meets R4. |
| `ROM_START_OFFSET` (`0x2000`) | MCUboot vector table, then the program | Zephyr's default for this boot header, Verified on pinned source (`soc/nxp/imxrt/Kconfig.defconfig`). |
| end | Zero padding to a multiple of 512 bytes | The eMMC sector. The ROM copies the padding too, into RAM that MCUboot clears at start-up (Inference). |

**Label:** standard for the structure (the vendor's IVT, boot data and DCD at the medium's IVT offset). Whether `0x400` counts from the start of a boot partition is Not verified (investigation X1), so a provisioning step decides where byte 0 goes.

## How the image is produced

1. **Zephyr builds the header.** The MCUboot image keeps Zephyr's i.MX RT boot header with `CONFIG_IMAGE_VECTOR_TABLE_OFFSET=0x400`, `CONFIG_DEVICE_CONFIGURATION_DATA=y` and `CONFIG_XIP=n`. Without XIP, Zephyr sets the boot data `start` to the chosen `zephyr,sram` address and links the image there (Verified on pinned source, `soc.c` and `include/zephyr/arch/arm/cortex_m/scripts/linker.ld`).
2. **The tool fixes two fields and pads.** `zephyr/boot/make_emmc_boot_image.py make` reads `zephyr.bin` and the image's `.config`, clears bytes `0x000` to `0x3FF`, pads to 512 bytes, writes the padded size into the boot data `length`, and refuses an image whose IVT, boot data or DCD break the rules in the table above. It also refuses a bootloader whose `.config` names one of MCUboot's published test keys (see [Signing key](#signing-key)).
3. **The checker checks the result.** `tests/target/check_hab_structure.py check <image> --medium emmc --csf absent --dcd present` must report a consistent structure.

**Label:** project-specific workaround for two gaps in Zephyr, both Verified on pinned source:

- Zephyr has no SD or eMMC boot device. The board's DCD source is compiled only with `CONFIG_BOOT_FLEXSPI_NOR` (`boards/nxp/mimxrt1060_evk/dcd/dcd.c`), so the NOR boot device stays selected and only the IVT offset moves. The Kconfig prompt of `IMAGE_VECTOR_TABLE_OFFSET` allows that.
- Without XIP, Zephyr fills the boot data `length` with `_image_ram_size`, which runs from the start of the data section to the end of the RAM sections. It does not cover the code, so a ROM copy of that length would load part of the image (Inference from `soc.c` and the linker script). The tool replaces it with the image size.

**Rejected:** SPSDK `nxpimage` (documented but optional, the vendor's tool) would build the header from a plain binary. That it adds a large Python dependency to every build and needs the DCD as a separate binary is Not verified (the SPSDK documentation was not read for this page). The [HAB plan](plans/hab-open-configuration-plan.md) (Block F) uses SPSDK for signing, on top of an image like this one. A Zephyr change that adds SD and eMMC boot devices is the upstream route; carrying it as a patch of the SoC layer costs more than one post-build step, so it is left for an upstream proposal. Zephyr's `NXP_FLEXSPI_ROM_RAMLOADER` builds an image that the ROM copies to RAM, but only from the FlexSPI boot device (`soc/nxp/common/Kconfig.rom_loader`, Verified on pinned source), so it does not serve eMMC.

## RAM placement

| Region | Address | Content |
| --- | --- | --- |
| OCRAM2 `0x20200000` to `0x2020FFFF` | 64 KiB left unused | Kept clear of the boot ROM's own RAM use during the copy |
| OCRAM2 `0x20210000` to `0x2027FEFF` | `zephyr,sram` of MCUboot, 447.75 KiB | The whole MCUboot image, data, stack and bss |
| OCRAM2 `0x2027FF00` to `0x2027FFFF` | Retained region, 256 B | Boot information shared with the application, as in the NOR composition |
| SDRAM `0x80000000`, 32 MiB | MCUboot's executable RAM window and the application's `zephyr,sram` | The application copy |

- **MCUboot runs entirely from RAM.** The ROM loads it, so it cannot execute in place (investigation, section 4). On-chip RAM keeps its own placement independent of the DCD order (Inference, investigation section 4). **Label:** standard; the vendor's own RAM-loaded flashloader uses a RAM start address with IVT offset `0x400` (evidence B-18).
- **The low 64 KiB of OCRAM2 stay free.** Where the ROM keeps its data while it copies the image is not in the repository's records. A vendor-flow hint shows a downloaded flashloader at `0x20208200` (evidence B-14). **Label:** project-specific precaution, Not verified. Moving MCUboot is one build input, the `reg` of its RAM node.
- **No overlap.** `make_emmc_boot_image.py layout` reads the two `.config` files of a build and checks that MCUboot's RAM overlaps neither the executable window nor the application's RAM, that the application's RAM starts inside the window, and that the image fits MCUboot's RAM. It also compares the slot trailer alignment of the two images (see [Slots](#slots)). A unit test checks the composition files: MCUboot's RAM node, the retained region and the executable window are disjoint.

## Slots

MCUboot reads and writes its slots through the `crux,flash-disk` driver ([backend prototype](boot-emmc-backend-prototype.md)). The composition moves `slot0_partition` and `slot1_partition` from the NOR to a `fixed-partitions` child of that driver's node, in both images, so that `imgtool` and MCUboot use the same slot size. Settings, each with its reason:

| Setting | Value | Reason |
| --- | --- | --- |
| `zephyr,flash-controller` of MCUboot | the `crux,flash-disk` node | MCUboot's port takes its one flash device from this chosen node (investigation P19). |
| `zephyr,flash` of MCUboot | the `crux,flash-disk` node | A FlexSPI node there makes `FLASH_MCUX_FLEXSPI_XIP` select XIP (`soc/nxp/common/Kconfig.flexspi_xip`), which overrides `CONFIG_XIP=n`. |
| Address of the `crux,flash-disk` node | `reg = <0>` under a parent with `#size-cells = <0>` | MCUboot adds each slot's offset to this address (`DT_FIXED_PARTITION_ADDR`), as for an SPI NOR on its chip select; the device is not memory mapped. |
| `CONFIG_BOOT_MAX_IMG_SECTORS` | 768, with `CONFIG_BOOT_MAX_IMG_SECTORS_AUTO=n` | MCUboot derives the count only from a `soc-nv-flash` node; 3 MiB slots on 4 KiB pages need 768. |
| `CONFIG_MCUBOOT_BOOT_MAX_ALIGN` of MCUboot and of the application | 512 | The driver's write block. Both images place the trailer fields and the magic by this value. The application links bootutil, and its default follows its own `zephyr,flash`, the NOR, so `app.conf` sets the value. `make_emmc_boot_image.py layout` refuses a build whose two images compile bootutil with different `BOOT_MAX_ALIGN` (a value of 8 or less counts as 8). |
| Slot offsets in the user area | slot 0 at 8 MiB (`0x800000`), slot 1 at 16 MiB (`0x1000000`), 3 MiB each; **provisional** | The first 8 MiB stay free for a first-stage image and a partition table, so that neither collides with slot 0 if the ROM boots from the user area. Slots start on 8 MiB multiples ([prototype](boot-emmc-backend-prototype.md#decisions) D4, adopted 2026-12-04). The values change when the product's eMMC layout (plan, decision D8: erase and write-protect group sizes, capacity) is known. |
| Slot boundaries | multiples of the 4 KiB page | The driver refuses partitions off a page at build time. |
| `CONFIG_MCUBOOT_GENERATE_CONFIRMED_IMAGE` of the application | `n` | The pinned `imgtool` allows an alignment of 128 at most, so a padded image cannot carry a trailer for a 512-byte write block (prototype D4). The build writes only the unconfirmed `zephyr.signed.bin`; the tool makes the confirmed slot image (see [Confirmed slot image](#confirmed-slot-image)). |
| `zephyr,flash` of the application | the board's NOR, unchanged | `imgtool` takes `--align` from it; the driver's 512 would be refused. |

`zephyr.signed.hex` of the application carries the slot's disk offset (the partition `reg`, passed as `--hex-addr` by `cmake/mcuboot.cmake`) as its address, not a CPU address.

**Label:** documented but optional for fixed partitions under the chosen `zephyr,flash-controller`. Project-specific workaround for `zephyr,flash` on the driver node, its `reg = <0>` and the hand-set sector count: each satisfies an assumption of the pinned port about memory-mapped flash. The driver is the Crux prototype. Slot sizes are the NOR composition's 3 MiB and are provisional. Non-zero slot offsets: documented but optional (Zephyr `dts/bindings/mtd/fixed-partitions.yaml`: a partition's `reg` is an offset from the parent memory). The 8 MiB boundary: project-specific workaround; a match with the eMMC erase or write-protect groups is Not verified. No CRA Annex I point rests on the slot placement directly.

## Build interface

The reference board is the RT1060-EVK Rev B with an overlay that swaps its microSD disk for a four-bit MMC disk, as the eMMC file sample does. **The image must never be programmed to an EVKB**, which has no eMMC. A product supplies the same four files for its own board, with its RAM node, DCD, eMMC node and slot layout; no symbol in Crux names a product board.

```text
west build --sysbuild -b 'mimxrt1060_evk@B//qspi' <app> -d <build> -- \
  -DZEPHYR_EXTRA_MODULES=<crux> \
  -DSB_CONFIG_BOOTLOADER_MCUBOOT=y \
  -DSB_CONFIG_MCUBOOT_MODE_RAM_LOAD_WITH_REVERT=y \
  -DSB_CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=y \
  -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=<absolute path of your key> \
  -Dmcuboot_EXTRA_CONF_FILE=<files>/mcuboot.conf \
  -Dmcuboot_EXTRA_DTC_OVERLAY_FILE=<files>/mcuboot.overlay \
  -D<image>_EXTRA_CONF_FILE=<files>/app.conf \
  -D<image>_EXTRA_DTC_OVERLAY_FILE=<files>/app.overlay
python3 <crux>/zephyr/boot/make_emmc_boot_image.py make <build>/mcuboot/zephyr/zephyr.bin \
  --config <build>/mcuboot/zephyr/.config -o <build>/mcuboot.emmc.bin [--max-size <bytes>]
python3 <crux>/zephyr/boot/make_emmc_boot_image.py layout \
  --mcuboot-config <build>/mcuboot/zephyr/.config --app-config <build>/<image>/zephyr/.config \
  --image <build>/mcuboot.emmc.bin
python3 <crux>/zephyr/boot/make_emmc_boot_image.py confirm <build>/<image>/zephyr/zephyr.signed.bin \
  --slot-size 0x300000 -o <build>/<image>/zephyr/zephyr.signed.confirmed.bin
```

`<files>` is `<crux>/zephyr/boot/boards/mimxrt1060_evk_mimxrt1062_qspi_B/emmc`. `--max-size` is the boot partition size of the product's eMMC part (plan, decision D8). `--slot-size` is the `reg` size of `slot0_partition` in the overlays. `scripts/test-boot-composition-emmc.sh` runs the build, `make` with `--allow-test-key`, `layout`, the structure checker and `imgtool verify` in the Dev Container. It does not run `confirm`.

## Signing key

`make` refuses a bootloader that trusts or holds one of MCUboot's published test keys, because MCUboot's guide says these keys "should never be used for production, since the private key is publicly available" (`docs/readme-zephyr.md` at the pinned MCUboot). It reads each path of `CONFIG_BOOT_SIGNATURE_KEY_FILE` (a comma-separated list) and `CONFIG_BOOT_ENCRYPTION_KEY_FILE` from the `.config`, and refuses a path that:

- has the file name of a key file in the root of the pinned MCUboot, which covers MCUboot's own list (`mcuboot_default_signature_files` in `boot/zephyr/CMakeLists.txt`);
- is relative, or cannot be read;
- holds a PEM block whose DER is a published key file, or the public key of a published EC or RSA signing key.

Without `--config` it refuses too, because it cannot check the key. Only the CI check passes `--allow-test-key`, which skips the check and prints a warning. The tool cannot spot an Ed25519 public key derived from a published private key, or a key that is built in with `CONFIG_BOOT_BUILTIN_KEY`.

**Label:** standard for the rule (MCUboot's guide; MCUboot's own build prints only a warning for the same list, `boot/zephyr/CMakeLists.txt` at the pinned MCUboot). Project-specific for turning that warning into a refusal.

**CRA:** Annex I Part I (2)(b), secure by default: no image ships trusting a publicly known key. For Part I (2)(d), protection from unauthorised access, see the next paragraph.

**Authenticity and confidentiality.** Image authenticity (Part I (2)(d) and (2)(f)) is partly addressed: MCUboot checks the application signature (read in the pinned source; not verified on a board); the bootloader is not authenticated in open configuration. For rollback, see the row in [What stays out](#what-stays-out). In RAM load, MCUboot copies the selected image into RAM and checks its signature there on every boot, before it starts it (`boot_load_and_validate_images`, `boot/bootutil/src/loader.c` 2392-2417 at the pinned MCUboot). In this two-slot mode, validation does not depend on `BOOT_VALIDATE_SLOT0`; that option gates it in the swap modes and in the single-slot loaders (`boot/zephyr/single_loader.c`). **Label:** standard. The update agent refuses an image without a valid signature (gate G7 of the [update agent contract](update-agent-contract.md#checks-before-the-first-erase-or-write)). Image encryption, Part I (2)(e), is out of scope until a product's risk assessment asks for it. It is documented but optional (`BOOT_ENCRYPT_IMAGE`; `docs/encrypted_images.md`). It protects an image in transport or on external storage. Its use with RAM load is Not verified.

## Confirmed slot image

MCUboot in RAM load with revert erases a selected slot whose trailer magic is not good (`boot_select_or_erase`, `boot/bootutil/src/loader.c` 2287-2298 at the pinned MCUboot). MCUboot documents this: signed images for this mode need a trailer, otherwise MCUboot tries to revert them (`docs/design.md`, "Revert mechanism in direct-xip and ram-load mode"). An image written to a slot without a trailer, at the factory or on the bench, is therefore erased at its first boot. A bootloader built with `CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE` leaves it in the slot, but does not start it either ([decision D3](boot-emmc-backend-prototype.md#decisions)); the reference composition does not set that option. `make_emmc_boot_image.py confirm` pads the signed application image to the slot and writes a confirmed trailer for the 512-byte write block:

| Slot offset | Content | Source at the pinned MCUboot |
| --- | --- | --- |
| end of the TLVs to `slot - 2048` | The erased value (default `0xFF`, the `crux,flash-disk` driver's) | `bootutil_max_image_size` is `boot_swap_info_off` in RAM load; the tool refuses a larger image |
| `slot - 2048`, `slot - 1536` | `swap_info` and `copy_done`, left erased | `boot_swap_info_off`, `boot_copy_done_off`; MCUboot writes `copy_done` at the first boot |
| `slot - 1024` | `image_ok` = `0x01`, the rest of the block erased | `boot_image_ok_off` = `ALIGN_DOWN(slot - 16 - 512, 512)` |
| `slot - 16` | Magic: `512` as a little-endian 16-bit value, then 14 fixed bytes | `boot_magic_off`; `boot_img_magic` in `bootutil_public.c` |

The tool refuses an image without the RAM-load flag, because the swap modes use another trailer, and a file with bytes after the TLVs. `--max-align` takes other powers of two; for 32 and less it gives the layout of `imgtool sign --pad --confirm`. The output fills the slot, as imgtool's padded image does.

**Label:** standard for the erase (MCUboot's design document, above). Project-specific workaround for the confirmed slot image: the standard way is `imgtool sign --pad --confirm` (`docs/imgtool.md` at the pin), but the pinned `imgtool` accepts `--align` and `--max-align` of 128 at most (`scripts/imgtool/main.py`), and the eMMC needs 512. That a larger alignment limit in `imgtool` upstream would make the tool unnecessary is Inference: `--align` is capped at 128 too. Not verified on a board.

**CRA:** Annex I Part I (2)(h), availability of essential functions: MCUboot does not destroy a good image at its first boot. Part I (2)(c), security updates: the update path works with a 512-byte write block.

## Secondary copy

A boot partition can hold two signed copies of MCUboot: the primary copy at sector 0 and a secondary copy further on. The boot ROM's redundant boot for expansion devices reads a secondary image table at `0x200` of the boot media when `PERSIST_SECONDARY_BOOT` is set, and boots the copy that starts at the table's first sector (R9). Three steps build it:

1. `make_emmc_boot_image.py make ... --secondary-sector <N>` writes the table at `0x200` instead of zeros. `N` is the first 512-byte sector of the secondary copy. Without the option the output is unchanged.
2. Each copy is signed on its own with `hab_sign_image.py` ([HAB signing](boot-hab-signing.md)). HAB does not sign the bytes before the IVT, and the signer keeps them unchanged, so the table survives signing. The signer sets the boot data length to the file length, so one signed file holds one copy.
3. `zephyr/boot/make_boot_partition_image.py make <primary> <secondary> --partition-size <bytes> -o <image> [--bench]` writes the primary copy at byte 0, zeros, then the secondary copy at sector `N`.

| Offset in the table | Field | Value written |
| --- | --- | --- |
| `0x200` | chipNum (reserved) | 0 |
| `0x204` | driveType (reserved) | 0 |
| `0x208` | tag | `0x00112233` |
| `0x20C` | firstSectorNumber | `N` |
| `0x210` | sectorCount (reserved) | 0 |

`make_boot_partition_image.py make` refuses:

- a copy without an IVT at `0x400`, or without a CSF pointer;
- a copy whose IVT boot data pointer is not its self pointer + 32, because the tool reads the boot data length right after the IVT;
- a copy whose boot data length is not its own length, or not a whole number of sectors;
- a copy with a CSF Unlock command. A boot partition holds release images, and only a [dedicated revocation image](boot-hab-signing.md#sign-a-dedicated-revocation-image) may carry one. No option allows it. `make` does not read the commands of the DCD;
- a copy whose CSF cannot be read, or does not hold exactly the five commands of a release image, in order and with the key slots, formats and flags that [`hab_verify_image.py` requires](boot-hab-signing.md#5-verify-the-signature-independently);
- a copy whose boot data start is not its self pointer minus `0x400`;
- a primary copy without the table, or with `N` below ceil(primary boot data length / 512). The ROM copies the whole boot data length, fill after the CSF included, so the secondary copy must start after it. `make` also refuses an `N` inside the unsigned image, which is a necessary but not a sufficient check, because signing makes the image longer;
- a secondary copy that ends beyond `--partition-size`, the boot partition size of the product's eMMC part;
- with `--bench`, two byte-identical copies.

On the bench the two copies differ only in a signed build marker, so that a result can name the copy that ran. `PERSIST_SECONDARY_BOOT` alone cannot name it, because what the ROM does with the bit after a secondary boot is Not verified. In production both copies are the same release image, and `--bench` is not set.

`make_boot_partition_image.py extract <image> --primary <file> --secondary <file>` takes the two copies out again. It applies the same checks to each copy, except the checks of the CSF commands and the boot data start, so that a read-out can be inspected. It also refuses a first sector inside the primary copy and one path for both copies. It prints a `note:` line, and still writes the copies, when a byte between or behind them is not `0x00` or `0xFF` fill, because no check of a copy reads that byte. Check each with `tests/target/check_hab_structure.py check <copy> --medium emmc --csf present` and `hab_verify_image.py <copy> --medium emmc --srk-hash <hash> --srk-index <N>` before a release, with the SRK index that the copy was signed with (default 0). `hab_verify_image.py` makes the two checks that `extract` leaves out, and refuses the whole boot-partition image. Writing the image to a boot partition is provisioning, not the build (see [What stays out](#what-stays-out)).

**Labels:**

- The table at `0x200`, the tag `0x00112233`, firstSectorNumber as a 512-byte sector number, and that the primary copy must reserve the table: standard, Verified by public vendor document (the reference manual copy that the [eMMC evidence](evidence/boot-emmc/vendor-documents.md) records in R9).
- The five field names, their order, which fields are reserved, and that there are five: standard, Verified by public vendor document (i.MX RT1060 reference manual Rev. 3, section 9.6.7.4, Table 9-34, page 253, read in a third-party copy whose SHA-256 matches the copy that the eMMC evidence records). The manual gives no field width or byte order. Five 32-bit little-endian words are an Inference.
- Two copies in one boot partition, assembled after signing: project-specific workaround. No vendor tool for this family that builds the image was read; the SPSDK text on secondary images is for another family (evidence C-42).
- Refusing an Unlock command and a boot data start that disagrees with the self pointer: project-specific; the [HAB status page](boot-hab-status.md#independent-signature-check) gives the sources.
- The bench build marker: project-specific workaround; no source prescribes it.

**Not verified:** whether `0x200` and `N` count from the start of the enabled boot partition; whether the secondary copy needs its IVT at `0x400` from sector `N`, as this layout assumes; what an open-configuration ROM does with a damaged primary copy; whether the ROM clears `PERSIST_SECONDARY_BOOT` after a secondary boot. Each needs a board.

**CRA:** Annex I Part I (2)(h), availability of essential functions: a second copy of the first-stage bootloader, for the case that the ROM rejects the primary copy. That the ROM switches copies is Not verified on a board.

## What stays out

| Item | Why |
| --- | --- |
| HAB signing and a CSF | The [HAB plan](plans/hab-open-configuration-plan.md), Block F. The image that the build writes declares no CSF. |
| EXT_CSD writes: boot partition enable, boot bus, write protection, reset pin function | Several fields are one-time programmable; a provisioning profile is plan issue E. |
| Writing the image to a boot partition or user area | Provisioning, not the build. Zephyr's stack has no boot-partition access (investigation P16). |
| SDRAM set-up in software | The DCD does it; a board test decides whether that works on eMMC boot (plan, section 6). |
| Any board, flash, fuse or reset operation | Needs its own approval and a target with an eMMC (plan, decision D3). |
| Rollback protection | Rollback protection is not enabled; the [update agent contract](update-agent-contract.md#design-choices-and-their-sources) gives the decision. The update agent's experimental security counter check (gate G8) is off by default, covers the update path only and has only an Experimental, opt-in flash-area counter store, not tamper-resistant, that on a board only a build-only test image uses ([contract](update-agent-contract.md#security-counter-check-g8)). An Experimental option, also off by default, lets [MCUboot check the same store](update-agent-contract.md#mcuboots-own-check). In our reading the missing rollback protection is the largest gap against Annex I Part I (2)(f). That is an inference: the CRA has no rollback rule. |
| A production boot profile check | The [boot profile check](../tests/suites.md#boot-profile-check) judges a build against a named profile, `bench`, `qualification` or `with-serial-recovery`. No profile for shipping units is defined, and no CI job runs the check. |
| An SBOM of the MCUboot image | Whether `west spdx` on a sysbuild build covers the MCUboot image is Not verified ([product composition](product-composition.md#sbom)). |

## Open questions

| # | Question | Needs |
| --- | --- | --- |
| 1 | Does the boot ROM use OCRAM2 while it copies the image, and does the 64 KiB gap avoid it? | The full reference manual or a board |
| 2 | Does the ROM accept a Zephyr-built header with the NOR boot device selected, and run the DCD before the copy? | A board with an eMMC (investigation X4) |
| 3 | Does MCUboot's port work with slots on the driver while the bootloader runs from RAM? | A board with an eMMC |
| 4 | A board without a FlexSPI NOR node cannot select the NOR boot device, so it gets no boot header, and the application has no NOR for `imgtool`'s alignment. | A product board definition |
