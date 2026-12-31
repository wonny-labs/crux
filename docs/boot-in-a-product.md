# Secure boot and update in a product

This how-to is for a product team that builds its application with MCUboot and signs it with its own key.
It gives each step, the page that describes it, the command and the result that shows it worked.
Reviewers who need the design, the evidence, the threat model and the open decisions read the [secure boot and update review](secure-boot-and-update-review.md).

**These steps build and sign an image only.**
No step programs, boots or resets a board, and a successful build does not show that a board boots the image: [what is verified](secure-boot-and-update-review.md#9-what-is-verified-by-build-by-run-by-nothing).
Programming a board needs approval for that task and the [board test procedure](secure-boot-board-test-procedure.md).

## Before you start

- A west workspace with Crux, set up as the [build guide](build.md) describes.
- The board is the RT1060-EVK Rev B (`mimxrt1060_evk@B//qspi`), the only board with a boot composition. For another i.MX RT1062 board, read the [porting guide](boot-porting-rt1062.md) first.
- Your own signing key, generated and kept outside every repository. This repository holds no key and no key-generation step ([argument set](boot-composition.md#the-argument-set)).

## Steps

1. **Fetch MCUboot.**
   Turn on the optional west group `crux-boot` and run `west update mcuboot`, as the [prerequisites](boot-composition.md#prerequisites) say.
   A workspace that also uses the secure management stacks lists both groups.
   **Pass:** `west update mcuboot` completes, and `<workspace>/bootloader/mcuboot` exists.
2. **Prepare Python for imgtool.**
   Install the packages that imgtool imports into the Python that the build uses, as the [prerequisites](boot-composition.md#prerequisites) say.
   Without them the signing step fails (**Inference** on that page).
   The repository's boot composition check installs them with this command:

   ```text
   python3 -m pip install -r <workspace>/bootloader/mcuboot/scripts/requirements.txt \
       -c <workspace>/crux/scripts/requirements-constraints.txt
   ```

   **Pass:** the command exits 0. Step 3 shows whether signing works.
3. **Build with the argument set and your key.**
   Use the [argument set](boot-composition.md#the-argument-set), and add your own files to its `EXTRA` arguments as that page says.
   Add your key. It must be an ECDSA P-256 key, because the argument set selects `SB_CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256`:

   ```text
   -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"<path>\"
   ```

   Without this argument the build signs with MCUboot's published test key and logs a warning that the default key is for debug use.
   **Never program an image signed with the test key to a board.**
   **Pass:** `west build` exits 0, and `zephyr.signed.bin` exists under `<build>/<image>`.
4. **Check the signature.**
   Run the check that [`scripts/test-boot-composition.sh`](../scripts/test-boot-composition.sh) runs with the test key, with your key file instead:

   ```text
   python3 <workspace>/bootloader/mcuboot/scripts/imgtool.py verify -k <key file> <path to zephyr.signed.bin>
   ```

   **Pass:** the command exits 0.
   This checks the signing tool on the build output, not a boot result.
5. **Pick the output file.**
   The build writes the unconfirmed `zephyr.signed.bin` and the padded, confirmed `zephyr.signed.confirmed.bin` ([what the build produces](boot-composition.md#what-the-build-produces)).
   Both files exist after step 3, so no check tells you which one to use; choose it yourself.
   Which file a bench revert test uses is an open decision: [review, section 5](secure-boot-and-update-review.md#5-revert-confirmation-and-the-zephyr-v442-confirmed-image-erratum).

## What your product builds itself

Crux gives the build and the signing above. A product that updates in the field also needs these parts:

| Part | Where to start |
| --- | --- |
| A transport that receives a new image. The Experimental [update commands](update-agent-contract.md#update-commands) install a signed image from the file area; the framework composes them ([capabilities](framework/capabilities.md#update-commands)). The Mbed profile has SFTP only [with wolfCrypt for SSH](decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md) (Experimental), no run covers an upload over SFTP, and no board run exists. Otherwise the transport is the product's. | The accepted rules and the recommended path in [review, section 4](secure-boot-and-update-review.md#4-the-update-flow-as-designed) |
| Staging and confirming the image. The update agent checks a supplied image, writes it to the inactive slot and asks for a test boot (`crux_update_begin()`); `crux_update_confirm()` confirms the running image on trial. | The [update agent contract](update-agent-contract.md) and the [image state contract](image-state-contract.md); their readiness is in [component readiness](component-readiness.md) |
| Production key handling: algorithm, custody, number of keys, rotation and revocation, where signing happens | The questions in [review, section 3](secure-boot-and-update-review.md#3-image-format-and-signing) |
| A recovery route for a damaged bootloader or image | [Review, section 6](secure-boot-and-update-review.md#6-recovery) |

Before you ship, read what the design does not protect against: [review, section 8](secure-boot-and-update-review.md#8-threat-model-summary-and-assumptions).
