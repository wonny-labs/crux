# HAB status: what exists, what does not, and what each next step needs

> **Status:** A status page, not a decision and not a plan. It records what HAB-related work the repository holds on 16 November 2026, what is not started, and what each kind of next step needs. It adopts nothing and approves nothing.
> **Verified:** The repository contents named below, by reading them. The offline structure checker ([`tests/target/check_hab_structure.py`](../tests/target/check_hab_structure.py)) by host tests on synthetic images ([`tests/build/test_hab_structure.py`](../tests/build/test_hab_structure.py)).
> **Not verified:** Any HAB behaviour on a board, that any signature is valid, that the boot ROM accepts any image, and a signing run on a real Zephyr-built MCUboot image (the [offline signing step](#offline-signing-step) is tested on Zephyr-shaped synthetic images). The checker's layouts are the author's reading of public descriptions and of the repository's records; they agree with the output of SPSDK 3.13.0 on a plain synthetic binary (see [Software signing test](#software-signing-test-throwaway-keys-no-board)), which is not a vendor reference image. **No board result and no signature verification of any kind exists in this repository.**
> **Read this first / then:** the [boot overview](boot-overview.md), then the [secure boot development plan](plans/secure-boot-development-plan.md) (sections 3, 4 and 6), then the [HAB open-configuration plan](plans/hab-open-configuration-plan.md) for the proposed next steps.

## In one paragraph

HAB is the boot ROM's check of the first-stage image. The repository holds desk investigations of it, a plan that puts HAB work in Phase 4 (open configuration, reporting only) and Phase 5 (closed configuration, a product decision), the owner's decisions D1, D4, D5 and D6 and four amendments of 2 December 2026, an offline checker that reads the boot structures of an image file, a software signing test that makes its own throwaway keys and signed synthetic images at run time and deletes them, and an offline signing step for the MCUboot first-stage image ([HAB signing of MCUboot offline](boot-hab-signing.md)). It holds no stored key, no signed image of the real first stage, no vendor reference image and no board result. Phase 4 is Not started. Trust level T2 of the plan is not reached; neither is T0 shown on a board.

## Evidence labels

Labels follow the boot records: Verified on pinned source, Verified by build, Verified by public vendor document, Inference, Not verified. "Verified by public vendor document" here means the third-party copy of the RT1060 reference manual (Rev. 3) and public vendor tool documentation as the cited records read them, not the vendor's own download. A statement without a label is a citation of a record or a description of this repository. Documents under a non-disclosure agreement were not used for this page or for the checker, and none may be cited from them.

## What exists in the repository

| Item | What it is | Limits |
| --- | --- | --- |
| Desk record of #141 (stage 3 findings and the [boot and update investigation](boot-update-investigation.md)) | Read-only study: a Zephyr-built image has no CSF (`CSF_ADDRESS` is 0); the open-configuration expectation; candidate tools. | Desk result. SPSDK handling of a Zephyr image that already has an FCB and an IVT is Not verified (stage 3 A14). |
| Desk record of #298 ([eMMC boot feasibility](boot-emmc-investigation.md) and [vendor documents](evidence/boot-emmc/vendor-documents.md)) | The ROM's reading of an SD or eMMC boot area: IVT at `0x400`, DCD processed before the image copy (order is an Inference), open and closed behaviour. | Desk result. Where a CSF sits for an SD or eMMC image is Not verified (X7); so is the HAB event content for a blank SRK hash (X4). |
| Desk record of #299 ([bootloader update investigation](boot-bootloader-update-investigation.md) and [evidence B](evidence/boot-bootloader-update/b-nxp-rom-fuses-hab.md), rows B-4, B-17 to B-19, B-60 to B-69) | HAB in open and closed configuration, SRK hash and revocation fuses, the HAB API in the ROM, why a signed first stage adds no root of trust in open configuration (B-69, Inference). | Desk result from a third-party copy of the manual and generic HABv4 text. Which SRK slots are revocable on the RT1060 is Not verified (B-62); the RT1060 HAB API layout is Not verified (B-65). |
| [Secure boot development plan](plans/secure-boot-development-plan.md) | Trust levels T0 to T3; Phase 4 (HAB in open configuration, Not started) and Phase 5 (closed configuration and production, Not started); owner decisions D1 to D10. | A plan; it adopts only the decisions it cites. |
| Issues [#440](https://github.com/wonny-labs/crux/issues/440), [#296](https://github.com/wonny-labs/crux/issues/296), [#309](https://github.com/wonny-labs/crux/issues/309) | #440: sign the eMMC first-stage image for HAB in open configuration (planning item). #296: its acceptance criteria include a HAB-signed bootloader build for the NOR layout and a recorded root-of-trust decision. #309: the boot ROM serial downloader check on the EVKB (hardware, not run). All three were open on 16 November 2026. | Planning items. Publishing them authorises no investigation, implementation, hardware or fuse operation. |
| WP1a build check ([boot composition](boot-composition.md)) | Builds MCUboot and the controller sample and signs the **application** with a public test key using MCUboot's `imgtool`. Build-only. | This is MCUboot signing, not HAB signing. It writes no CSF and uses no HAB tool. |
| [Boot image inspector](boot-image-inspection.md) | Reads MCUboot image headers, TLVs and trailers. | MCUboot's format only. It does not read an IVT, a DCD or a CSF. |
| HAB structure checker | [`tests/target/check_hab_structure.py`](../tests/target/check_hab_structure.py): IVT position and header, boot data, DCD pointer and header, CSF pointer and header, for NOR (IVT at `0x1000`) and SD or eMMC (IVT at `0x400`), against a declared CSF presence. See [How to run the checker](#how-to-run-the-checker). | Structure only. Has read images that SPSDK 3.13.0 wrote from synthetic input, and in CI the unsigned, Zephyr-built eMMC first-stage image (`--csf absent`, build only); never a signed Zephyr-built image, a vendor reference image or a board image. A pass is not a signature verification. |
| Software signing test | [`tests/build/test_hab_signing.py`](../tests/build/test_hab_signing.py), run by the `hab-signing` CI job ([`scripts/ci/checks.toml`](../scripts/ci/checks.toml); workflow [`hab-signing.yml`](../.github/workflows/hab-signing.yml), called from `ci.yml`): generates throwaway keys in a temporary directory, signs a synthetic image with a pinned SPSDK for the NOR and the SD/eMMC layouts and runs the structure checker. See the section below. | Software only. No board, fuse or stored key. Not a signature verification. |
| Offline signing step | [`zephyr/boot/hab_sign_image.py`](../zephyr/boot/hab_sign_image.py) with its how-to, [HAB signing of MCUboot offline](boot-hab-signing.md): creates a throwaway key set outside every Git work tree, HAB-signs the NOR or eMMC MCUboot image with the pinned SPSDK, and reads the key and signature sizes in the CSF. Host tests: [`tests/build/test_hab_sign_image.py`](../tests/build/test_hab_sign_image.py). See [below](#offline-signing-step). | Software only. Not a signature verification. Tested on Zephyr-shaped synthetic images, not on a real MCUboot build. No CI job installs SPSDK for these tests. |
| SPSDK approvals | The SPSDK download was approved under #141 A2 (recorded 2 November 2026). On 16 November 2026 the owner approved throwaway keys for this test under the conditions stated [below](#software-signing-test-throwaway-keys-no-board). On 8 December 2026 the owner approved, in the Secure Boot chat, offline HAB signing of MCUboot on the author's machine with one throwaway RSA-3072 and one throwaway RSA-2048 key set, kept outside every repository and deleted afterwards, with the pinned SPSDK in a virtual environment outside the repository. | CST and the Secure Provisioning tool have no approval. The 8 December approval covers no board, fuse or persistent key. |
| Public-source tooling research | A desk summary of the public NXP tooling for RT1060 secure boot (SPSDK `nxpimage hab`, `sdphost`, `blhost`, CST, Secure Provisioning, the flashloader). It sits outside the repository; the plan's section 7 and the [HAB open-configuration plan](plans/hab-open-configuration-plan.md) carry what they use. | Public pages, summarising fetches; nothing was installed or run. |

## Not started

None of the following exists: a signed image of the real first-stage image (the [offline signing step](#offline-signing-step) exists, but no real MCUboot build has been signed with it in the repository's checks); a stored key, certificate or SRK table of any kind (the signing test creates and deletes its own); a run of `sdphost`, `blhost` or CST; a first-stage image for the NOR layout that carries a CSF; a signing step for the eMMC first-stage image that CI builds (build only, see the [eMMC boot path](boot-emmc-boot-path.md)); a HAB event read; an SRK hash in any fuse; a closed configuration. No fuse operation on the RT1060-EVKB is recorded in the repository. No board result about HAB exists.

## What a next step needs

| Kind | Examples | Needs |
| --- | --- | --- |
| **Board-free, no key** | The structure checker (done); a plan for signing and for the hardware block ([HAB open-configuration plan](plans/hab-open-configuration-plan.md)); a licence review of the tools; fixtures and checks for the layouts of the SDP-download variant. | Nothing beyond the task's approval. |
| **Board-free, with throwaway keys** | The software signing test (below; approved for temporary, per-run keys only); signing the real first-stage image; the question whether SPSDK accepts a Zephyr image with an FCB and an IVT (A14). | Per-run keys in a temporary directory for the test: approved on 16 November 2026, with the conditions below. Offline signing of MCUboot with one throwaway RSA-3072 and one throwaway RSA-2048 set, deleted afterwards: approved on 8 December 2026 (row "SPSDK approvals" above). A persistent key set: **not approved**. Keys stay outside every repository. |
| **Board, open configuration, no fuse write** | A HAB event read; the ROM serial downloader check (#309), which may share a session with it (#141 owner decision 8); showing that the ROM runs an image that carries a CSF in open configuration. | A separately approved hardware task with a verified target, probe and setup, a custody arrangement for the board and a stop rule. **Not given.** The RT1060-EVKB is open and stays open. |
| **Board, closed configuration** | Programming SRK hash fuses, setting SEC_CONFIG, a flashloader signed under the device's SRK, revocation, debug lockdown, a hardware anti-rollback counter. | A decision on D1 (which the owner approved as "plan for it in production") turned into a product fuse plan, key custody and a signing ceremony, and a board that may be locked ([#141 decision 11](boot-update-investigation.md) defers a dedicated board). No fuse operation is approved. **Phase 5; not started.** |

## Owner decisions on record

D1 to D6 are in [section 6 of the plan](plans/secure-boot-development-plan.md#6-decisions-the-owner-needs-to-make) (15 November 2026). The four rows after them are the owner's 2 December 2026 amendments (A1 to A4) on the HAB probe and on key custody; this page is their record. Each approves its recommendation as the table words it and nothing more.

| Decision | As recorded | What it does not approve |
| --- | --- | --- |
| D1 | Products may use the closed security configuration; plan for it in production, keep development and the EVKB open. | Any fuse operation; a date; a board that may be locked. |
| D4 | Hardware anti-rollback source: an application-side check only until D1; then pick by board features. | A fuse-backed counter or any fuse operation. |
| D5 | Recovery versus lockdown in production: keep a signed-only recovery path, decided together with D1. | Closing a board or a serial-download policy for a product. |
| D6 | HAB key algorithm and size, key custody: RSA-3072 or larger, offline keys in an HSM, up to four SRK slots. Which slots are revocable stays Not verified. | Creating or provisioning any key. No key is created or provisioned by this decision. |
| RSA-2048 probe control | An RSA-2048 throwaway key set is allowed as a control, for the HAB probe step 1 only. The product key class stays D6. | RSA-2048 for any product key; creating any key (that needs its own task approval, plan O1); a fuse operation; a board run; a CST download. |
| No vendor signing tool now | The Code Signing Tool (CST) is not used now. Its licence review and a separate approval stay required before any use. | A CST download or run; a decision against CST for later phases; a fuse operation; a product key; a board run. |
| Key custody | The Super Root Keys (SRKs) stay offline in a hardware security module (HSM); D6 is unchanged. Where the Command Sequence File (CSF) and image (IMG) signing keys are held is decided later, in a closed-configuration decision record that does not exist yet. A cloud key service is the candidate. Until that record exists, D6 applies. | Creating or provisioning any key; a decision on where the CSF and IMG keys are held; any account with or call to a cloud key service; a closed configuration; a fuse plan; a fuse operation; a board run; a CST download. |
| HAB probe step 1 | Adds a probe to the route of [Block G of the plan](plans/hab-open-configuration-plan.md#block-g-hardware-block-h-hab-1-a-hab-event-read-in-open-configuration). The probe runs in RAM only, on a board with blank fuses, and reads the HAB events through the ROM HAB API from code on the target. The RT1060 layout of that API is Not verified from public sources (B-63 to B-65). It runs with two throwaway key sizes: RSA-3072, the D6 class, and RSA-2048, the control. For this probe it replaces only Block G's three-image set (I1 to I3). Block G's other limits stay: the security configuration is read with `sdphost` first; only the four `sdphost` commands of Block G; no fuse or flash tool; no key material on the board; the boot switch is restored and the board power-cycled afterwards. With blank fuses step 1 may be inconclusive (Not verified, #141 stage 3 A13). | A board run without its own task approval naming the board, the time and who holds the board; any fuse write (a step that needs one comes later, with its own board approval, after the closed-configuration decision record); a flash write; a later probe step; a closed configuration; a product key; a CST download. |

D6 is the basis for product keys. It does not approve throwaway development keys; the plan lists that approval as a separate request (O1). The RSA-2048 probe control only sets the size of a control set for the probe; it creates no key.

## What the public sources say, in short

These statements are cited from the records above and carry their labels there.

| Statement | Label | Where |
| --- | --- | --- |
| In open configuration the ROM runs HAB, logs authentication errors and boots anyway, even when authentication data is missing or incorrect. In closed configuration an authentication error aborts the boot to the serial downloader. | Verified by public vendor document | B-4; [vendor documents](evidence/boot-emmc/vendor-documents.md) R8 |
| The IVT offset is `0x1000` for FlexSPI NOR and `0x400` for SD and eMMC. | Verified by public vendor document | [vendor documents](evidence/boot-emmc/vendor-documents.md) R4 |
| The IVT carries entry, DCD, boot data, self and CSF pointers; the boot data carries start, length and plugin. | Verified by public vendor document | B-60, B-67 |
| A Zephyr-built image has no CSF; the pinned layout puts the FCB at `0x0`, the IVT at `0x1000`, the boot data at `0x1020` and the DCD at `0x1030` for the RT1060 NOR boards. | Verified on pinned source | [pinned source findings](evidence/boot-emmc/pinned-source-findings.md) P5; [boot and update investigation](boot-update-investigation.md), Stage 7 |
| With blank SRK hash fuses, open configuration can at best show that a CSF was processed and which checks failed, not a passing authentication. | Not verified for the RT1060 | #141 stage 3 A13; B-69 |
| A signed first stage in open configuration adds checking and reporting but no root of trust. | Inference | B-69 |
| Whether SPSDK accepts a whole Zephyr image that already has an FCB and an IVT, and whether it fully replaces the legacy CST for the RT1060. The offline signing step avoids the first question: it gives SPSDK the payload and the DCD, not the whole image (see [Offline signing step](#offline-signing-step)). | Not verified | #141 stage 3 A14, B6 |
| The SPSDK device data for the RT1060 is an alias chain (Verified by public vendor document, B-15); that its memory map is wrong for the RT1060, because it disagrees with the manual, is Inference. | Mixed, as stated | B-15, B-16 |
| What HAB event data the serial downloader returns in open configuration with a blank SRK hash. | Not verified | B-11, #141 A13 |

## Software signing test (throwaway keys, no board)

**Approval and its limits.** The project owner approved, in the Secure Boot chat on 16 November 2026 about 17:55 UTC, the recommended scope of a list that included throwaway HAB development keys generated in a temporary folder outside every repository, a signing test with the structure checker in CI, discarded after the test and never committed (relayed second-hand by the Secure Boot session). It covers only keys that the test creates in a temporary directory at run time, outside every repository, never reused, deleted afterwards and never committed. It does not cover a persistent key set, a key on any other host, hardware, a fuse or SRK hash write, a closed configuration, production or reusable keys, or CST. The approval came second-hand, not from the owner directly.

**What the test does** (`tests/build/test_hab_signing.py`, run by the `hab-signing` CI job and skipped elsewhere unless SPSDK is installed): `nxpcrypto pki-tree hab` creates an RSA-3072 tree with four SRKs; `nxpcrypto rot export` writes the SRK table; `nxpimage hab export` signs a synthetic application for the NOR layout (start `0x60000000`, IVT `0x1000`) and the SD/eMMC layout (start `0x80000000`, IVT `0x400`); the structure checker reads the result as a bare container and as a device image. Controls: an unsigned export declared signed, and a copy with the csf pointer zeroed, are rejected.

**Dependency decision (stated plainly).** A new pinned CI test dependency, SPSDK 3.13.0, licence BSD-3-Clause on PyPI as read; the licences of its binary dependencies are Not verified. SPSDK and its 52 dependencies are pinned in [`tests/target/hab-constraints.txt`](../tests/target/hab-constraints.txt) without hashes. Cost: a separate CI job, `hab-signing` in [`scripts/ci/checks.toml`](../scripts/ci/checks.toml), which the full tier runs for every change that is not documentation only ([CI selection rules](ci.md#selection-rules)); the first Linux CI run (28 November 2026) took 0.2 minutes to install SPSDK into a virtual environment and 0.3 minutes for the test. The job keeps that environment in the cache folder outside the checkout (`CRUX_CACHE_DIR`), not in the source tree. The pins come from a macOS freeze; that Linux run installed exactly the pinned versions plus `setuptools` 83.0.0, which `pip freeze` leaves out and which is now pinned too. The job has its own runner; the host and Zephyr jobs are unchanged.

**What a first run of the pinned tool showed** (author's local run on a Mac with SPSDK 3.13.0; the Linux CI run of 28 November 2026 ran the same test, 6 tests OK and none skipped, and its log records no more than that):

| Observation | Label |
| --- | --- |
| `nxpimage hab export` writes a bare HAB container whose IVT is at file offset 0; the device image is that container behind `ivtOffset` bytes (the `bootable-image` layout of B-15). The boot data length counts those bytes, which are not in the file. The checker has a `--layout container` mode for this. | Verified by command (local run of SPSDK 3.13.0 on synthetic input) |
| The IVT header word reads `d1 00 20 40` (tag `0xD1`, big-endian length 32, version `0x40`); the boot data sits at self plus `0x20`; the boot data start equals self minus the IVT offset; the CSF header reads tag `0xD4`, version `0x42` and a big-endian length of 80 bytes. These agree with the checker's reading. | Verified by command for SPSDK output only; not compared with a vendor reference image or the ROM |
| The CSF header length (80 bytes) covers the commands. The reserved region after it is larger (`0x2000` in the NOR run), so the checker's "CSF length" is the declared command length, not the size of the whole region. | Verified by command; what the rest of the region holds is Not verified |
| `nxpimage hab verify` of 3.13.0 reported success for a copy with one payload byte changed. It is therefore not a signature check in this use; neither is the structure checker. | Verified by command (manual trial); why it passes is Not verified |
| SPSDK accepted a plain binary for `mimxrt1060` in both layouts. Whether it accepts a Zephyr-built image with an FCB and an IVT is not tested. | Verified by command; A14 stays Not verified |

## Offline signing step

**What it does** ([`zephyr/boot/hab_sign_image.py`](../zephyr/boot/hab_sign_image.py); the steps are in [HAB signing of MCUboot offline](boot-hab-signing.md)): it splits the unsigned image at the header area (`0x2000` for NOR, `0x1000` for eMMC), passes the payload, the image's own DCD, the start address and the entry to `nxpimage hab export`, and writes the bytes before the IVT followed by the HAB container. It then checks the result with `nxpimage hab parse`, the structure checker, its own reading of the CSF (the RSA size of each SRK, of the CSFK and IMG certificates, and the length of each signature) and a byte comparison with the input.

**What the tests showed** (`tests/build/test_hab_sign_image.py` with SPSDK 3.13.0 on macOS, on Zephyr-shaped synthetic NOR and eMMC images, the eMMC one made by `make_emmc_boot_image.py`; throwaway RSA-3072 and RSA-2048 sets created and deleted by the test):

| Observation | Label |
| --- | --- |
| The payload, the DCD bytes, the start, the entry and the bytes before the IVT reproduce byte for byte. The boot data length equals the size of the signed image, and the eMMC images are whole 512-byte sectors. | Verified by command, on synthetic images only |
| SPSDK writes its own IVT (version `0x40`, where Zephyr writes `0x41`) and places the DCD at IVT offset plus `0x40` (Zephyr: plus `0x30`). The pointers follow the new places. | Verified by command, on synthetic images only |
| The image signature covers three blocks: the IVT and boot data (`0x40` bytes), the DCD, and the payload. Padding between them is not covered. | Verified by command, on synthetic images only |
| The SRK table holds four RSA keys of the set's size, the CSFK and IMG certificates hold keys of that size, and both CMS signatures are 384 bytes for RSA-3072 and 256 bytes for RSA-2048. | Verified by command; sizes only, no signature verified |
| Two signings of the same input with the same key set and timestamp give the same file. | Verified by command |
| The `nxpimage hab get-template` output for `mimxrt1060` has no `*_SignProvider` keys. Each of `AuthenticateCSF` and `AuthenticateData` has a `Signer` key that takes a signature provider configuration string (`type=file;file_path=...` in the tests) or a key file path. | Verified by command; whether another provider type works is Not verified |
| Whether SPSDK fully replaces CST for the RT1060, and whether the SPSDK RT1060 device data is right: not answered. The step passes the IVT offset and the header area size explicitly (NOR `0x1000` and `0x2000`, eMMC `0x400` and `0x1000`); for NOR they equal the template defaults for `flexspi_nor`. | Not verified |

## How to run the checker

```sh
python3 tests/target/check_hab_structure.py check first-stage.bin --medium nor --csf absent
python3 tests/target/check_hab_structure.py check container.bin --medium nor --layout container --csf present
python3 tests/target/check_hab_structure.py check first-stage.bin --medium emmc --csf present --dcd present --json
python3 -m unittest tests/build/test_hab_structure.py
```

`--medium` sets the expected IVT offset (`nor` `0x1000`, `sd` and `emmc` `0x400`). `--layout` is `image` (default: a device image) or `container` (a bare HAB container with the IVT at file offset 0, as `nxpimage hab export` writes it). `--csf` is required: the image is declared to carry a CSF or not, and the checker fails when the csf pointer disagrees. `--dcd` is optional and declares the DCD the same way. The checks:

| Check | Fails when |
| --- | --- |
| `ivt` | No IVT tag `0xD1` at the expected offset. The message says when an IVT-like header sits at the other medium's offset. |
| `ivt_header` | The header length is not 32 or the version is not `0x40` or `0x41`. |
| `boot_data` | The boot data pointer is zero, below the image base or beyond the file; the boot data length is zero, larger than the image (the file plus the bytes before a bare container's IVT), or too short to cover the IVT and boot data. |
| `self` | The self pointer minus the IVT offset differs from the boot data start. The two fields disagree and the tool cannot say which is wrong. |
| `dcd` | The declaration and the dcd pointer disagree; or the header tag is not `0xD2`; or the length is under 4, over 1,768 or runs beyond the file. |
| `csf` | The declaration and the csf pointer disagree; or the pointer is outside the file; or the region has no CSF header (tag `0xD4`), for example a reserved empty region; or its length runs beyond the file. |
| `regions` | The IVT, boot data, DCD and CSF regions overlap. |

`fcb` (NOR only, the tag `FCFB` at offset 0; the FCB region also takes part in the overlap check), `entry`, `entry_range`, `reserved`, `plugin`, `image_length` and `csf_range` (a CSF that starts beyond the boot data length warns, because the ROM may never load it) report as `ok`, `info` or `warn` and never decide the verdict. The last line is `Result: structure consistent` or `Result: structure inconsistent`; the exit status is 0, 1, and 2 for a usage error or an unreadable file.

The checker does not verify a signature, a certificate, an SRK table or a key, does not parse DCD or CSF commands, reads no key material and cannot say what the ROM or HAB would decide. It reads SPSDK 3.13.0 output from synthetic input in `tests/build/test_hab_signing.py`, which the `hab-signing` CI job runs. It complements [`inspect_boot_image.py`](boot-image-inspection.md), which reads MCUboot's format, and shares no code with it. The `boot-composition-emmc` CI check also runs it on the unsigned, Zephyr-built eMMC first-stage image (structure only), and the offline signing step runs it on every image it signs. A run on a signed image of a real Zephyr build or a vendor reference image has not been made; until then a pass is a result about the checker as much as about the image.

## Open points

- The layouts the checker assumes (header words, big-endian lengths, the pointer-to-offset arithmetic, the `FCFB` tag and the boot data start being the address of file offset 0) are Inference. They agree with SPSDK 3.13.0 output from synthetic input (local run); they have not been checked against a vendor reference image or the ROM.
- Where the IVT sits inside a file that the serial downloader receives (`0x0` in the SPSDK device data, B-15; `0x400` in a BD file the SDK guide shows, B-18 as summarised). Not verified; the checker has no medium for it yet.
- The CSF placement for an SD or eMMC image (#298 X7), the HAB event content for a blank SRK hash (X4), the SRK revoke bits (B-62) and the RT1060 HAB API table layout (B-65) need sources the repository has not read and that may not be public. Material under a non-disclosure agreement stays out of the repository: say "Not verified" in any record instead of guessing.
- The licences of SPSDK's binary dependencies, of the flashloader and of CST are Not verified.
