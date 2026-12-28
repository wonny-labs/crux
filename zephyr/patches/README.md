# Patches applied with `west patch`

For developers who build MCUboot with RAM load **and** serial recovery: how to apply the patch that this combination needs, what it changes and what it does not cover.
No other image needs it.

[`patches.yml`](../patches.yml) lists the patches in the format of Zephyr's `west patch`, at the default place of that command.
The corrections of Zephyr itself are in [`patches/zephyr`](../../patches/zephyr/README.md); they are replaced in the build and change no checkout.

## Apply it

In the west workspace, with the groups `crux-boot` and `crux-serial-recovery` on and fetched (`west update mcuboot zcbor`):

```sh
west patch apply             # Crux is the manifest repository
west patch -sm crux apply    # a product's manifest imports Crux
```

- The command must report one patch, or that the patch is already applied. **Without an MCUboot checkout it applies nothing and still succeeds.** The build of the combination then fails to compile, so an unpatched bootloader cannot result.
- `west patch reverse` removes the patch.
- It changes the MCUboot checkout. **A release build refuses a changed checkout** (`scripts/check-release-clean-tree.py`, `scripts/write-mcuboot-spdx.py --release`), so this route serves development builds only. [Third-party code](../../docs/third-party-code.md) has the routes for a release.

## `mcuboot/ram-load-serial-recovery.patch`

It changes one file, `boot/bootutil/src/ram_load.c` of MCUboot 2.5.2 (`d7a6b3d9`), in two places.
Both concern `image_data_in_ram`, which tells MCUboot where to check an image: in RAM at a start, in the slot in a recovery session.

| At the pin | Effect | With the patch |
| --- | --- | --- |
| The initial value is `FIH_FAILURE`, which is a variable | The file does not compile, at any hardening level | The initial value is the constant `FIH_NEGATIVE_VALUE`, which `FIH_FAILURE` holds |
| `boot_image_data_in_ram()` returns through `FIH_RET`, but its two readers (`bootutil_img_hash.c` and `LOAD_IMAGE_DATA` in `bootutil_priv.h`) call it without `FIH_CALL` | With the fault injection hardening at low or medium, each read lowers the control-flow counter with nothing to raise it. MCUboot panics at the first start of a good image | A plain `return` |

**Do not replace the initial value with zero, or leave it out.**
Every value other than `FIH_NEGATIVE_VALUE` means "in RAM", and with the hardening off zero is `FIH_POSITIVE_VALUE`.
A recovery session that starts before MCUboot has looked for an image would then check the content of the RAM instead of the slot.

The readers lose no protection: the check of the call could never pass, and a wrong value other than `FIH_NEGATIVE_VALUE` still selects the RAM, which is what runs.

**Remaining weakness, also in upstream's intended code.** If a fault skips the call of `boot_init_image_data_in_ram()` at a start, the initial value stays: MCUboot checks the slot, but the copy in RAM runs. Upstream's `FIH_FAILURE` has the same value, so the patch does not add this weakness.

**Label:** *project-specific workaround* for an upstream defect; MCUboot's main branch has it too.
The rule that `FIH_CALL` and `FIH_RET` belong together is *standard* (`bootutil/fault_injection_hardening.h`), and `west patch` is *documented but optional* in Zephyr.
Rejected: `FIH_CALL` at the readers, because it changes two more files and `LOAD_IMAGE_DATA` is an expression.

## What the patch does not cover

- **A recovery session that `boot_serial_start()` does not open.** Only that function calls `boot_set_image_data_in_nvm()`. After `boot_go()`, whether it found an image or not, these sessions check images in RAM instead of the slot:
  - `CONFIG_BOOT_SERIAL_WAIT_FOR_DFU`, with or without `CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT`;
  - `CONFIG_BOOT_SERIAL_BOOT_MODE` with `CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT`.

  The session can then give a wrong answer about the image in a slot. It is not a way past the boot check: the next start sets the value again and checks the copy in RAM. A bootloader with these options has to skip `boot_go()` for the session, or call `boot_set_image_data_in_nvm()` after it.
- **The hardening level high** is not tested.

## Test

```sh
python3 -m unittest discover -s tests/build -p test_mcuboot_ram_load_patch.py
```

It runs MCUboot's real loader and image check on the host with the hardening off, low and medium, on a copy of the file; the workspace stays unchanged.
It needs MCUboot in the workspace, or its path in `CRUX_MCUBOOT`, and **skips the runs without one**.
Three of its tests show the defect without each part of the patch. When one of them fails after an update of MCUboot, check whether the patch can go.
It is a host test only: the images have a SHA-256 and no signature, and it builds no bootloader for a target.
