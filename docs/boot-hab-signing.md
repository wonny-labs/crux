# HAB signing of MCUboot offline: sign a first-stage image with a throwaway key set

> **Reader and purpose:** an engineer who prepares HAB-signed MCUboot images for an open-configuration bench step, or who hands a HAB-signed image on in a release. Follow the steps to sign the NOR or the eMMC MCUboot image on your own machine with a chosen SRK, check the result offline, verify its signature independently and keep the fuse record of the key set.
> **Status:** Developer tools, not Crux interfaces: [`zephyr/boot/hab_sign_image.py`](../zephyr/boot/hab_sign_image.py) signs, [`zephyr/boot/hab_verify_image.py`](../zephyr/boot/hab_verify_image.py) verifies the signature, [`zephyr/boot/hab_fuse_record.py`](../zephyr/boot/hab_fuse_record.py) writes the fuse record and verifies an image against it. They have no stable contract.
> **Verified:** By host tests on synthetic images laid out as the repository's MCUboot builds: NOR from `0x60000000` with the IVT at `0x1000`, and eMMC from `0x20210000` with the IVT at `0x400` and the vector table at `0x2000`. [`tests/build/test_hab_sign_image.py`](../tests/build/test_hab_sign_image.py), [`tests/build/test_hab_sign_provider.py`](../tests/build/test_hab_sign_provider.py), [`tests/build/test_hab_verify_image.py`](../tests/build/test_hab_verify_image.py) and [`tests/build/test_hab_fuse_record.py`](../tests/build/test_hab_fuse_record.py) need no SPSDK. [`tests/build/hab_sign_image_spsdk/test_hab_signing.py`](../tests/build/hab_sign_image_spsdk/test_hab_signing.py) signs both images with the pinned SPSDK, throwaway RSA-3072 and RSA-2048 key sets and each SRK of a set; [`tests/build/hab_verify_image_spsdk/test_hab_signing.py`](../tests/build/hab_verify_image_spsdk/test_hab_signing.py) verifies such images and refuses wrongly signed and changed ones and images of another SRK than expected; [`tests/build/hab_fuse_record_spsdk/test_hab_signing.py`](../tests/build/hab_fuse_record_spsdk/test_hab_signing.py) verifies them against a fuse record. The `boot-composition-emmc` CI check signs the eMMC MCUboot image that it builds with a throwaway RSA-3072 set and verifies the result as step 5 does ([`scripts/check-hab-signing.py`](../scripts/check-hab-signing.py)). No NOR build was signed.
> **Not verified:** That the boot ROM accepts any signed image. The check in step 5, which the signing tool also runs before it writes an image, verifies the signatures by its own reading of the CSF, which follows SPSDK's public source and has not been compared with the boot ROM. What the signing step and the check showed, and the label of each mechanism, are on the HAB status page: [Offline signing step](boot-hab-status.md#offline-signing-step) and [Independent signature check](boot-hab-status.md#independent-signature-check).

This page approves no board, fuse or key operation. The rules on keys and the approvals in force are on the [HAB status page](boot-hab-status.md#owner-decisions-on-record).

## Before you start

You need:

- the unsigned MCUboot image:
  - NOR: `mcuboot/zephyr/zephyr.bin` of a [boot composition](boot-composition.md) build that passes your own MCUboot key (`-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE`);
  - eMMC: `mcuboot.bootable.bin`, written by `zephyr/boot/make_emmc_boot_image.py make` as the [eMMC boot path](boot-emmc-boot-path.md) describes. Sign it after that step, never before;
- Python 3.12, and SPSDK at the version pinned in [`tests/target/hab-requirements.txt`](../tests/target/hab-requirements.txt), installed outside the repository (step 1);
- a key folder outside every Git work tree and outside any folder that a cloud service synchronises or backs up. Name a folder that does not exist yet; the tool creates it with mode 700 and refuses an existing folder that is not empty or not mode 700.

Rules for every run:

- The key sets are throwaway. Never commit, copy or program a key, a certificate, an SRK table, an SRK hash, a fuse record or a signed image (a signed image holds certificates). The signing tool, `zephyr/boot/hab_sign_image.py`, refuses a key folder or an output inside a Git work tree.
- Use RSA-3072 for every signature. Use an RSA-2048 set only as the control for step 1 of the HAB probe.
- Do not use the vendor's Code Signing Tool (CST): it needs a licence review and its own approval.
- Records say "the image has a well-formed CSF" or "structure verified offline", never "authenticated" or "secure".

Abbreviations: Command Sequence File (CSF), Super Root Key (SRK), Image Vector Table (IVT), Device Configuration Data (DCD), FlexSPI configuration block (FCB).

## 1. Install the pinned SPSDK

```sh
python3.12 -m venv "$HOME/hab-tools"
"$HOME/hab-tools/bin/pip" install -r tests/target/hab-requirements.txt -c tests/target/hab-constraints.txt
export PATH="$HOME/hab-tools/bin:$PATH"
nxpimage --version
```

Expected: the version in `tests/target/hab-requirements.txt`. The tool refuses another version.

## 2. Create a throwaway key set

```sh
KEYS="$(mktemp -d)/hab-keys"
python3 zephyr/boot/hab_sign_image.py keys -o "$KEYS/rsa3072" --key-size 3072
```

For the probe control only, add `keys -o "$KEYS/rsa2048" --key-size 2048`. Each set has four SRKs, their SRK table, and for each SRK a CSF key and an IMG key with certificates that this SRK issued (`CSF<N>_0` and `IMG<N>_0` for SRK N). The command prints paths only.

## 3. Sign the image

```sh
python3 zephyr/boot/hab_sign_image.py sign zephyr.bin --medium nor \
    --keys "$KEYS/rsa3072" --key-size 3072 -o "$OUT/nor/mcuboot.hab-signed.bin"
python3 zephyr/boot/hab_sign_image.py sign mcuboot.bootable.bin --medium emmc \
    --keys "$KEYS/rsa3072" --key-size 3072 -o "$OUT/emmc/mcuboot.hab-signed.bin" --max-size <RAM size in bytes>
```

`$OUT` is a folder outside every Git work tree. The file name gives neither the medium nor the key size, so write each medium, and a probe image signed with the RSA-2048 set, into its own folder. The signing tool creates the folder and replaces a file of the same name. For a boot partition with a [secondary copy](boot-emmc-boot-path.md#secondary-copy), sign the two copies as `mcuboot-primary.hab-signed.bin` and `mcuboot-secondary.hab-signed.bin`.

For eMMC, pass the bootloader's RAM size (`CONFIG_SRAM_SIZE` times 1024): the boot ROM copies the whole signed image, CSF included, into that RAM.

The image is signed with SRK 0 unless you pass `--srk-index 1`, `2` or `3`. The tool then writes that index into the Install SRK command and signs with the CSF and IMG keys that this SRK issued. The SRK table is the same for every index, so the SRK hash, and the fuse record of step 6, do not change. Use another index only when the release plan names it, for example after a move off SRK 0. Pass the same index to the checks of steps 5 and 6.

The tool keeps the bytes before the IVT (the FCB for NOR; for eMMC, zeros, or zeros and the secondary image table at `0x200` when `make_emmc_boot_image.py` wrote it with `--secondary-sector`, as the [eMMC boot path](boot-emmc-boot-path.md#secondary-copy) describes), signs the image's own DCD and the payload after the header area (`0x2000` for NOR, `0x1000` for eMMC), and writes the result only if all of these pass:

1. `nxpimage hab parse` reads the signed container, for NOR and eMMC alike;
2. `tests/target/check_hab_structure.py` reports "structure consistent" with the CSF and the DCD declared present;
3. every SRK, the CSF key (CSFK) and IMG certificates, and both signatures have the declared RSA size;
4. the prefix, the payload, the DCD, the start and the entry equal the input byte for byte, and the image signature covers the IVT, the boot data, the DCD and the payload. This comparison finds a changed byte; it is not a signature check;
5. the boot data length equals the file size, and an eMMC image is a whole number of 512-byte sectors;
6. the independent check of [step 5](#5-verify-the-signature-independently) passes: the boot data start, the SRK table hash, the SRK that `--srk-index` names, the certificate chain, both signatures and the bytes after the CSF. The expected SRK hash is `--srk-hash` if you pass it, else the hash of the key set's own SRK table. Only the first makes the root of trust independent of the key set; the signatures are checked either way.

It refuses an input that already has a CSF pointer, and an input whose header area holds bytes other than the IVT, the boot data, the DCD and `0x00` or `0xFF` fill, because signing would drop them. The tool copies the key set into its private temporary folder, checks and signs with the copies, and deletes them on every exit. It refuses a CSF or IMG key file that holds no PEM private key. Before signing, it refuses a CSF or IMG key that does not match its certificate (`nxpcrypto key verify`), because SPSDK itself signs with a mismatched pair without an error. It also refuses a key that SPSDK cannot load, such as an encrypted key: the message says "could not be checked" and quotes SPSDK's error. If an SPSDK command runs for more than 600 seconds, the tool stops with exit status 2 and writes nothing. Run it with the Python of step 1: check 6 needs the `cryptography` package of that environment. Without it the tool stops with exit status 2 before `nxpimage hab export`, so nothing is signed.

### Sign through a signature provider

A CSF or IMG key that is not a file, such as a key that a signing service holds, signs through an SPSDK signature provider. Pass its SPSDK signer string in place of that role's key file:

```sh
python3 zephyr/boot/hab_sign_image.py sign zephyr.bin --medium nor --keys "$KEYS/rsa3072" --key-size 3072 \
    --csf-signer "type=<provider>;<name>=<value>" --img-signer "type=<provider>;<name>=<value>" \
    --srk-hash <64 hexadecimal digits> -o "$OUT/nor/mcuboot.hab-signed.bin"
```

The provider must be installed in the SPSDK environment of step 1, where SPSDK finds it through the entry point group `spsdk.sp`. The key folder still gives the SRK table and the certificates; the key file of a role with a signer string is neither needed nor checked before signing. With `--srk-index`, the certificates are those of that SRK, and the provider must hold the CSF or IMG key that this SRK issued. SPSDK cannot compare a provider's key with its certificate before signing, and it signs with a wrong key without an error, so check 6 is the only check that finds a wrong key. For that reason `--srk-hash` is required with a signer string; take it from the fuse record, as step 5 says. The tool refuses a signer string of the `file` and `interactive_file` types, one with single or double quotes, backslashes or control characters (C0, DEL or C1), and one that gives a name twice, such as a second `type=`. The `--srk-hash` requirement and the refusal of the `file` types are project decisions of 22 December 2026 ([status page](boot-hab-status.md#offline-signing-step)).

A signer string must hold no secret, such as a password or an access token: it is a command-line argument, so other users of the machine can read it in the process list. Give a provider its credentials another way, such as its own configuration.

No provider for a real signing service is part of this repository. The only provider is the test-only [`tests/target/hab_signature_provider.py`](../tests/target/hab_signature_provider.py): it passes a SHA-256 digest to a stub of a signing service, which signs with a throwaway key file, and it calls no service. [`tests/build/hab_signature_provider_spsdk/test_hab_signing.py`](../tests/build/hab_signature_provider_spsdk/test_hab_signing.py) shows with it that signing through the provider gives the same bytes as signing with the key files, and that a provider key that does not match its certificate is refused after signing.

### Sign a dedicated revocation image

By the vendor's public sources, software that is to revoke an SRK needs SRK revocation left unlocked by the boot ROM. For the RT1060 this is Not verified ([evidence B-62](evidence/boot-bootloader-update/b-nxp-rom-fuses-hab.md#4-question-4-hab-consequences-of-an-updatable-bootloader)). The CSF Unlock command keeps a named feature from being locked when the ROM exits (SPSDK 3.14.1, `spsdk/data/jsonschemas/sch_hab.yaml`). `--unlock-srk-revocation` adds that command for SRK revocation.

The input, `<revocation image>.bin`, is the unsigned image of separate software that is built only for the revocation, in the same NOR or eMMC layout. It is never the MCUboot image of [step 3](#3-sign-the-image):

```sh
python3 zephyr/boot/hab_sign_image.py sign "<revocation image>.bin" --medium nor --keys "$KEYS/rsa3072" --key-size 3072 \
    --unlock-srk-revocation -o "$OUT/nor/revocation.hab-signed.revocation-only.bin"
python3 zephyr/boot/hab_verify_image.py "$OUT/nor/revocation.hab-signed.revocation-only.bin" --medium nor --unlock-srk-revocation \
    --srk-hash <64 hexadecimal digits>
```

Expected: the signing tool says that the image is a dedicated revocation image, and the check prints one line that starts with `PASS:` and says "a revocation image and not a release image". [Step 5](#5-verify-the-signature-independently) says where the SRK hash comes from.

- **Use it only for a dedicated revocation image, never for a release MCUboot image.** Revocation is permanent, and by those sources an image with this command leaves it unlocked for the software that runs after the ROM, on each boot. A release image needs no such access, so it must not carry the command.
- The option takes no value and works only with its full name. It unlocks SRK revocation in the fuse controller (OCOTP) and nothing else, and no option asks for another engine or feature.
- Without the option the tool writes no Unlock command, and its check after signing refuses one.
- `make_boot_partition_image.py make` refuses a copy with an Unlock command, and no option allows it, because a boot partition holds release images ([secondary copy](boot-emmc-boot-path.md#secondary-copy)).
- The checks of steps 5 and 6 do not accept one kind of image as the other. Without `--unlock-srk-revocation` the check of step 5 refuses every Unlock command. With it, the check requires exactly this one command and refuses an image without it. The fuse record check of step 6 has no such option and refuses a revocation image; pass the SRK hash of the record to the command above instead.
- `inspect` and the structure checker of step 4 do not report an Unlock command.

**Not verified on hardware:** what the boot ROM does with this command. No board ran such an image. The encoding comes from public sources, which the [HAB status page](boot-hab-status.md#offline-signing-step) lists. This page gives no steps for the revocation itself, which is a fuse operation and needs its own approval.

## 4. Check the signed image and the controls

```sh
python3 zephyr/boot/hab_sign_image.py inspect "$OUT/nor/mcuboot.hab-signed.bin" --medium nor --key-size 3072
python3 tests/target/check_hab_structure.py check "$OUT/nor/mcuboot.hab-signed.bin" --medium nor --csf present --dcd present
python3 tests/target/check_hab_structure.py check zephyr.bin --medium nor --csf absent
```

Expected: exit 0 for all three, `Install SRK selects SRK 0 of 4` (or the index you signed with), `Result: sizes match RSA-3072` and `Result: structure consistent`. Use `--medium emmc` for the eMMC image.

The negative control is a copy with the CSF pointer (the IVT word at IVT offset plus `0x18`) set to zero. It must fail:

```sh
python3 -c 'import sys; d = bytearray(open(sys.argv[1], "rb").read()); o = int(sys.argv[3], 0) + 0x18; d[o:o + 4] = bytes(4); open(sys.argv[2], "wb").write(d)' \
    "$OUT/nor/mcuboot.hab-signed.bin" "$OUT/zeroed.bin" 0x1000
python3 tests/target/check_hab_structure.py check "$OUT/zeroed.bin" --medium nor --csf present
```

Expected: exit 1, `Result: structure inconsistent`. The IVT offset is `0x400` for eMMC.

Record the SHA-256 of each signed image (`shasum -a 256`), the key size, the input path and the Crux revision. Two signings of the same input with the same key set give the same file.

## 5. Verify the signature independently

SPSDK signs without an error even with a wrong key, and step 4 checks structure and sizes, not signatures. `zephyr/boot/hab_verify_image.py` checks that the signature in the signed image is valid and chains to the intended root of trust. It uses no SPSDK command and does not call the signing tool. The signing tool runs it before it writes an image (step 3, check 6); run it again on every signed image before the image leaves your machine, with the SRK hash from the fuse record. In a release, run it as the last step before a HAB-signed image is handed on.

First get the expected SRK hash. In a release, take it from the product's fuse record (step 6), never from the key set that signed the image: the check is independent only if its expected value is. No product fuse record exists yet; it belongs to the closed-configuration work, which the [HAB status page](boot-hab-status.md#what-a-next-step-needs) lists as not started. For the throwaway set of step 2, compute it from the four SRK certificates, in the order in which the keys command built the SRK table:

```sh
set -- "$KEYS"/rsa3072/crts/SRK*_rsa3072_ca_cert.pem
nxpcrypto rot calculate-hash -f mimxrt1060 -k "$1" -k "$2" -k "$3" -k "$4"
```

Expected: `RoT hash: '<64 hexadecimal digits>'`. Then run the check with the Python of the SPSDK environment, which holds the `cryptography` package that the check needs (step 1 put it first on `PATH`):

```sh
python3 zephyr/boot/hab_verify_image.py "$OUT/nor/mcuboot.hab-signed.bin" --medium nor --srk-hash <64 hexadecimal digits>
```

Expected: exit 0 and one line that starts with `PASS:` and names the SRK the certificates chain to. Use `--medium emmc` for the eMMC image. The check expects SRK 0; for an image signed with another SRK, pass the same `--srk-index`. An image that selects another SRK than expected fails. On a failure the check prints one line that starts with `FAIL:`, names the failed check and says what to do, and exits 1. Exit 2 means a usage error, an unreadable file or a missing `cryptography` package. `-h` prints the usage and exits 0 without verifying, so a script that wraps the check must require exit 0 and a line that starts with `PASS:`. Do not hand on an image that does not pass.

Check one signed image at a time, as the signing step wrote it. A [boot-partition image](boot-emmc-boot-path.md#secondary-copy) holds two signed copies, so the check refuses it as a whole. Take the copies out into a folder of their own, so that they do not replace the signed originals, and check each one:

```sh
mkdir -p "$OUT/emmc/extracted"
python3 zephyr/boot/make_boot_partition_image.py extract <boot-partition image> --primary "$OUT/emmc/extracted/mcuboot-primary.hab-signed.bin" --secondary "$OUT/emmc/extracted/mcuboot-secondary.hab-signed.bin"
python3 zephyr/boot/hab_verify_image.py "$OUT/emmc/extracted/mcuboot-primary.hab-signed.bin" --medium emmc --srk-hash <64 hexadecimal digits>
python3 zephyr/boot/hab_verify_image.py "$OUT/emmc/extracted/mcuboot-secondary.hab-signed.bin" --medium emmc --srk-hash <64 hexadecimal digits>
```

Expected: one line that starts with `PASS:` for each copy.

To see the check refuse a wrong root of trust, pass the SRK hash of another key set. Create a second set as in step 2 and compute its hash as above:

```sh
python3 zephyr/boot/hab_sign_image.py keys -o "$KEYS/other" --key-size 3072
set -- "$KEYS"/other/crts/SRK*_rsa3072_ca_cert.pem
nxpcrypto rot calculate-hash -f mimxrt1060 -k "$1" -k "$2" -k "$3" -k "$4"
python3 zephyr/boot/hab_verify_image.py "$OUT/nor/mcuboot.hab-signed.bin" --medium nor --srk-hash <hash of the other set>
```

Expected: exit 1 and one line that starts with `FAIL:` and says that the SRK table hash in the image differs from the expected one: the image is signed for another root of trust. An image signed with the other set and checked against the first set's hash fails in the same way.

[`scripts/demo-secure-boot.py`](../scripts/demo-secure-boot.py) runs steps 2 to 5 on a synthetic NOR image, then this refusal and the refusal of an image with one changed byte or without a CSF. It keeps the throwaway keys in a temporary folder and deletes them. Run it with the Python of step 1; `--list` shows its steps and `--step <name>` runs one.

Keep the check's output beside the record, with the image's SHA-256, as tool output, not as a record statement. Whether a record may say more after a pass is an open owner decision (the record step of the [offline signing section of the HAB open-configuration plan](plans/hab-open-configuration-plan.md#block-d-offline-signing-and-structure-verification)); until it is decided, the record wording of [Before you start](#before-you-start) applies.

A pass shows:

- the SRK table in the image has the expected hash, computed as SPSDK computes the fuse value: SHA-256 over the SHA-256 of each table entry;
- the Install SRK command selects the expected SRK, and the CSFK certificate and the IMG certificate are both signed by that SRK, and every key is RSA of at least 2048 bits;
- the CSF signature verifies with the CSFK over the CSF header and commands, and the image signature verifies with the IMG key over its address blocks;
- the image signature covers the IVT, the boot data, the DCD and the entry address, and every unsigned byte from the IVT to the CSF is `0x00` or `0xFF` fill;
- the boot data start is the IVT self pointer minus the IVT offset, so the boot data and the signed blocks agree on the address of the first byte of the image. For eMMC, this is the address to which the boot ROM copies the image;
- from the CSF to the end of the file there are only the CSF commands, the five records they name, signed bytes and `0x00` or `0xFF` fill. A signature record holds only the fields that the signing step writes, then fill. So this part of the file holds no second copy, unless the image signature covers it.

The check fails closed. It accepts exactly five commands, in this order: Install SRK with SHA-256 into slot 0; Install CSFK into slot 1 from slot 0; Authenticate CSF with slot 1; Install Key of the IMG key from slot 0 into slots 2 to 5; Authenticate Data with that slot and with blocks. With `--unlock-srk-revocation`, for a [dedicated revocation image](#sign-a-dedicated-revocation-image) only, it requires a sixth and last command: an Unlock of 8 bytes for the OCOTP engine with the SRK-revocation feature alone. A missing or unreadable CSF, any other command or order, records that overlap, a certificate it cannot read and an RSA key under 2048 bits each fail it.

A pass does not show:

- that the boot ROM accepts the image. The ROM's own rules, such as the certificate fields it reads, SRK revocation and engine settings, are not public and are not checked, and no board ran the image;
- which build the image holds: any image signed with the expected SRK of the same key set passes. Compare the image's SHA-256 with the recorded one;
- anything about the bytes before the IVT (the FCB for NOR, the secondary image table for eMMC), which HAB does not sign;
- that the boot data length and the plugin flag are right. The signing tool checks the length (step 3, check 5); the structure checker of step 4 reports both. Read its `image_length` and `plugin` lines; they do not change its result.
- anything about the commands of the DCD. The check reads the DCD header only, so it does not look for an Unlock command there. Whether the boot ROM accepts one in a DCD is Not verified;
- certificate validity dates or extensions, which the check does not read;
- the hash-algorithm bytes of Install CSFK and Install Key, the engine and engine-configuration bytes of both Authenticate Data commands and the CSF header parameter byte, which the check does not read. It also does not require the IMG slot that this signing step writes (2). A validly signed CSF with other values passes; changing these bytes in a signed image breaks the CSF signature.

## 6. Write the fuse record and verify against it

The fuse record identifies a key set by values that are not secret: the SRK hash that a product fuses, the number of SRKs, and the SHA-256 of each SRK table entry. For a product key set, write it once, from the SRK table, and keep it with the release records. In a release, the check of step 5 takes its expected values from this record.

With the throwaway set of step 2, writing the record is an exercise of the tool only. That record is never programmed, never placed in the release records, and is deleted with the keys in step 7: the commands below write it into `$KEYS` for that reason. This is the one exception to the rule of the [HAB open-configuration plan](plans/hab-open-configuration-plan.md#6-risks) that no SRK hash of a throwaway key is recorded as a fuse value.

```sh
python3 zephyr/boot/hab_fuse_record.py write "$KEYS/rsa3072/srk_table.bin" -o "$KEYS/rsa3072.fuse-record.json"
python3 zephyr/boot/hab_fuse_record.py verify "$OUT/nor/mcuboot.hab-signed.bin" --medium nor --record "$KEYS/rsa3072.fuse-record.json"
```

Expected: `write` exits 0 and prints the SRK hash, which equals the `RoT hash` of step 5. `verify` exits 0 with one line that starts with `PASS:` and names the SRK of the set that signed the image. For an image signed with another SRK, pass the same `--srk-index` as in step 3; the index must be below the recorded SRK count. Run `verify` with the Python of step 1: it runs the check of step 5 and needs the same `cryptography` package.

`write` refuses a file that is not a whole SRK table of one to four RSA keys of at least 2048 bits, and never overwrites a record. `verify` refuses a record whose fields are not exactly those above, whose version is not the integer 1, or whose entry digests do not give its SRK hash. An image of another key set fails with the SRK table hash message of step 5. Exit statuses are those of step 5.

If `verify` reports a damaged record, do not release against it. Restore the original from the release records. Never rebuild it from the key set that signed the image: the check of step 5 is independent only if its expected value is.

The record holds no key material and names no fuse position. Take the positions of the SRK hash and of the other security fuses from the vendor's fuse map for the chip, and program nothing without the approvals of the [HAB status page](boot-hab-status.md#owner-decisions-on-record). The record is a format of this repository, not a vendor format; the hash inside it is the value that SPSDK computes (`nxpcrypto rot calculate-hash`).

## 7. Delete the keys

```sh
rm -rf "$KEYS"
```

This also deletes the exercise fuse record of step 6. The signed images hold no private key. Keep them outside every repository for as long as the bench step needs them.
