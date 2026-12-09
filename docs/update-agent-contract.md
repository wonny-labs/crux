# Update agent contract

For integrators and reviewers of `components/update_agent`. It says what the agent does, what the core needs from a composition, and what is verified.

The header carries `Status: Experimental` (row W4 of the [update agent design proposal](plans/update-agent-design-proposal.md)); what that tier means for your code, and what is verified, is in the [readiness table](component-readiness.md#readiness-table). The agent has a portable core with Host fakes (pull request 2 of the U8 work package), and Zephyr providers with a `native_sim` suite (pull request 3). The CI check `update-agent-native-sim` builds the providers and runs the suite on `native_sim`, with a model in place of the bootloader; the build-only check `update-agent-header-privacy` keeps the bootutil and private headers off the exported include paths and compiles the boot data reader over `blinfo_lookup()` ([result](#what-is-verified-and-by-what)). There is no board or power-fixture result.

Owner: `components/update_agent`. Public header `<crux/update_agent.h>`, usage target `crux::update_agent`, build option `CRUX_BUILD_UPDATE_AGENT` (needs `CRUX_BUILD_IMAGE_STATE`). The header includes `<stdbool.h>`, `<stddef.h>`, `<stdint.h>` and `<crux/image_state.h>` only.

## What it does

One attempt at a time, on the caller's thread. The agent never resets the device and never makes a permanent request.

| Call | Rows | What it does |
| --- | --- | --- |
| `crux_update_start()` | TR1 to TR5 | Starts the [image state contract](image-state-contract.md), loads the attempt record and classifies the outcome. Writes nothing. A failed contract start leaves the agent `UNAVAILABLE`. |
| `crux_update_begin()` | TR6 to TR13, TR16, TR17, TR19 | Checks the whole image, then stages it in the inactive slot and asks for a test boot. |
| `crux_update_cancel()` | TR16, TR19 | Stops a running attempt between two sector operations, before the request. |
| `crux_update_confirm()` | TR14 | Confirms the running image on trial. |
| `crux_update_acknowledge()` | TR15 | Clears the attempt record after an outcome or a failure. |
| `crux_update_status_get()` | | A consistent snapshot, readable from another thread during an attempt. |

The states, events and transitions are the table in section U1 of the proposal. The power-interruption cases are the table in section U5.

### Checks before the first erase or write

`crux_update_begin()` reads the source once, front to back, and refuses before any medium operation unless all of these hold. A refusal returns its code and leaves the state as it was.

| Gate | Rule | Result on refusal |
| --- | --- | --- |
| G1 | Header magic, and the header size the composition configures | `CRUX_UPDATE_ERR_FORMAT` |
| G2 | RAM-load flag set, and the composition's load address | `CRUX_UPDATE_ERR_LOAD_ADDRESS` |
| G3 | Header, body and both metadata areas add up to the source size exactly | `CRUX_UPDATE_ERR_LENGTH`, or `FORMAT` for a malformed area |
| G4 | The image, padded to the write block, ends before the slot trailer | `CRUX_UPDATE_ERR_TOO_LARGE` |
| G5 | Strictly newer than the running image on major, minor and revision; the build number is ignored (U3) | `CRUX_UPDATE_ERR_NOT_NEWER` |
| G6 | The SHA-256 entry matches the digest of header, body and protected area | `CRUX_UPDATE_ERR_HASH` |
| G7 | The ECDSA signature entry verifies over that digest. Required (W5). | `CRUX_UPDATE_ERR_SIGNATURE` |

### Staging order

1. Record `{slot, version, requested = false}` (TR8).
2. Erase every sector that is not blank, header sector first, then blank-check the whole slot, trailer included (TR9).
3. Write the body (TR10), then the header with the write block that holds the magic last (TR11).
4. Read the slot back: digest of every byte, version, and the contract's slot state `STAGED` (TR12).
5. Record `requested = true`, then call `crux_image_request_test()` (TR13).

A failure after the header was written erases the header sector and the trailer sector (TR16, best effort). If that erase fails, the status says `slot_staged`, and the bootloader erases the slot at the next reset.

## What a composition provides

The core includes `src/update_agent_port.h`, a private header that no usage target exports. A composition links one provider of each port.

| Port | Functions | Contract |
| --- | --- | --- |
| Slot | `crux_update_port_slot_*` | Uniform sectors, sector 0 holds the header, trailer at the end. Refuses a slot that is not the staging slot. |
| Record | `crux_update_port_record_*` | `store()` returns true only when the record is durable. After a cut, `load()` returns the new or the previous record, never a mixture (U2). A stored record that fails its format or CRC check makes `load()` fail, so the agent starts with `record_lost`. A provider whose store cannot be read after a cut also fails `load()`, and then accepts the next `store()` or `clear()`. |
| Verify | `crux_update_port_hash_*`, `crux_update_port_signature_verify()` | SHA-256 in two independent contexts. The public key is the provider's input. |
| Progress | `crux_update_port_progress()` | Called between sector operations, for example to feed a watchdog. May call `crux_update_cancel()` only. |
| Image state | `crux/image_state.h` | The public contract and one of its providers. |

The source is the caller's: a size and a random-access read. `crux_update_source_memory()` makes one over a buffer.

### Zephyr providers

`CONFIG_CRUX_UPDATE_AGENT` links the core with three providers (`components/update_agent/ports/zephyr`), and `CONFIG_CRUX_IMAGE_STATE` links the image state contract over MCUboot's bootutil library (`components/image_state/ports/zephyr`). Both need the mcuboot project of the `crux-boot` west group, and the agent needs PSA Crypto.

| Port | Provider | Composition input |
| --- | --- | --- |
| Slot | Flash areas on `slot0_partition` and `slot1_partition`. Sector size from the flash page layout, checked to be uniform; write block from `flash_area_align()`; the trailer area is every sector from the one that holds the swap information (`boot_swap_info_off()`) to the end. | The two partitions |
| Record | Chosen by `CONFIG_CRUX_UPDATE_AGENT_RECORD`. NVS (the default) or ZMS (experimental) on `crux_update_record_partition`, one id, the record encoded with a format version, a sequence number and a CRC-32 (`src/update_agent_record_codec.h`). The ZMS provider refuses a device without explicit erase (`FLASH_ERASE_C_EXPLICIT`). ZMS uses every erase page of the partition except the last, which holds the provider's clear marker. When ZMS cannot mount the partition, when the stored length is not the record size, or while the clear marker is set, `load()` fails, so the agent starts with `record_lost`; the next `store()` or `clear()` clears the partition. | A dedicated partition of at least two erase sectors for NVS, or at least three erase pages for ZMS (row W3). For ZMS with a write block above 32 bytes, `CONFIG_ZMS_CUSTOMIZE_BLOCK_SIZE` and `CONFIG_ZMS_CUSTOM_BLOCK_SIZE`. |
| Verify | PSA Crypto: SHA-256, and ECDSA P-256 over the digest after the DER signature entry is converted to raw r and s (`src/update_agent_der.h`) | `crux_update_zephyr_public_key()`: an uncompressed P-256 point |
| Progress | none | `crux_update_port_progress()` |
| Image state | Slots through `boot_image_load_header()`, `boot_read_swap_state()` and `boot_set_next()`; boot data through `blinfo_lookup()` (`CONFIG_CRUX_IMAGE_STATE_BLINFO`) | `CONFIG_RETENTION_BOOTLOADER_INFO_OUTPUT_FUNCTION`, or the composition's own `crux_image_port_shared_data_get()` |

`components/update_agent/ports/zephyr/update_agent_zephyr.h` declares the composition inputs. How a product obtains the public key is open question Q3 of the proposal.

## Design choices and their sources

A CRA point in this table is an engineering mapping to Annex I of the EU Cyber Resilience Act, under the rule in [eMMC boot path, labels and CRA mapping](boot-emmc-boot-path.md#labels-and-cra-mapping).

| Choice | Label | Source |
| --- | --- | --- |
| Test boot first, confirm by the application, revert by the bootloader | Standard (not verified here) | MCUboot's design, as the [image state contract proposal](plans/image-state-contract-proposal.md) records it. Not read again for this change. |
| Strictly newer version, checked by the application before any write | Project-specific workaround for a standard requirement (not verified here) | Proposal U3 and owner decisions 4 and 5. The planning record cites RFC 9019 and MCUboot's overwrite-only downgrade prevention; neither was read for this change. |
| Anti-rollback is gate G5 only. The agent reads no security counter entry, and neither boot composition turns on MCUboot's hardware downgrade prevention (`CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION`). Whether to turn it on together with RAM load and revert is an open decision. | Project-specific (owner decision D4: an application-side check only until D1, [HAB status page](boot-hab-status.md#owner-decisions-on-record)) | Verified on repository source: the agent looks up only the SHA-256 and signature entries (`src/update_agent_image.h`). Neither `mcuboot.conf` of the [boot composition](boot-composition.md) or the [eMMC boot path](boot-emmc-boot-path.md) sets the option. Verified on pinned source: in `boot/zephyr/Kconfig` at MCUboot `725d63c9` it is part of an optional choice with no default. |
| Header and metadata layout: magic `0x96f3b83d`, RAM-load flag `0x20`, metadata magics `0x6907` and `0x6908`, entries of a 16-bit type and a 16-bit length, `SHA256` `0x10`, `ECDSA_SIG` `0x22` | Standard (MCUboot image format) | Verified on pinned source: MCUboot `725d63c9` (the revision `west.yml` pins), `boot/bootutil/include/bootutil/image.h`. Restated in `src/update_agent_image.h`, not copied. |
| The signed range is header, body and protected area | Standard | Verified on pinned source for the pure-signature path: `boot/bootutil/src/image_validate.c` at `725d63c9`. That the SHA-256 entry covers the same range on the hashed path is Inference (the hashing function was not read). |
| The agent looks for the SHA-256 and signature entries in the unprotected area only | Project-specific | The bootloader accepts the signature entry in either area (`image_validate.c`). An image that carries it in the protected area is refused, which is the safe side. |
| Header written last, magic block last within it | Project-specific | Proposal U4. Whether a real device tears a write as the Host model assumes is Not verified. |
| Seqlock for the status snapshot, try-lock for the calls | Not verified (no external source read) | The try-lock matches `crux/image_state.h`. A seqlock over atomics is a common reader-never-blocks-writer pattern; no external source was read for it here. |
| Test request with `boot_set_next(fa, false, false)` on the inactive slot, confirm with `boot_set_next(fa, true, true)` on the running slot | Standard | Verified on pinned source: `boot/bootutil/src/bootutil_public.c` at MCUboot `725d63c9`, the variant built without `MCUBOOT_BOOTUTIL_LIB_FOR_DIRECT_XIP` (magic unset: magic, then swap information as test; magic good: image_ok only when it is unset; magic bad: an error, no write). Zephyr's `boot_write_img_confirmed()` makes the same confirm call (`subsys/dfu/boot/mcuboot.c` at Zephyr `41d10b59`, v4.5.0). `boot_set_pending()` is not used because it always names the secondary slot. |
| Signature entry as DER `Ecdsa-Sig-Value`, converted to raw r and s for `psa_verify_hash()` | Standard | MCUboot parses this encoding: `bootutil_decode_sig()` in `boot/bootutil/include/bootutil/crypto/ecdsa.h` at `725d63c9`, read. It accepts bytes after the sequence; the agent's parser refuses them. `imgtool` at `725d63c9` pads the entry with zero bytes only with `--pad-sig`, which is off by default (`scripts/imgtool/keys/ecdsa.py` and `main.py`, read), so the agent refuses a padded entry (Inference; no case uses an `imgtool` image). |
| Attempt record in NVS on a dedicated partition, with its own CRC-32 | Documented but optional | Zephyr NVS (`include/zephyr/kvss/nvs.h` at `41d10b59`, read); the dedicated partition is row W3, the own CRC row U2. CRA: Annex I Part I (2)(h), recovery after a failed update; (2)(l) only in part, because the record keeps the state of one update attempt and is not a security log with a user opt-out. |
| Attempt record in ZMS as an option, for a write block up to 512 bytes | Standard for ZMS on a medium with a large write block | Zephyr's ZMS documentation, section "ZMS and other storage systems" (`doc/services/storage/zms/zms.rst` at `41d10b59`, read). Owner decision D7 of the secure boot work list of 2026-12-08 adopts it with explicit erase and fail-closed `record_lost`; [pull request #745](https://github.com/wonny-labs/crux/pull/745) quotes it. It is not D7 of the [secure boot development plan](plans/secure-boot-development-plan.md#6-decisions-the-owner-needs-to-make), which is the field-updatable bootloader. |
| Refuse a device without explicit erase | Documented but optional | The capability flag `FLASH_ERASE_C_EXPLICIT` and `flash_params_get_erase_cap()` (`include/zephyr/drivers/flash.h` at `41d10b59`, read). Without explicit erase, a power-cut replay returned stale records (owner decision D7). |
| Store and clear read back through a new mount; if the result is wrong, clear the partition and write again | Project-specific workaround (read-after-write verification is common practice; no external source read) | Read on pinned source: `zms_init()` in `subsys/kvss/zms/zms.c` at `41d10b59`. After a cut between a sector close and the next sector's empty entry, ZMS writes into that sector with a cycle count taken from erased bytes, and its reads reject those entries. The power-cut replay found stores that returned true and were not loaded. The partition holds only the record, so clearing it loses nothing that the store does not write again. The owner chose to keep this workaround and to prepare an upstream report, not yet sent (2026-12-08). |
| Clear the partition behind a marker: write a block of the last erase page in which no byte is the erased value, erase the ZMS sectors, mount, read back, then erase the marker page; `load()` fails while the marker is set | Project-specific workaround. It applies a documented pattern, an intent record kept outside the data being changed, as MCUboot's swap status and a journaling file system do; no documented precedent for such a marker with ZMS was found. | `zms_wipe_partition()` in `zms.c` at `41d10b59` erases the sectors in address order, so a cut during `zms_clear()` or `zms_mount_force()` can leave later closed sectors with an older record that the next mount reads; `zms.rst` at `41d10b59` lists "a recovery function" only as a future feature. Invalidating the ZMS sector headers instead was rejected: ZMS would then format the partition at mount and report no record, without `record_lost` (inference from `zms_init()`, not tested). Pattern: MCUboot `docs/design.md` at `725d63c9`, sections "Swap status" and "Reset recovery"; littlefs `DESIGN.md` at `e9a8638f` (journaling file systems). Deviation: MCUboot resumes the interrupted operation; the provider starts the clear again and reports the record lost, because the partition holds only the record and `record_lost` is the fail-closed outcome that D7 adopts. The marker lies outside ZMS, so a set marker always reaches `record_lost`. It needs one more erase page and relies on each flash call being durable before the next starts, which the `crux,flash-disk` driver gives by flushing every call (`zephyr/drivers/flash/flash_disk.c`); a real device's flush is not verified. CRA: Annex I Part I (2)(f), report on corruptions, and (2)(h), availability after an incident. |
| Fail the load when ZMS holds another length than one encoded record | Standard: the documented ZMS API | `zms_read()` returns at most the requested length, and `zms_get_data_length()` returns the stored length (`include/zephyr/kvss/zms.h` and `zms.c` at `41d10b59`, read), so a shorter or longer entry would otherwise reach the decoder as a partial read. The provider checks the length first. CRA: Annex I Part I (2)(f). |
| Write block up to 512 bytes, one eMMC sector. The provider reads the write block from the device; the core refuses one that is larger than its static 512-byte buffer or does not divide it. | Project-specific for the 512-byte bound (the core's own buffer). Standard for reading the write block from the device. | Verified on repository source: `CHUNK_SIZE` and `geometry_ok()` in `src/update_agent.c`. Zephyr's flash map gives the write alignment of a flash area through `flash_area_align()` (`include/zephyr/storage/flash_map.h` at `41d10b59`, read). CRA: Annex I Part I (2)(c), security updates can be installed on an eMMC slot. |
| Trailer area from `boot_swap_info_off()`, rounded down to a sector | Project-specific | `boot_swap_info_off()` is public in `bootutil_public.h` at `725d63c9`. The trailer offsets are in `boot/bootutil/src/bootutil_misc.h`: magic at the end, then image_ok, copy_done and swap information, each `BOOT_MAX_ALIGN` lower; the swap size, encryption keys and swap status lie below the swap information. That RAM load without encryption uses none of those lower fields is Inference, not verified. `BOOT_MAX_ALIGN` comes from `CONFIG_MCUBOOT_BOOT_MAX_ALIGN` (Zephyr `modules/Kconfig.mcuboot` at `41d10b59`). If the bootloader is built with another value, its trailer fields lie elsewhere (Inference from these offsets). For the [eMMC boot path](boot-emmc-boot-path.md), `make_emmc_boot_image.py layout` compares the two built values. No check covers the NOR boot composition. |
| `CONFIG_MCUBOOT_BOOT_MAX_ALIGN=512` in the application of the eMMC boot path and in the suite's emmc configuration, the value of MCUboot's own build | Documented but optional | Zephyr `modules/Kconfig.mcuboot` at `41d10b59`, read: a settable integer whose help text offers it as an override, with the write block of the chosen `zephyr,flash` as its default. For the eMMC application that default comes from the NOR, not the slots' device. The application links bootutil because `CONFIG_RETENTION_BOOTLOADER_INFO_TYPE_MCUBOOT` selects `CONFIG_MCUBOOT_BOOTUTIL_LIB` (`subsys/retention/Kconfig.blinfo`, read). CRA: Annex I Part I (2)(c), the application can write the trailer that makes MCUboot try an update. |
| The bootloader model pads every write to the slot's write block with the erased value, and refuses a block above `BOOT_MAX_ALIGN` | Standard | MCUboot's `boot_write_trailer()` pads to `flash_area_align()` with `flash_area_erased_val()` and refuses an alignment above `BOOT_MAX_ALIGN` (`boot/bootutil/src/bootutil_public.c` at `725d63c9`, read). Test code only. |
| Power cuts on `native_sim` through the flash simulator's write and erase callbacks | Documented but optional | `include/zephyr/drivers/flash/flash_simulator.h` at `41d10b59` (`flash_simulator_set_callbacks()`), read |

## What is verified, and by what

**Verified by Host test** on the author's macOS arm64 machine with Apple clang, in a scratch CMake project that holds only the image state and update agent components and their tests. The sanitizer and Linux CI results are recorded in the pull request, not here.

| Suite | What it shows |
| --- | --- |
| `UpdateAgent.gates` | Every gate refuses with no medium operation and the state unchanged; the order of the staging writes; padding to the write block; a write block of 512 bytes (one eMMC sector) staged in whole blocks, while smaller write blocks keep 256-byte writes; a source that changes between its two reads is caught at TR12 |
| `UpdateAgent.table` | Every resting state against every event, the refused pairs included; re-entry from inside an attempt is busy; cancel at each phase; each step's failure; a concurrent status reader |
| `UpdateAgent.power_cut` | Rows PC0 to PC17 with their slot state, outcome and recovery, and a sweep that cuts every medium operation of an attempt as landed, torn and lost, with a write block of 1 and of 512 |
| `UpdateAgent.negative` | Tampered images, a signature by an untrusted fake key, truncated or malformed headers and metadata, and slot geometries that cannot hold the image are each refused with no medium operation, and the active slot, the staging slot, the attempt record and the state are unchanged. Run in the Host setup above, over the simulated medium only |
| `UpdateAgent.power_cut_replay.<geometry>` | A cut at every medium operation of an attempt, as landed, torn and lost, once per slot geometry in `tests/update_agent/CMakeLists.txt`; after the reset the old image runs or the new image runs whole, and when the old image runs, a tampered image is then refused and a valid retry succeeds. In the `emmc512` geometry a torn slot write lands no bytes, so for slot writes a torn cut and a lost cut leave the same bytes; a torn erase or a torn contract write can differ from a lost one, and record store and clear treat torn as lost in every geometry. The geometries are provisional until [plan decision D8](plans/secure-boot-development-plan.md#6-decisions-the-owner-needs-to-make). Run in the Host setup above, over the simulated medium and a hand model of the bootloader only: nothing here shows how a real eMMC device or the real bootloader behaves on a power cut |
| `UpdateAgent.nodiscard`, `UpdateAgent.boundary` | An ignored result fails the build; the public header and the core name no Zephyr, bootloader, NVS or PSA facility |
| `UpdateAgent.encoding` | The record encoding rejects every single-bit flip, every torn prefix and every field outside its range; the DER signature conversion is strict |

The fakes are not real facilities. The digest is not SHA-256 and the signature is not ECDSA: they stand in for the verify port. The bootloader is the image state contract's hand model, not MCUboot. A pass shows that the agent follows its own tables over these fakes, and nothing more.

**The `native_sim` suite** (`tests/update_agent/zephyr`, run by `scripts/test-update-agent-native.sh`) runs the agent over the Zephyr providers, MCUboot's bootutil library on the flash simulator, NVS and TF-PSA-Crypto, with images signed by keys generated at run time. It covers a confirmed test boot, a revert, refusals that leave the staging slot untouched, the version rule against the model's transcription of MCUboot's `boot_compare_version()` (image state case V2), the NVS record with a cut at every byte of a store and a clear, a corrupt record that starts the agent with `record_lost`, and power cuts at sampled operations of a whole attempt followed by recovery. Between two boots a hand model of the bootloader applies the rules of the Host double; it is not MCUboot's loader and does not validate images. The suite supplies the boot data itself. **Result:** every case passed on `native_sim/native/64` in the CI check `update-agent-native-sim` of the `psa-crypto` job. The [evidence record](evidence/update-agent/package-results.md) gives the revision, the run and the mapping to the criteria of #297 for the first six cases. The corrupt-record case passed with them, 7 of 7, at `fcbedf9c` in [run 46834361115](https://github.com/wonny-labs/crux/actions/runs/46834361115). This is software evidence only ([ADR-0005](decisions/0005-native-sim-test-watchdog-for-system-consumers.md)). It shows nothing about a board or a real bootloader.

**The suite's emmc configuration** (`emmc.overlay` and `emmc.conf` in the same directory) puts both slots on the eMMC model through the `crux,flash-disk` driver, at a write block of 512 and 4 KiB pages, and keeps the NVS record on the flash simulator, because NVS refuses a write block above 32 bytes. It sets `CONFIG_MCUBOOT_BOOT_MAX_ALIGN=512`: without that, bootutil refuses every trailer flag write. It runs the cases above except the power cuts, which freeze only the flash simulator, and adds a case for the 512-byte write block, the trailer alignment and the staged header block. **Result:** see the CI evidence in [#741](https://github.com/wonny-labs/crux/pull/741). Software evidence only: the eMMC model is not a device, and a torn eMMC sector is not modelled here.

**The ZMS record suite** (`tests/update_agent/zephyr_zms_record`, run by the same script) runs the ZMS record provider alone over the `crux,flash-disk` driver on the eMMC simulator, with a 512-byte write block and a 4 KiB erase page. It covers store, load and clear across sector turns and remounts, a record that fails its CRC, a stored length other than the record size, a partition that ZMS cannot mount (`load()` fails and the next store succeeds), and a store and a clear after a cut that left a sector without its ZMS header. A second configuration runs the flash simulator without explicit erase and checks that the provider refuses it. A power-cut replay (`run_record_replay.py`) runs two traces: 18 stores and clears, and 14 operations that damage the ZMS sectors once so that a store clears the partition. It rebuilds the medium at cuts across each trace under the device models lost, fifo, reordered, torn-sector and torn-sector-wide of `tests/native/emmc_trailer/write_path.py`, and requires that each start reads the new record, the previous record or `record_lost`, and that a recovery store then succeeds. The torn-native model, which leaves a whole 4 KiB native unit indeterminate, is reported only (a known limit, below). The results are recorded in the pull request. This is software evidence only; it shows nothing about a real eMMC device.

**Not verified:**

- The Zephyr providers on a board target: no check builds them for any board, and none ran on one.
- Power cuts at the operations that the suite does not sample.
- Staging over a 512-byte write block on Zephyr, such as the `crux,flash-disk` driver: the `native_sim` suite runs only on the flash simulator, whose write block is 1. Only the Host suites cover 512.
- PSA verification with known-answer vectors: no such case exists. The suite signs with keys generated at run time.
- The boot data through `blinfo_lookup()` (`image_state_blinfo.c`): compiled by `update-agent-header-privacy`, never run. The suite sets `CONFIG_CRUX_IMAGE_STATE_BLINFO=n`, and no bootloader runs on `native_sim`.
- An image signed by `imgtool`: the suite builds and signs its own images.
- NVS garbage collection under a cut.
- The whole agent over the ZMS provider: the ZMS suite runs the record provider alone.
- The ZMS provider's stack use: the help text of `CONFIG_CRUX_UPDATE_AGENT_RECORD_ZMS` gives a computed figure, not a measured one.
- Known limit of the ZMS provider: a cut that leaves a whole 4 KiB native unit indeterminate (the torn-native model). An earlier ZMS spike saw ZMS mount and read no record there, so the record was absent without `record_lost`. The replay reports this model and does not require it. The owner decided on 2026-12-08 that it must pass before the ZMS provider can become the default.
- Board items (section U7 of the proposal): the real bootloader's select, erase and validation; how a real device tears a header, magic or flag write; erase durations and watchdog behaviour; any board or power-fixture case.
