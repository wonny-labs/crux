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
| The initial value is `FIH_FAILURE`, which is a variable | The file does not compile, at any hardening level | The initial value is the constant `FIH_POSITIVE_VALUE`, "in RAM" |
| `boot_image_data_in_ram()` returns through `FIH_RET`, but its two readers (`bootutil_img_hash.c` and `LOAD_IMAGE_DATA` in `bootutil_priv.h`) call it without `FIH_CALL` | With the fault injection hardening at low or medium, each read lowers the control-flow counter with nothing to raise it. MCUboot panics at the first start of a good image | A plain `return` |

**The initial value differs from upstream's on purpose.**
`FIH_FAILURE`, which upstream means to use, holds `FIH_NEGATIVE_VALUE`, and here that means "in the slot".
If a fault then skips the call of `boot_init_image_data_in_ram()` at a start, MCUboot checks the slot, but the copy in RAM runs.
With `FIH_POSITIVE_VALUE` it still checks the copy that runs. **Do not go back to `FIH_NEGATIVE_VALUE`**, also when upstream corrects the compile error with it.
The cost is that a recovery session has to name the slot: [below](#what-the-patch-does-not-cover).

The readers lose no protection through the plain `return`: the check of the call could never pass, and a wrong value other than `FIH_NEGATIVE_VALUE` still selects the RAM, which is what runs.

**Status:** adopted for development builds only ([decision](../../docs/boot-emmc-backend-prototype.md#adopted-workarounds)). Reported upstream as [mcu-tools/mcuboot#3071](https://github.com/mcu-tools/mcuboot/issues/3071), which is open without an answer. It asks which initial value upstream wants.
**Remove it** when the pinned MCUboot corrects both places. If upstream chooses `FIH_NEGATIVE_VALUE`, keep a patch for the initial value, for the reason above.

**Label:** *project-specific workaround* for an upstream defect; MCUboot's main branch has it too.
The rule that `FIH_CALL` and `FIH_RET` belong together is *standard* (`bootutil/fault_injection_hardening.h`), and `west patch` is *documented but optional* in Zephyr.
The initial value is a *project-specific workaround* too: upstream's code starts from `FIH_FAILURE`.
Rejected: upstream's value, for the reason above; and `FIH_CALL` at the readers, because it changes two more files and `LOAD_IMAGE_DATA` is an expression.

## What the patch does not cover

- **GHSA-jchr-4hhc-j9gj, a stack overflow through deeply nested recovery commands, without a login.** MCUboot 2.5.2 does not fix it in a Zephyr build ([why](../../docs/boot-emmc-backend-prototype.md#erase-in-a-serial-recovery-session)). **Use a bootloader with serial recovery for development only until the zcbor pin in `west.yml` moves.**
- **A recovery session that `boot_serial_start()` does not open.** Only that function calls `boot_set_image_data_in_nvm()`. Without the call these sessions check images in RAM instead of the slot, whether `boot_go()` ran before them or not:
  - `CONFIG_BOOT_SERIAL_WAIT_FOR_DFU`, with or without `CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT`;
  - `CONFIG_BOOT_SERIAL_BOOT_MODE` with `CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT`.

  The session can then give a wrong answer about the image in a slot. It is not a way past the boot check: the next start checks the copy in RAM. **A bootloader with these options has to call `boot_set_image_data_in_nvm()` before the session**, and after `boot_go()` if that runs. To skip `boot_go()` is not enough.
- **A `boot_go()` after `boot_set_image_data_in_nvm()` without a reset between them.** The initial value is gone, so a fault that skips `boot_init_image_data_in_ram()` has the effect above again. Restart after a session; MCUboot's own `main.c` does not look for an image again after one.
- **The hardening level high** is not tested.

## Test

```sh
python3 -m unittest discover -s tests/build -p test_mcuboot_ram_load_patch.py
```

It runs MCUboot's real loader and image check on the host with the hardening off, low and medium, on a copy of the file; the workspace stays unchanged.
It needs MCUboot in the workspace, or its path in `CRUX_MCUBOOT`, and **skips the runs without one**.
Three of its tests show what goes wrong without a part of the patch: the file does not compile, a good image ends in a panic, and a start that misses the call runs a damaged copy. When one of them fails after an update of MCUboot, check whether that part is still needed.
It is a host test only: the images have a SHA-256 and no signature, and it builds no bootloader for a target.
