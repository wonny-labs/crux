# Secure boot verification ladder: what each level can prove

> **Status:** Orientation and review page. It decides nothing and approves no hardware operation, key, fuse operation, purchase or merge. The decisions are in the pages it points to.
> **Verified:** Only what the cited pages record: build and host results of the boot work (by build and by command), and what the repository's records say about the simulators. This page runs no build, no test and no hardware, and uses no document under a non-disclosure agreement.
> **Not verified:** Every boot, refusal, confirm, revert, update, power-cut, recovery, HAB and eMMC claim on a board. **No boot experiment has run on any board** (see the [boot overview](boot-overview.md)), so every board row below is Not verified.
> **Read this first / then:** the [boot overview](boot-overview.md) and the [secure boot and update review](secure-boot-and-update-review.md), then this page. A product team that brings up its own board keeps its board-specific checklist with its own documentation.

Labels are those of the boot records: **Verified by build**, **Verified by command** (a host test, a `native_sim` run, a model run or a tool run), **Verified on pinned source**, **Verified by public vendor document**, **Verified in repository**, **Inference**, **Not verified**. A build proves that something configures, builds and signs. It never proves that a board boots. A statement without a label points to a page that carries the label.

## 1. Why this page exists

Secure boot and update for an i.MX RT1060 product cannot be verified in one place. Some properties can be shown on a laptop, some only on an evaluation board, and some only on the product's own board with its own eMMC. The project will build the base code, the tests, the infrastructure and the documentation here and in the reference product repository, and a product team will do the final eMMC verification on real product boards. This page says, for each capability, **the lowest level at which it can be proven, how far it has got, who runs the next step, and what a pass at that level still leaves unproven**. It is a map for planning and for reading evidence, so that an EVKB result is not read as an eMMC result and a build is not read as a boot.

Two scales are used and must both be declared with a result:

- The **verification level** (L0 to L5, section 2) says where a claim was tested.
- The **trust level** (T0 to T3, [plan, section 3](plans/secure-boot-development-plan.md)) says which security property holds. A result at a high level can still be T0.

## 2. The levels

| Level | Name | What runs | Who runs it | Approval needed |
| --- | --- | --- | --- | --- |
| L0 | Host | Host builds and tests, CI builds that sign and verify but boot nothing, offline checkers on files, Python models. Includes the build-only check of the [boot composition](boot-composition.md). | Automation (CI and local runs) | The task's approval |
| L1 | `native_sim` | Zephyr code compiled as a host process, including the eMMC simulator and the replays built on it. MCUboot's bootutil library runs there in the [update agent suite](update-agent-contract.md#what-is-verified-and-by-what), with a hand model in place of the bootloader. A run of MCUboot's loader on `native_sim` is not built. | Automation | The task's approval |
| L2 | Simulator | A model of a medium or a device behaviour (cache orderings, torn writes, power cuts) driven from Host or `native_sim`. A result is a result about the model. A replay on the eMMC simulator is counted at L2 for what it says about the model, and at L1 only for the Zephyr code that runs in it. | Automation | The task's approval |
| L3 | EVKB with NOR | The RT1060-EVK Rev B (EVKB) with its 8 MiB QSPI NOR, in open configuration, through a probe and the serial console. | The board owner, task by task | Explicit approval for the current task, a recovery path first, and, before any bootloader NOR write, the owner's gate on the FlexSPI write-path finding ([issue #165](https://github.com/wonny-labs/crux/issues/165)) met for the exact MCUboot image to be programmed ([board test procedure](secure-boot-board-test-procedure.md), section 2). The gate is not met today |
| L4 | EVKB with eMMC on a microSD adapter | The EVKB with an eMMC presented to its microSD socket by an adapter, for software-only tests of the stack and the user area. **Not available:** no adapter is chosen, and that any adapter works with the RT1060 is not shown ([validation target](plans/emmc-validation-target.md)). | The board owner, once an adapter is chosen, bought and approved | Task approval, plus a separate approval for any power-cut fixture or fuse or pin setting |
| L5 | Product-class board with eMMC | A product board with an eMMC on a controller the boot ROM can select, with the product's wiring, supply and reset. Board support stays outside this repository. | The product team | The board owner's and product's approvals; any fuse or one-time-programmable write needs its own |

What exists at each level (Verified in repository):

| Level | Reached |
| --- | --- |
| L0 | Yes: the composition builds, signs and verifies with the public test key in CI (**Verified by build**). Offline checkers exist: the [image inspector](boot-image-inspection.md), the [HAB structure checker](boot-hab-status.md), the [reproducibility comparison](boot-reproducibility.md), the boot configuration check and the [boot profile check](../tests/suites.md#boot-profile-check), which judges a build against a [named profile](boot-overview.md#boot-profiles) (`shipping-with-serial-recovery` is refused for now). The image inspector and the boot configuration check also run in CI on the built NOR composition (images and `.config` files). The HAB structure checker also runs in CI on the unsigned, Zephyr-built eMMC first-stage image (structure only, build only). CI then signs that image with throwaway keys, and the structure checker and the [signature check](boot-hab-signing.md#5-verify-the-signature-independently) read the result. No checker has read a signed NOR build or a board image. |
| L1 | Partly: the eMMC simulator and the FatFs and Reliance Edge power-cut replays run on `native_sim` (**Verified by command**). MCUboot's bootutil library has run on `native_sim` in the update agent suite, with a hand model in place of the bootloader (**Verified by command**). MCUboot's loader has not. |
| L2 | Yes, for MCUboot's trailer sequences on modelled cache behaviours: all 566,692 cases kept the safety properties when slots sit on native-unit boundaries (**Verified by command, models only**; [replay record](evidence/boot-emmc/trailer-replay/README.md)). |
| L3 | **No boot result.** Earlier physical work on the EVKB ran other images, not MCUboot ([baseline](baseline.md)). A first bench session is prepared in the [board test procedure](secure-boot-board-test-procedure.md) and the [bench session kit](secure-boot-bench-session.md) and has not been run. |
| L4 | No. No adapter, no target, no result. |
| L5 | No. No product-class board is available to this repository. |

## 3. The three tiers of the structure

The work is split over three tiers: Crux, its optional framework, and product repositories. A result belongs to the tier that owns the thing tested.

| Tier | Owns | Tests and evidence it can produce | Label of this description |
| --- | --- | --- | --- |
| **Crux** (this repository, public) | Platform mechanisms: the boot composition recipe and the EVKB board files, the reference eMMC boot composition (build only), the porting guide, the image checkers, the device-control tool, the eMMC simulator, replays and a driver prototype (off by default), the Experimental image-state contract with its Host test double and Zephyr provider, and the update agent with its Zephyr providers. | Levels L0 to L2 in full, and L3 for the EVKB bench cases when the board owner runs them. Never a product-board result. | **Verified in repository** for the ownership ([architecture overview](architecture.md), [boot overview](boot-overview.md), [porting guide](boot-porting-rt1062.md)); the image-state code, the update agent and the driver prototype are on `main`; the driver is off by default, and the tests use a model in place of the bootloader |
| **Crux framework** (optional layer in `framework/` of this repository) | An integration consumer of Crux on the EVKB. It is the intended second consumer of the image-state contract, which the contract needs before it can leave Experimental (the [contract proposal](plans/image-state-contract-proposal.md) also needs the update agent and target evidence). Its image trial (`framework/src/image_trial.c`) reads and confirms the image state through a port (`framework/src/image_state_port.h`) that `framework/src/update_trial.c` implements over the update agent. It holds the reboot policy (`framework/src/reboot_policy.c`). It is the intended home of the update transports. So far it has the Experimental [update commands](framework/capabilities.md#update-commands), which install an image from its file area. SFTP can fill that area, but no build or run covers the commands together with SFTP. The update transport of a product is open ([specification](framework/design/framework-spec.md#61-update-d7), D17). | Integration results on the EVKB: a transport receiving an image, an authorised request, a reboot decision. Software evidence on L0 to L1 and board evidence on L3 only. | That it is an optional layer of this repository: **Verified in repository** ([ADR-0032](decisions/0032-one-repository-for-crux-and-its-framework.md)). The image trial, its port and the reboot policy: **Verified in repository** (the files named). That it is the second consumer and the intended home of the update transports: **Inference**, not recorded in a decision of this repository. Crux's [Reboot service](reboot-service.md) is the mechanism, and [ADR-0004](decisions/0004-product-composition-of-management-services.md) puts composition choices with the product. |
| **Product repositories** (private, outside this repository) | Board support and board files, the product's eMMC first-stage image (Crux builds a reference one for the EVKB, build only), eMMC provisioning, the HAB keys, the signing hosts and the fuse plan, the manufacturing flow. | The L5 results: ROM boot from the eMMC, closed configuration, product wiring, power cuts on the product's supply. | **Verified in repository** for the boundary (plan, section 10: product board support, product names and part numbers stay out of this public repository; [boot overview](boot-overview.md#keys): keys are the product's business) |

Crux gives a product team the tools and the checks. It does not hold the product's board, keys or eMMC data, and it cannot report their results.

## 4. The ladder, capability by capability

Summary first. "Next" is who runs the next step: **automation** (CI and local runs), the **board owner** (the person who owns the board under test and approves each hardware step on it), or the **product team**. The highest label is the best result so far at any level.

| # | Capability | Lowest level that can prove it | Best label so far | Next step by |
| --- | --- | --- | --- | --- |
| C1 | Signature verification | L0 for the signing tool; L3 for MCUboot on a target (L1 once a real-MCUboot run exists) | Verified by build (signing tool only) | Board owner |
| C2 | Boot refusal of bad images | L3 (the tool-level refusals are L0) | Verified by build (tool); the boot refusal is Not verified | Board owner |
| C3 | Anti-rollback and version policy | L0 for the rule; L3 for bootloader selection | Verified by command (Host and `native_sim`, model in place of the bootloader); bootloader selection Not verified | Automation, then the board owner |
| C4 | Test request, confirm and revert | L0 for the logic; L1 for real bootutil; L3 for real flash | Verified by command (models only) | Automation, then the board owner |
| C5 | Power-cut safety | L2 for ordering; L3 for real NOR; L4 or L5 for eMMC | Verified by command (models only) | Automation, then the board owner |
| C6 | Recovery path | L3 | Not verified | Board owner; product team for the product |
| C7 | HAB, open configuration | L0 for structure; L3 for ROM behaviour on NOR; L5 for the eMMC layout | Verified by command (signing, structure checker and signature check, on synthetic images and on the eMMC first-stage image that CI builds) | Automation for the offline checks; approval for the board |
| C8 | HAB, closed configuration | L5, on a board that may be locked | Not verified (not started) | Product team |
| C9a | eMMC software: slots, flush, flash API | L2 for the stack logic; L4 for a real device | Verified by command (models only) | Automation; board owner for L4 |
| C9b | eMMC boot from the boot partition, provisioning | L5 | Not verified on any board (first-stage image build only) | Product team |
| C10 | Update transport | L0 or L1 for request handling; L3 for a flash write while running; L5 for the product network | Request handling: Verified by command (Host and `native_sim`, model in place of the bootloader). Update commands: Host and `native_sim`; with a file uploaded over SFTP: Not verified. Flash write while running and board: Not verified (not started) | Automation and the reference product repository, then the board owner |

### C1. Signature verification

| Item | Content |
| --- | --- |
| Lowest level | Two questions. Does the signing tool accept what the build signs? **L0.** Does MCUboot check the signature and key hash of the image it boots? **L3.** A run of MCUboot's loader on `native_sim` (L1) is not built, and would test the logic, not the ROM, the memory map or the timing. Today's `native_sim` run uses bootutil with a hand model that validates no image. |
| Current state | The signing tool: **Verified by build.** The CI check signs the application with MCUboot's public test key and `imgtool verify` passes. MCUboot's check on every boot in RAM load: **Verified on pinned source**; **Not verified** by any run. |
| Evidence | [Boot composition](boot-composition.md), [`scripts/test-boot-composition.sh`](../scripts/test-boot-composition.sh), [review, section 9](secure-boot-and-update-review.md). |
| Next step | The board owner runs T1 of the [board test procedure](secure-boot-board-test-procedure.md) with a private development key, after the approvals of its section 2. An L1 run of MCUboot's loader needs an approved work package. |
| Stays unproven at L0 | That MCUboot accepts the signature, that the ROM starts MCUboot, the verification time on the target and the cost of MCUboot's crypto backend (the bundled tinycrypt is kept; boot time was not measured). The public test key must never reach a board, so this CI pass says nothing about a key a product would use. |
| Stays unproven at L3 | Production key custody and rotation ([plan](plans/secure-boot-development-plan.md)), and anything on eMMC. |

### C2. Boot refusal of bad images

| Item | Content |
| --- | --- |
| Lowest level | **L3** for MCUboot refusing an unsigned image, an image signed with another key and an image changed after signing (cases T2 to T4). The refusals of the signing tool and the check that an image fits its slot are L0. In open configuration the ROM refuses nothing, so a ROM refusal can only be shown on a board that may be closed (C8). |
| Current state | The signing tool refuses a key of another type and a changed byte: **Verified by build.** The inspector's `fit` decision on synthetic images: **Verified by command** (a model decision). The check of the CI-built images against the inspector and `imgtool` is wired into the composition check and passed on the real images of that check in CI at Zephyr v4.5.0: **Verified by build**, in CI only, no board ([boot image inspection](boot-image-inspection.md)). MCUboot's refusal on a board: **Not verified**. |
| Evidence | [Boot image inspection](boot-image-inspection.md), [boot composition](boot-composition.md), [board test procedure](secure-boot-board-test-procedure.md), cases T2 to T4. |
| Next step | Automation keeps the image check running in CI, because a later run can differ. The board owner runs T2 to T4 after T1. |
| Stays unproven at L0 | That MCUboot, not the tool, refuses the image, and that the ROM or the bootloader cannot be replaced by someone with flash or debug access (T0 has no hardware root of trust). |

### C3. Anti-rollback and version policy

| Item | Content |
| --- | --- |
| Lowest level | **L0** for the application-side rule (strictly newer on major, minor and revision, before any NOR write). **L3** for what the bootloader selects (the highest version, the slot number on equal versions). |
| Current state | The rule is decided as a design and adopted as Experimental in the [image-state contract proposal](plans/image-state-contract-proposal.md). The first code (the version compare and outcome functions among others, with a Host test double and a Zephyr provider over bootutil) is on `main`. It is tested on Host and on `native_sim` in CI, with a model in place of the bootloader; see the [image state contract](image-state-contract.md). It has no real-bootloader or board result. RAM load has no bootloader rejection of an older image (**Verified on pinned source**), so the application's check is the only one. The check that the build does not compare build numbers is in [`scripts/check-boot-config.py`](../scripts/check-boot-config.py), called by the composition check. |
| Evidence | [Image-state contract proposal](plans/image-state-contract-proposal.md), [update agent proposal](plans/update-agent-design-proposal.md), [review, section 8](secure-boot-and-update-review.md). |
| Next step | Automation, for a board build that runs the `blinfo_lookup()` reader (compiled by a CI check, not run), each change with its own review. The board owner for selection cases on the EVKB. |
| Stays unproven at L0 | That the bootloader picks the slot the rule expects, and any resistance to an attacker who can write flash: at T0 and T1 an older signed image can be written in place of a newer one (**Inference**). |

### C4. Test request, confirm and revert

| Item | Content |
| --- | --- |
| Lowest level | **L0** for the state logic and the attempt record, against a Host double. **L1** for the real bootutil code on a flash simulator (done, with a hand model in place of the loader; the loader on `native_sim` is not built). **L3** for real NOR, the trailer writes and the whole-slot erase at revert. |
| Current state | The selection, confirm and revert rules: **Verified on pinned source.** MCUboot's trailer sequences on the eMMC simulator's models: **Verified by command, models only** (see L2 above). The contract is Experimental, its code is on `main` and runs on Host and on `native_sim` with a model in place of the bootloader, and the update agent has Zephyr providers with the same limit. Nothing ran on a board or in a real bootloader. Which file a bench revert test uses is open (cases T5a and T5c), and how MCUboot treats the padded confirmed image that the pinned Zephyr v4.5.0 also writes is **Not verified**. |
| Evidence | [Review, sections 4 and 5](secure-boot-and-update-review.md), [trailer replay](evidence/boot-emmc/trailer-replay/README.md), [update agent proposal](plans/update-agent-design-proposal.md). |
| Next step | Automation for L0 and L1 once work packages are approved. The board owner for T1 and T5; the update cases T7 need the update agent on a board. |
| Stays unproven at L0 and L1 | The stock test request being a silent no-op when the application runs from slot 1, the whole-slot erase time, the survival of the retained boot information across the jump to SDRAM, and every eMMC property (alignment, flush) that a NOR run does not exercise. |

### C5. Power-cut safety

| Item | Content |
| --- | --- |
| Lowest level | **L2** for ordering properties (models, and Host fault injection once it exists). **L3** for real NOR, with a controllable power fixture and its own approval (T6). **L4** only if the eMMC's supplies can be switched under test control, which the EVKB cannot do for an eMMC; otherwise **L5**. |
| Current state | **Verified by command, models only:** MCUboot trailer sequences, and power-cut replays of FatFs and Reliance Edge on the eMMC simulator. Bootloader NOR writes on hardware wait for the owner's gate on the FlexSPI write-path finding ([issue #165](https://github.com/wonny-labs/crux/issues/165); [board test procedure](secure-boot-board-test-procedure.md), section 2): the write path failed a data-closure check ([flash XIP evidence](flash-xip-evidence.md)). The pinned Zephyr now relocates the memory-controller read-only data, but no S2 finding of the FlexSPI closure check is accepted yet, and the check has not been run on the MCUboot ELF that would be programmed. On a board: **Not verified.** |
| Evidence | [Trailer replay](evidence/boot-emmc/trailer-replay/README.md), [replay record](evidence/emmc-reliance/replay-reliance/README.md), [flash XIP evidence](flash-xip-evidence.md), [board test procedure](secure-boot-board-test-procedure.md) (T6). |
| Next step | Automation keeps the replays current. The board owner runs T6 after T1 to T5, with the fixture of its section 3, once the owner's gate on #165 is met and stated in the task record ([board test procedure](secure-boot-board-test-procedure.md), section 2). The product team runs eMMC cuts on the product's supply. |
| Stays unproven at L2 | Real device behaviour. A replay shows an ordering of writes in a model. Whether an eMMC cache keeps write order without a flush is Not verified, and a cut inside a NOR write while executing from that NOR is the open FlexSPI question. |

### C6. Recovery path

| Item | Content |
| --- | --- |
| Lowest level | **L3** on the EVKB: restoring a known good image through the probe, and the ROM serial downloader. A product board needs its own proof at **L5**. Nothing below L3 can show it. |
| Current state | **Not verified.** The restore flow of section 6 of the board test procedure is written and has not been run with that procedure. A serial downloader check is planned and has not run. The accepted level is service recovery through the ROM serial downloader with a single bootloader copy. |
| Evidence | [Review, section 6](secure-boot-and-update-review.md), [bootloader update investigation](boot-bootloader-update-investigation.md), [board test procedure](secure-boot-board-test-procedure.md), section 6. |
| Next step | The board owner, with an approval for that task; the serial downloader check may share a session with a HAB event read. The product team for the product. |
| Stays unproven at L3 | That a product can be recovered: it may have no probe access, no boot-mode pins or a serial downloader disabled by fuse. Whether a corrupt first sector falls through to the serial downloader, where the flashloader comes from and under what licence, and whether it programs an eMMC on the RT1060 are all Not verified. In closed configuration the flashloader must be signed under the device's key (Inference). |

### C7. HAB, open configuration

| Item | Content |
| --- | --- |
| Lowest level | **L0** for the structure of a signed first-stage image: offline signing with throwaway keys, then a structure check. **L3** for what the ROM reports on the NOR layout, as a separately approved task. **L5** for the eMMC layout, because the CSF placement for an SD or eMMC image is not established. |
| Current state | The structure checker is on `main` and **Verified by command** on synthetic images and on the eMMC first-stage image that CI builds, unsigned and signed ([HAB status](boot-hab-status.md)); the software signing test signs a synthetic image with SPSDK and per-run throwaway keys and runs the checker on the output, in CI (**Verified by command**; see the HAB status page for the pin and the limits). A [signing check](../scripts/check-hab-signing.py) HAB-signs a given unsigned image with throwaway keys and verifies the result; the `boot-composition-emmc` CI check runs it on the eMMC first-stage image that it builds. No run on a NOR build is recorded in the repository's checks. A stored key and any board result do not exist. The [HAB open-configuration plan](plans/hab-open-configuration-plan.md) is Proposed. |
| Evidence | [HAB status](boot-hab-status.md), [HAB open-configuration plan](plans/hab-open-configuration-plan.md). |
| Next step | Signing the Zephyr-built NOR first-stage image, which tests whether SPSDK accepts a built image with an FCB and an IVT (plan section 8, O1 to O3; the row "SPSDK approvals" of the [HAB status page](boot-hab-status.md#what-exists-in-the-repository) records what is approved). A HAB event read on the EVKB is a separate hardware approval for the board owner. |
| Stays unproven at that level | In open configuration the ROM runs the image even when authentication fails (**Verified by public vendor document**), so a boot proves nothing about a signature, and a signed first stage adds reporting and no root of trust (Inference). Whether SPSDK accepts a Zephyr image that already has an FCB and an IVT is Not verified. |

### C8. HAB, closed configuration

| Item | Content |
| --- | --- |
| Lowest level | **L5**, on a board that may be locked. No lower level proves it, and the EVKB stays open (the [boot and update investigation](boot-update-investigation.md) defers a dedicated board). |
| Current state | **Not verified, not started.** No key and no fuse operation is approved, and no fuse operation on the EVKB is recorded. |
| Evidence | [Plan, section 6](plans/secure-boot-development-plan.md), [HAB status](boot-hab-status.md). |
| Next step | The product team, after decisions on the fuse plan, key custody and the signing ceremony. Crux contributes the structure checks and the documentation. |
| Stays unproven | Everything: the ROM's abort to the serial downloader on a failed authentication, which key slots can be revoked (Not verified), a signed flashloader, debug lockdown. Fuse writes cannot be undone. |

### C9a. eMMC software: slots, flush and the flash API

| Item | Content |
| --- | --- |
| Lowest level | **L2** for the stack logic and the trailer ordering. **L4** for a real eMMC on a four-bit bus through the Zephyr MMC stack. |
| Current state | **Verified by command, models only:** the eMMC simulator, the trailer replay and the power-cut replays. The cache flush correction is merged and off by default ([`patches/zephyr/mmc-cache-flush.patch`](../patches/zephyr/mmc-cache-flush.patch)). The flash-API driver over the MMC disk, which MCUboot needs to reach eMMC slots, is merged as a prototype, off by default, and its adoption is not decided. L4 does not exist: no adapter, and no adapter is shown to work with the RT1060. |
| Evidence | [Validation target](plans/emmc-validation-target.md), [eMMC investigation](boot-emmc-investigation.md), [trailer replay](evidence/boot-emmc/trailer-replay/README.md). |
| Next step | Automation keeps the simulator work; the driver stays a prototype until its adoption is decided. An adapter has to be chosen and bought first, and the board owner runs L4 cases under their own approval. |
| Stays unproven at L4 | ROM boot from the boot partition, HAB, the eight-bit bus, the product's I/O voltage, reset wiring and supply handling. A failure on an adapter cannot be attributed to the adapter, the socket's signalling or the stack alone (Inference, [validation target](plans/emmc-validation-target.md)). An EVKB NOR pass says nothing about eMMC. |

### C9b. eMMC boot from the boot partition, and provisioning

| Item | Content |
| --- | --- |
| Lowest level | **L5.** Whether the ROM boots an eMMC from the EVKB microSD socket is not known and would need fuse or pin settings that are not approved, so no claim of ROM boot is made below L5. |
| Current state | **Not verified on any board.** The `boot-composition-emmc` CI check builds a first-stage image with an eMMC boot header for the reference board (**Verified by build**, build only, nothing programmed; see the [eMMC boot path](boot-emmc-boot-path.md)). No eMMC target exists, and the ROM has not accepted the image. Whether the image vector table offset `0x400` counts from the start of a boot partition, whether the ROM accepts a Zephyr-laid-out header, and the card state at hand-over are Not verified. The provisioning settings of the [profile record](plans/emmc-provisioning-profile.md) (boot partition enable, boot bus, write protection, reset pin function, partition settings) are all deferred until the product's inputs; several are one-time-programmable. |
| Evidence | [eMMC investigation](boot-emmc-investigation.md), [provisioning profile](plans/emmc-provisioning-profile.md), [porting guide, section 4](boot-porting-rt1062.md). |
| Next step | The product team on the product board, after the board owner supplies the inputs its own board bring-up checklist needs, and once the eMMC flash-API driver is adopted and the product has its own first-stage image for eMMC. Crux supplies the checkers, the porting guide, the reference-board image build and the simulator results. |
| Stays unproven | All of it. The profile's order is a proposal: partition settings, then content and reversible fields, then a boot test, then protection and one-time-programmable fields, each write with its own approval. |

### C10. Update transport

| Item | Content |
| --- | --- |
| Lowest level | **L0 or L1** for request handling, authentication and the application-side checks before any NOR write. **L3** for a flash write while the application runs on the target (case T7). **L5** for the product's network and supply. |
| Current state | **Not verified on any target.** The update agent has a portable core and Zephyr providers, tested on Host and on `native_sim` with a model in place of the bootloader; no board ran it ([contract](update-agent-contract.md), [readiness](component-readiness.md)). The other related code is the image-state contract (see C4); the removed reference sample links no flash driver and makes no update, confirm or request call. The update agent design is adopted ([update agent proposal](plans/update-agent-design-proposal.md)); the [update commands](update-agent-contract.md#update-commands) install an image from the file area (Experimental): tested on the Host and in a framework image on `native_sim`, and built for the RT1060-EVKB. No run covers a board or an upload over SFTP. Transports follow the product composition of the management services (Inference, [ADR-0004](decisions/0004-product-composition-of-management-services.md)). |
| Evidence | [Update agent proposal](plans/update-agent-design-proposal.md), [review, section 4](secure-boot-and-update-review.md). |
| Next step | The reference product repository for the transport on the EVKB. The board owner for T7 once the agent is composed and built for the board, with a transport, a flash write path and a power fixture. |
| Stays unproven at L0 and L1 | A flash write while running from the target, the EVKB's network against the product's, the product's authentication and authorisation policy, and the reboot decision, which belongs to the product's reboot policy. |

## 5. Rules for reading a result

1. **A build is not a boot.** CI that builds, signs and verifies shows the build and the signing tool.
2. **A checker pass is a pass of the checker.** The offline checkers have run on synthetic images. CI also runs the image inspector on the built NOR composition and the HAB structure checker on the built eMMC first-stage image, unsigned and signed with throwaway keys. Signed NOR builds and board images are Not verified. A first run on such an image is a result about the checker as much as the image.
3. **A simulator or model result is a result about the model.** It supports a design and finds ordering errors. It does not show device behaviour.
4. **An EVKB pass is not an eMMC pass.** The EVKB boots from QSPI NOR. NOR and eMMC differ in the write path, erase unit, trailer alignment, cache and boot ROM path.
5. **An eMMC on an adapter (L4) is not ROM boot.** It shows the stack against a device on a four-bit bus, and nothing about the boot ROM, HAB or the product's wiring.
6. **Open configuration is not closed configuration.** The EVKB is open. A closed-configuration property is shown only on a board that may be locked.
7. **One product board is not every unit.** Units in service may carry other one-time-programmable settings. Record the state of the unit tested.
8. **A review PASS and a green CI are not board evidence and not approval.** They satisfy their own gates ([`AGENTS.md`](../AGENTS.md)).
9. **Declare the level.** Every result states its verification level, its trust level and what was not shown.

## 6. What stays for the product team

The product team's final verification covers what only L5 proves: ROM boot of the first stage from the eMMC boot partition, the eMMC provisioning on the product's wiring, HAB in closed configuration with the product's keys and fuses, power cuts on the product's supply, the product's recovery path and the update over the product's network. The product team's own bring-up checklist lists what to supply and the order to work in; this repository keeps no example checklist.

The earlier text of this page, with its dated status lines, tracking references, open points and drafting method, is in Git history.
