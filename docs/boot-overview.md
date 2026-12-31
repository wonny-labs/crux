# Boot overview: secure boot and update in Crux

> **Reader and purpose:** a developer or engineer who needs to know what Crux gives for secure boot and update today, and what is proven. This page decides nothing; the decisions are in the pages it links.
> **Conclusion:** Crux composes the open-source bootloader MCUboot. It does not provide a bootloader of its own. Today Crux holds a build-verified MCUboot reference composition, with signing and update structure around it. It is not a proven secure bootloader platform until board evidence on the RT1060-EVK Rev B exists, and none exists yet.

## Position

A product built on Crux should start only an image whose signature a bootloader has checked, should be able to take a new signed image, and should come back from a failed update. Crux builds MCUboot together with the application, signs the application and checks the result, all in continuous integration (CI). It also holds the software for update and for signing the first-stage image for the boot ROM's High Assurance Boot (HAB) check, tested on Host, on `native_sim` and on synthetic images. No step of this has been tried on hardware. So Crux can show that its recipe builds, signs and passes its checks. It cannot yet show that a board starts only correctly signed images, refuses others or recovers from a failed update. This is the project's reading of the evidence below, not a test result.

## Terms and scope

- **Secure boot** here means a bootloader that checks the signature of the application image before it runs it.
- **Update** means replacing the application image in the field with a new signed one and being able to revert it if it is not confirmed.
- **Recovery** means a way back when the bootloader or the image is damaged.
- **HAB** is the i.MX RT boot ROM's check of the first-stage image, here MCUboot ([glossary](glossary.md)).

The first board is the NXP RT1060-EVK Rev B (EVKB) with 8 MiB of QSPI (Quad Serial Peripheral Interface) NOR flash, which the i.MX RT FlexSPI (flexible serial peripheral interface) controller reads and writes. The RT1170-EVK has no boot composition: its build-only evidence is set aside, and its design note (#445) and starting files (#460, Draft) are not merged. eMMC (embedded MultiMediaCard) as the image medium is an investigation and a build-only path, not a feature.

## Keys

Keys are the product's business. This repository holds no signing key. CI builds sign with MCUboot's published public test key, only to prove that the build works. Images signed with it must never be programmed to a board. The repository's checks generate only throwaway keys, at run time, in temporary directories outside the repository that they delete. Two routes make the HAB key sets: the `keys` command of the HAB signing tool, `zephyr/boot/hab_sign_image.py` ([step 2 of the HAB signing how-to](boot-hab-signing.md#2-create-a-throwaway-key-set)), and `nxpcrypto pki-tree hab` of SPSDK (NXP's Secure Provisioning SDK) in the `hab-signing` test. A tester who runs the board test procedure makes a private development key for the hardware images, outside every repository ([procedure, section 2](secure-boot-board-test-procedure.md#2-safety-and-approvals)).

## Boot profiles

`scripts/check-boot-profile.py` judges the settings and keys of a finished build ([how to run it](../tests/suites.md#boot-profile-check)). Choose the profile by the purpose of the build:

| Profile | For | Serial recovery in MCUboot | Security counter checked by | Fault-injection hardening |
| --- | --- | --- | --- | --- |
| `bench` | Development on the bench | Refused | Update agent | Not judged |
| `with-serial-recovery` | Development with recovery; also qualification once the zcbor pin moves | Required, safe settings only | Update agent; MCUboot may | Not judged |
| `qualification` | Tests before a release | Refused | Update agent | Medium required |
| `shipping` | Shipped units | Refused | Update agent | Not judged yet |
| `shipping-with-serial-recovery` | **Refused for now.** Later: shipped units with recovery, an exception | Required, safe settings only | Update agent and MCUboot | Not judged yet |

**No shipped build with serial recovery can pass now.** The check refuses `shipping-with-serial-recovery` as "not yet defined" (exit status 2), although its rules are written and tested. The reason is the zcbor revision that `west.yml` pins: it has no nesting limit, so a command sent without a login can overflow MCUboot's stack ([GHSA-jchr-4hhc-j9gj](boot-emmc-backend-prototype.md#erase-in-a-serial-recovery-session)). Once `west.yml` pins a zcbor with a nesting limit, a reviewed change sets the profile's `status` to `defined`. Until then, ship without serial recovery and use `shipping`. A pass with `with-serial-recovery` does not clear a build to ship.

Every profile refuses a Zephyr shell, a missing signature check, MCUboot's published test keys and the development keys that you list. `qualification` and both shipping profiles also need two different trusted keys.

`bench`, `qualification` and `shipping` refuse MCUboot's own counter check, so a build with it cannot pass `shipping`.

Both shipping profiles also refuse these in the application:

- a development image, and the update agent's service and manufacturing functions;
- MCUmgr image management and USB DFU, which write an image without the update agent's checks;
- a configuration file without `CONFIG_CRUX_MODULE=y`, which a resolved `.config` of a Crux application has.

Limits of a shipping profile:

- **A pass is no approval to ship.** The check reads files. It shows no behaviour on a board.
- **Give the resolved `.config`.** A source file such as `prj.conf` that sets `CONFIG_CRUX_MODULE=y` itself is not recognised, and options from snippets or overlays are then not seen.
- **Hardening is open.** Medium becomes required in both shipping profiles once the start time with it is measured. Until then, a build with hardening off passes.
- **Recovery will need more than the profile.** Once the profile is defined, also run `scripts/check-secure-boot-settings.py --allow-serial-recovery`. It checks the time limit of a session and the two options that let the flash-disk driver erase in a session only. When its rules pass, it still prints "not cleared for shipping" for a build with recovery; that is expected. MCUboot must be 2.5.2 or later, zcbor must have a nesting limit, and a written risk assessment must accept a port without a login. No script checks these three.
- **MCUboot's counter check needs the same store in both images.** The place and size of the partition, the native unit and the erase page must be equal ([contract](update-agent-contract.md#mcuboots-own-check)). No check compares them. If they differ, MCUboot can use a lower minimum or none.
- **An erased counter store is accepted unless the product provisions it.** The profiles do not require `CONFIG_CRUX_UPDATE_AGENT_COUNTER_PROVISIONED`. With it off, the counter of the running image, if that image verifies, replaces a minimum that is lost ([contract](update-agent-contract.md#security-counter-check-g8)).
- **Code that a product adds to MCUboot is not judged.** With `CONFIG_BOOT_IMAGE_ACCESS_HOOKS` or `CONFIG_BOOT_GO_HOOKS`, such code can replace MCUboot's check of an image. Review it.
- **Other update clients are not judged.** A shipping profile does not refuse Zephyr's hawkBit or UpdateHub clients, which can write an image too.
- **Test-only options are not judged.** Examples are the test entropy and plain HTTP. The product template [lists them](../templates/product/README.md#make-a-product-build).
- **Keys of the application are not checked.** The scan reads MCUboot's keys, not those that the application gives to the update agent. MCUboot still refuses an image signed with a key that it does not hold.

## Status of each part

| Part | What exists | Evidence | Details |
| --- | --- | --- | --- |
| MCUboot composition for the EVKB | MCUboot as the optional west group `crux-boot`, off by default. The four board files in `zephyr/boot/boards/mimxrt1060_evk_mimxrt1062_qspi_B/`. A CI check that builds MCUboot and the boot fixture application (`tests/boot_fixture/zephyr`) with sysbuild in RAM load with revert mode, signs the application with the published public test key and checks the signature with `imgtool verify`. It also checks that the signing tool refuses a key of another type and an image changed after signing | **Verified by build** | [Boot composition](boot-composition.md), [evidence record](evidence/boot-composition/wp1a-evidence.md) |
| Image checks | The [boot image inspector](boot-image-inspection.md) with its `fit` decision for oversized or misaligned images, and a check of the CI-built images against it that the composition script calls. The FlexSPI closure check of the MCUboot write path runs in report mode on the MCUboot built with the published public test key. The boot profile check judges a build against one of five [named profiles](#boot-profiles), of which it refuses one for now; no CI job runs it | Inspector: **Verified by command** on synthetic images, and by build in CI. That `imgtool` and MCUboot reject an oversized or misaligned image: **Not verified** | [Boot image inspection](boot-image-inspection.md), [closure scope](plans/mcuboot-flexspi-write-path-closure.md), [boot profile check](../tests/suites.md#boot-profile-check) |
| Reproducible builds | A comparison of two builds, prepared | **Not verified**: not run on two real builds | [Boot reproducibility](boot-reproducibility.md) |
| Signed product build | The product template builds MCUboot and the application with sysbuild for the EVKB and signs the application. CI runs it in the nightly board build of the template, with MCUboot's published public test key, and checks the signature | **Verified by build**, published public test key only. A build with a product key: **Not verified** | [Signed release with sysbuild and MCUboot](product-release.md#signed-release-with-sysbuild-and-mcuboot) |
| HAB signing of MCUboot | An offline tool that HAB-signs the NOR or eMMC MCUboot image with a throwaway key set, checks the result's structure, sizes and bytes, and writes it only after the independent HAB signature check of the next row passes | **Verified by command** on synthetic images in the layouts of the repository's builds and, in the `boot-composition-emmc` CI check, on the eMMC MCUboot image that it builds. No NOR build was signed | [HAB signing how-to](boot-hab-signing.md), steps 1 to 4 |
| Independent HAB signature check | `zephyr/boot/hab_verify_image.py` verifies the signature chain of a HAB-signed image against the expected Super Root Key (SRK) hash, without the signing tool | **Verified by command** on synthetic images: it passes correctly signed images and refuses wrong keys and changed bytes. No release step runs it yet. A pass does not show that the boot ROM accepts the image | [Step 5 of the how-to](boot-hab-signing.md#5-verify-the-signature-independently) |
| Image-state contract | Experimental public header `crux/image_state.h` (`components/image_state`, build option `CRUX_BUILD_IMAGE_STATE`), a Host test double and a Zephyr provider over MCUboot's bootutil library | **Verified by command**: Host tests, and the update agent's `native_sim` suite with a model in place of the bootloader. Not run with a real bootloader | [Image state contract](image-state-contract.md) |
| Update agent | Experimental portable core with Host tests, and Zephyr providers with a `native_sim` suite. Its update commands run in a [framework image](framework/capabilities.md#update-commands) on `native_sim`, and a check builds that image for the RT1060-EVKB; no board run exists | **Verified by command**, Host and `native_sim` only | [Update agent contract](update-agent-contract.md) |
| Anti-rollback counter | An optional security counter check in the update agent: it refuses an image whose counter is lower than a stored minimum, before staging. Off by default. An Experimental, opt-in flash-area counter store exists; it is not tamper-resistant and on a board only a build-only test image has its partition. Rollback protection is not enabled in the bootloader composition; an Experimental option for it, [MCUboot's own check](update-agent-contract.md#mcuboots-own-check), is off by default | **Verified by command**: Host tests and `native_sim` configurations with a RAM fake of the store and with the flash-area store | [Security counter check](update-agent-contract.md#security-counter-check-g8) |
| eMMC boot path | Composition files for the EVKB and the `boot-composition-emmc` CI check, build only. MCUboot trailer replays on the eMMC simulator. A driver for the flash application programming interface (API) over the MultiMediaCard (MMC) disk, as a prototype (#435, `CONFIG_CRUX_FLASH_DISK`), off by default; its adoption is an open owner decision in the [plan](plans/secure-boot-development-plan.md) | **Verified by build** and **by command** on the simulator. MCUboot has not run on the driver, and nothing has run on eMMC hardware | [eMMC boot path](boot-emmc-boot-path.md) |

Not started or not merged:

- A recovery path. A design note on recovery options is a Draft (#459, not merged). The ROM serial downloader check ([#309](https://github.com/wonny-labs/crux/issues/309)) is planned and needs hardware.
- The boot-result record of the update path.
- HAB in open configuration on a board, and the closed configuration and production work (fuses, key custody, lockdown). These need owner decisions first.
- Any run of the image-state provider against a real bootloader.

An earlier Draft prototype of the image state (#462) is still open and is not the merged code.

MCUboot's cryptographic backend is decided: the owner chose to keep MCUboot's bundled tinycrypt for ECDSA (Elliptic Curve Digital Signature Algorithm) P-256 signature verification ([plan, section 6](plans/secure-boot-development-plan.md#6-decisions-the-owner-needs-to-make); [size comparison](plans/mcuboot-crypto-backend-comparison.md)). Still open is the dependency review of the vendored tinycrypt copy under the cryptographic dependency policy, [ADR-0006](decisions/0006-cryptographic-dependency-policy.md) (architecture decision record).

## Phases of the plan

The [secure boot development plan](plans/secure-boot-development-plan.md) has six phases. Two work items carry them: boot platform foundation and verified boot ([#296](https://github.com/wonny-labs/crux/issues/296)) and secure firmware update and recovery ([#297](https://github.com/wonny-labs/crux/issues/297)). eMMC work cross-references transactional storage on eMMC.

| Phase | What | Where it stands |
| --- | --- | --- |
| 0 | Investigations of boot and update, eMMC, and bootloader update | Done, as desk results and build-only trial builds. The three investigation records and the plan are records: they adopt only the owner decisions they list |
| 1 | Boot platform on the EVKB: composition, board files, build check, then board evidence | Build parts exist. Board evidence is not started |
| 2 | Update path: image-state contract, update agent, version policy, boot-result record | Contract and agent are Experimental, Host and `native_sim` only. The boot-result record is not started |
| 3 | eMMC media path | Build only and simulator results |
| 4 | HAB in open configuration | Not started as a phase. The offline signing step and the independent check exist as software. Proposed next steps: [HAB open-configuration plan](plans/hab-open-configuration-plan.md) (Proposed) |
| 5 | Closed configuration and production | Not started. Needs owner decisions first |

## What is verified and what is not

Verified by build or by command, in CI or in local runs: the builds of the composition, the template and the eMMC path; Host tests; `native_sim` runs of the update agent and the image-state provider; replays on the eMMC simulator; structure and signature checks on synthetic images. The [verification ladder](secure-boot-verification-ladder.md) says what each of these levels can and cannot prove.

No board evidence exists. No MCUboot boot, refusal, confirm, revert, update or power-cut case has happened on any board, and no HAB-signed image has been through the boot ROM. The [board test procedure](secure-boot-board-test-procedure.md) and the [bench session kit](secure-boot-bench-session.md) are prepared and have not been used. Steps in which the bootloader writes NOR also wait for the owner's gate on the FlexSPI write path ([#165](https://github.com/wonny-labs/crux/issues/165)), which is not met today ([procedure, section 2](secure-boot-board-test-procedure.md#2-safety-and-approvals)).

## Mechanisms and their labels

| Mechanism | Label | Source read |
| --- | --- | --- |
| MCUboot built together with the application by Zephyr's sysbuild | Standard (Zephyr's documented way to build MCUboot) | Zephyr documentation, "Sysbuild (System build)", read 9 December 2026: enable MCUboot with `SB_CONFIG_BOOTLOADER_MCUBOOT` and build with `--sysbuild` |
| RAM load with revert | Documented but optional (one of several MCUboot upgrade modes) | MCUboot design document, "RAM loading", read 9 December 2026 |
| HAB signing with SPSDK, and the independent check | As labelled per mechanism on the HAB status page | [Offline signing step](boot-hab-status.md#offline-signing-step), [Independent signature check](boot-hab-status.md#independent-signature-check) |
| No shell in a shipped image | Documented but optional | Zephyr `41d10b59`, `subsys/shell/hardening.yaml`: the `strict` profile of the hardening tool sets `CONFIG_SHELL` to n |
| No published test key in a shipped bootloader | Documented but optional | MCUboot `d7a6b3d9`, `docs/readme-zephyr.md`: the example keys "should never be used for production" |
| No development key in a shipped bootloader | Documented but optional | The same file, "Custody model": a production bootloader embeds only the production public key |
| No serial recovery in a shipped unit | Documented but optional | MCUboot `d7a6b3d9`, `boot/zephyr/Kconfig.serial_recovery`: `MCUBOOT_SERIAL` is off by default. MCUboot names no rule for shipped units |
| MCUboot's counter check with serial recovery | Documented but optional for the check, project-specific for its store | [Update agent contract, design choices](update-agent-contract.md#design-choices-and-their-sources) |
| Medium fault-injection hardening | Documented but optional | MCUboot `d7a6b3d9`, `boot/zephyr/Kconfig`: `BOOT_FIH_PROFILE_MEDIUM`; the default is off |
| No MCUmgr image management or USB DFU in a shipped application | Project-specific workaround | Both are Zephyr features. They are refused because the update agent's checks do not cover them |
| No serial recovery in a shipped build until the zcbor pin moves | Project-specific workaround | MCUboot 2.5.2 limits the nesting only in its own copy of zcbor, which a Zephyr build does not use ([source](boot-emmc-backend-prototype.md#erase-in-a-serial-recovery-session)). The profile is refused because the check cannot see the zcbor revision |
| Named boot profiles and their check | Project-specific workaround | Zephyr's hardening tool (`doc/security/hardening-tool.rst` at `41d10b59`) has no rule for an MCUboot option and reads no keys |
| Stored minimum for the security counter | Standard (RFC 9124, section 3.2), as the contract records | [Update agent contract, design choices](update-agent-contract.md#design-choices-and-their-sources) |

## Which page answers which question

| Question | Page |
| --- | --- |
| I review secure boot and update for a product: what exists, what is verified, what is open? | [Secure boot and update review](secure-boot-and-update-review.md) |
| Which level of testing can prove which property? | [Secure boot verification ladder](secure-boot-verification-ladder.md) |
| I run the bench tests on a board: how, with which expected results? | [Secure boot board test procedure](secure-boot-board-test-procedure.md) and the [bench session kit](secure-boot-bench-session.md) (not yet used). Read the procedure before any bench work |
| I build and sign my product's image with my own key: which steps, and how do I check each? | [Secure boot and update in a product](boot-in-a-product.md) |
| How do I make a signed product release with sysbuild and MCUboot? | [Releasing a product](product-release.md#signed-release-with-sysbuild-and-mcuboot) |
| How do I build an image with MCUboot for the EVKB, and what does CI check? | [Boot composition](boot-composition.md) |
| I take the composition to another i.MX RT1062 board (QSPI NOR or eMMC): what carries over, and what do I check or supply? | [Boot composition on an RT1062 product board](boot-porting-rt1062.md) |
| Do two builds of the composition reproduce, and how would that be checked? | [Boot composition reproducibility](boot-reproducibility.md) (prepared, not run) |
| How do I HAB-sign MCUboot offline and verify the signature? | [HAB signing of MCUboot offline](boot-hab-signing.md) |
| What HAB work exists, and what does each next step need? | [HAB status](boot-hab-status.md) |
| Why RAM load with revert, which update modes exist, what did the trial builds show? | [Boot and update investigation](boot-update-investigation.md) |
| Can the bootloader itself be updated or recovered in the field? | [Updating or recovering a deployed bootloader](boot-bootloader-update-investigation.md) |
| What would booting and updating from eMMC need, and what does CI build for it? | [eMMC boot and update feasibility](boot-emmc-investigation.md), the [eMMC boot path](boot-emmc-boot-path.md) for the first-stage image build, with the eMMC storage design in [emmc-reliance-design.md](plans/emmc-reliance-design.md) |
| What does the image-state contract offer, and what is tested? | [Image state contract](image-state-contract.md) (Experimental, Host and `native_sim` evidence only) |
| What does the update agent do, and what is tested? | [Update agent contract](update-agent-contract.md) (Experimental, Host and `native_sim` evidence only) |
| What blocks bootloader NOR writes on a board? | [MCUboot FlexSPI write-path closure](plans/mcuboot-flexspi-write-path-closure.md) |
| What is planned, in which order, and what must the owner decide? | [Secure boot development plan](plans/secure-boot-development-plan.md) |
| How does a product add MCUboot to its manifest? | [Product composition guide](product-composition.md) |
| What may Crux depend on for cryptography? | [ADR-0006](decisions/0006-cryptographic-dependency-policy.md) |

## Rules for this work

- The documents label evidence: **Verified by build**, **Verified by command**, **Verified on pinned source**, **Verified by public vendor document**, **Verified in repository**, **Inference**, **Not verified**. A build proves that something configures, builds and signs. It never proves that a board boots.
- Hardware work (programming, reset, fuses) needs explicit approval for that task. None is part of the merged work.
- Documents under a non-disclosure agreement never enter this repository (see the plan, section 10). Statements about the boot ROM, HAB and fuses come from public sources and carry their label. Many are Inference or Not verified.
- Public interface or architecture choices (the image-state contract, the bootloader update policy, the crypto backend) go through the owner as decisions, not through a pull request alone.
