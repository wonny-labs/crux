# Update agent contract

For integrators and reviewers of `components/update_agent`. It says what the agent does, what the core needs from a composition, and what is verified.

The header carries `Status: Experimental` (row W4 of the [update agent design proposal](plans/update-agent-design-proposal.md)); what that tier means for your code, and what is verified, is in the [readiness table](component-readiness.md#readiness-table). The agent has a portable core with Host fakes (pull request 2 of the U8 work package), and Zephyr providers with a `native_sim` suite (pull request 3). The CI check `update-agent-native-sim` builds the providers and runs the suite on `native_sim`, with a model in place of the bootloader; the build-only check `update-agent-header-privacy` keeps the bootutil and private headers off the exported include paths and compiles the boot data reader over `blinfo_lookup()` ([result](#what-is-verified-and-by-what)). There is no board or power-fixture result.

Owner: `components/update_agent`. Public header `<crux/update_agent.h>`, usage target `crux::update_agent`, build option `CRUX_BUILD_UPDATE_AGENT` (needs `CRUX_BUILD_IMAGE_STATE`). The header includes `<stdbool.h>`, `<stddef.h>`, `<stdint.h>` and `<crux/image_state.h>` only. The experimental security counter check (gate G8, [below](#security-counter-check-g8)) is off by default: build option `CRUX_UPDATE_AGENT_COUNTER` on the Host, `CONFIG_CRUX_UPDATE_AGENT_COUNTER` on Zephyr.

## What it does

One attempt at a time, on the caller's thread. The agent never resets the device and never makes a permanent request.

| Call | Rows | What it does |
| --- | --- | --- |
| `crux_update_start()` | TR1 to TR5 | Starts the [image state contract](image-state-contract.md), loads the attempt record and classifies the outcome. Writes nothing. A failed contract start leaves the agent `UNAVAILABLE`. |
| `crux_update_begin()` | TR6 to TR13, TR16, TR17, TR19 | Checks the whole image, then stages it in the inactive slot and asks for a test boot. |
| `crux_update_cancel()` | TR16, TR19 | Stops a running attempt between two sector operations, before the request. |
| `crux_update_confirm()` | TR14 | Confirms the running image on trial. With G8, then raises the stored minimum, best effort. |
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
| G7 | The ECDSA signature entry verifies over that digest with a trusted key: the active or the standby key ([Trusted keys](#trusted-keys)). Required (W5). | `CRUX_UPDATE_ERR_SIGNATURE` |
| G8 | Only with the counter option. The protected area holds exactly one security counter entry of 4 bytes, and its value is at least the comparison value below. The protected area is at most 1024 bytes. | `CRUX_UPDATE_ERR_COUNTER` for a missing entry or a lower value; `FORMAT` for a duplicate or malformed entry or a larger area; `CRUX_UPDATE_ERR_COUNTER_IO` when the stored minimum cannot be used |

### Security counter check (G8)

The comparison value is the higher of the stored minimum and the counter of the running image. The agent uses the running image's counter only after it has verified that image in full, as G6 and G7 verify a candidate. `crux_update_start()` reads nothing for G8; `crux_update_begin()` reads the store and the running image before G1.

The store keeps the stored minimum in two independent copies. The agent combines them as the first column of the table says, and uses the higher valid copy.

| Stored minimum (both copies) | Running image verified, with a counter | Running image not verified, or without a counter |
| --- | --- | --- |
| At least one copy valid | Compare with the higher of the valid copy and the running counter | Compare with the valid copy |
| Both copies empty (never written) | Compare with the running counter | Refuse with `COUNTER_IO` (fail closed) |
| No copy valid, and one fails its integrity check | Compare with the running counter, and report through `counter_corrupt(true, value)` once per boot | Refuse with `COUNTER_IO`, and report through `counter_corrupt(false, 0)` (fail closed) |
| A copy cannot be read | Refuse with `COUNTER_IO` | Refuse with `COUNTER_IO` |

An unreadable copy refuses even when the other copy is valid, because it may hold the higher value.

**Provisioned products.** A product whose manufacturing provisions the store builds the agent with the option `CRUX_UPDATE_AGENT_COUNTER_PROVISIONED` (Host CMake) or `CONFIG_CRUX_UPDATE_AGENT_COUNTER_PROVISIONED` (Zephyr). It needs the counter option and is off by default; without it, the table above applies unchanged. With it, two rows change, whether or not the running image verifies:

| Stored minimum (both copies) | With the provisioned-product option |
| --- | --- |
| Both copies empty | Refuse with `COUNTER_IO`. No report. |
| No copy valid, and one fails its integrity check | Refuse with `COUNTER_IO`, and report through `counter_corrupt(false, 0)` once per boot (`update.counter_corrupt`). `stored_minimum_reset` stays false. |

The raise after `crux_update_confirm()` then writes nothing to such a store, so the agent never rebuilds it from the running image. `crux_update_counter_provision()` also refuses an empty store with `COUNTER_IO` and writes nothing, whether or not the running image verifies, because it would set the floor from the running image with no minimum and no authentication. Only the manufacturing image of the product, built with the option `CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING` (Host CMake) or `CONFIG_CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING` (Zephyr), provisions an empty store. Any other image writes an emptied store only through the [counter recovery](#recovery-from-an-unusable-store), which writes a store that service has erased, against a minimum from outside the unit. The manufacturing option needs the provisioned-product option and changes nothing else. A copy that is empty or damaged beside a valid copy is still repaired as below, by provisioning too. `crux_update_start()` still reads nothing for G8.

**Requirement on a provisioned product.** Build the manufacturing image with the manufacturing option, and every image that ships to the field without it. A field image built with the option provisions an erased store again, as a product without the provisioned-product option does. Why a build option: [Design choices](#design-choices-and-their-sources).

Both copies rise to the target: the higher of the valid copies and the running image's verified counter, or the running image's counter alone when no copy is valid. The agent never writes a copy below a valid copy. A copy that is damaged, empty or lower than the other is repaired at the same points, so a refusal still writes nothing:

- after `crux_update_confirm()` succeeds, best effort; a failure is retried at the next staging;
- at staging, before TR8. A failed write fails the attempt: the state is `FAILED`, the last result is `COUNTER_IO`, no attempt record is written and the slot is not changed. A copy written before the failure keeps the new value.

The agent writes the copies in order and stops at the first failure, so a cut between them leaves one copy at the new value. A cut that tears the write of copy 0 over an empty store can leave copy 0 failing its integrity check beside an empty copy 1; the next load reads that as a damaged store, as the table above says, and reports it as the security event `update.counter_corrupt`. An image on trial does not raise the store, so a revert stays possible.

Provisioning writes the first value: the private function `crux_update_counter_provision()` in `src/update_agent_port.h` stores the counter of the confirmed, verified running image in both copies. It refuses with `CRUX_UPDATE_ERR_NOT_READY` before a successful start, `NOT_CONFIRMED` while that image is on trial or unconfirmed, `COUNTER` when it does not verify or has no counter, `COUNTER_IO` when a copy cannot be read or written or no copy is valid and one fails its integrity check, and `BUSY` during another call. With the provisioned-product option it also refuses an empty store with `COUNTER_IO`, except in a manufacturing image (above). It never lowers a copy. An image confirmed by `crux_update_confirm()` counts as confirmed at once, without a reboot.

Two status fields report the store. Both are false when the option is not built in.

| Field | True when |
| --- | --- |
| `stored_minimum_behind` | At the last load of this boot (begin, confirm or provisioning), no copy was valid or the higher valid copy was below the verified running counter: a raise is still due. A successful write clears it. False when no verified running counter exists, because there is nothing to compare, and before the first load. |
| `stored_minimum_reset` | Since this boot, no copy was valid, one failed its integrity check, and the comparison value fell back to the verified running counter. A new boot clears it. |

The agent has no call that clears the store, and acknowledging an outcome, a lost attempt record and a failed attempt leave it unchanged.

**Requirement on a counter store provider.** Keep each copy with its own integrity check, apart from the attempt record, on storage that an update, a reset, a [factory reset](management-in-a-product.md#factory-reset), a settings erase and a file system format do not touch; where the hardware allows, only trusted code may write it. Store only the value and its integrity data: no personal data, identifier or setting. Reason: an erased or writable store lowers the floor to the running image's counter, so a device that was set back accepts every signed release above that image again; holding nothing else keeps the store outside the user data and settings that a factory reset must remove (CRA reasoning in [Design choices](#design-choices-and-their-sources)). *Rejected alternative:* erase the store with the other product data at a factory reset.

#### Recovery from an unusable store

The store is unusable when a copy cannot be read, or when no copy is valid (both empty, or failed integrity checks) and the running image does not verify or has no security counter entry. With the provisioned-product option, a store with no valid copy is unusable whatever the running image. Then the device fails closed, as the tables above say:

- `crux_update_begin()` refuses with `CRUX_UPDATE_ERR_COUNTER_IO` before it reads the candidate. It writes nothing, and the agent state, the slot, the attempt record and the store stay unchanged. A failed integrity check is also reported as the security event `update.counter_corrupt`.
- The running image keeps running. Only updates are refused, until the store is usable again.
- The raise after `crux_update_confirm()` writes nothing, and `crux_update_counter_provision()` refuses: `COUNTER_IO` for an unreadable copy or a failed integrity check, `COUNTER` for an empty store without a verified running counter. With the provisioned-product option it refuses every empty store with `COUNTER_IO`, except in a manufacturing image.

Crux has no reset or clear call, local or remote. The recovery that it supports is service work through the product's factory or service programming access. It never sets the floor below a minimum that service establishes outside the unit:

1. **Minimum.** Service establishes M, the lowest security counter the unit may accept, from evidence outside the unit, such as the manufacturer's record of the highest release confirmed on it. An authenticated service session alone does not supply M. Without M, service writes nothing (no store copy, no slot, no image), resets nothing, and the unit goes to service recovery with such evidence, or to quarantine.
2. **Release image.** The device checks the release image before anything is written: `crux_update_counter_recovery_check()` verifies it in full, as G6 and G7 verify a candidate, and refuses it when its security counter is below M. It writes nothing. Service then programs that image into the running slot with a confirmed trailer. Use the current release, because the floor becomes that image's counter. For an unreadable copy, also repair or replace the storage.
3. **Erase.** Service erases both copies of the store.
4. **Provision and compare.** After a reset, `crux_update_counter_recovery_finish()` verifies the running image, writes its counter into both copies as provisioning does, reads both copies back, and succeeds only when each holds a value at or above M.

The two functions are private, in `src/update_agent_port.h`. The composition's service session calls them with a request that holds two separate facts: that it has authenticated the requester (the agent authenticates no one), and M, when known. Results:

| Result | Meaning | Written |
| --- | --- | --- |
| `OK` | Check: the release image may be programmed. Finish: the stored minimum read back is at or above M. | Finish only: both copies |
| `SERVICE_OR_QUARANTINE` | No M, whether or not the session is authenticated | Nothing |
| `NOT_AUTHENTICATED` | M, but no authenticated session | Nothing |
| `NOT_NEEDED` | Check: a copy of the store is valid; erasing it could only lower the floor | Nothing |
| `IMAGE` | The image does not verify or carries no security counter entry, or (check) the source holds more than the image | Nothing |
| `BELOW_MINIMUM` | The image's security counter is below M | Nothing |
| `NOT_READY` | Not started, `UNAVAILABLE`, the running image on trial (finish), or another call holds the lock | Nothing |
| `FAILED` | Finish: a copy could not be read or written, a copy that service did not erase fails its integrity check, or a copy read back is below M | Copies written before the failure |

The order matters. The image is programmed before the store is erased, so a power cut at any point leaves either the unit as service found it, or a unit that refuses every candidate below M: the running image's counter is then at least M, and without the provisioned-product option an empty or damaged store falls back to it. The suites `UpdateAgent.counter_recovery` and `UpdateAgent.counter_recovery.provisioned` test this with a cut at every write and erase of the route, the service's modelled steps included, and then run the route again. Without the provisioned-product option, once the running image verifies with a counter, the agent compares with that counter and the next confirm or staging writes both copies; for an empty store and a confirmed running image, the provisioning step writes them at once. Such a unit does not need the route to update, but service may still use it to restore the floor to M.

**Requirement on a product.** Restrict the factory or service programming access to the manufacturer, and write the procedure into the product's service documentation. A product that adds another recovery, such as a service command that resets the store, must authenticate the requester as authorised by the manufacturer, record each use as a security event, and must not lower or clear the stored minimum without that authentication.

#### Known limits of the check

Three cases leave the floor lower than the highest confirmed counter. The suite `UpdateAgent.counter` tests each one:

- **A set back inside the window between confirm and the raise** (`cut_between_confirm_and_raise: a set-back inside the window admits v6`). If the raise after `crux_update_confirm()` fails or is cut, the stored minimum stays at its earlier value until the next staging. A device that is set back to the earlier image in that window admits releases above that image again, including releases below the confirmed image's counter.
- **A wiped store after a set back** (`wiped_store_after_set_back_admits_releases`). With the store erased, the comparison value is the running image's counter, so the device admits every signed release above that image. The requirement on a counter store provider above exists to prevent the erase. With the provisioned-product option, a wiped store refuses every update instead, and provisioning refuses to rebuild it unless the image is a manufacturing build (`UpdateAgent.counter_provisioned`).
- **A factory image that was never provisioned** (`factory_confirmed_image_leaves_store_empty`). This describes the default build. An empty store stays empty until a confirm, a staging or the provisioning step writes it. Until then, a device set back to an older image admits releases above that older image. With the provisioned-product option, such a unit refuses every update instead, until a manufacturing image provisions it or the counter recovery writes it.

### Staging order

0. With G8, raise the stored minimum when it is due (above).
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
| Record | `crux_update_port_record_*` | `store()` returns true only when the record is durable. After a cut, `load()` returns the new or the previous record, never a mixture (U2). With the NVS provider, a stored record that fails its format or CRC check makes `load()` fail, so the agent starts with `record_lost`. Over record slots, a damaged slot beside a valid record reads as a torn write and `load()` returns the newest valid record, which can be older than the last stored one; with no valid record, a damaged slot makes `load()` fail. A cut in the very first store can leave such a slot, so the agent starts with `record_lost` ([below](#attempt-record-on-a-flash-area)). |
| Verify | `crux_update_port_hash_*`, `crux_update_port_signature_verify()` | SHA-256 in two independent contexts. The trusted public keys are the provider's input. |
| Progress | `crux_update_port_progress()` | Called between sector operations, for example to feed a watchdog. May call `crux_update_cancel()` only. |
| Image state | `crux/image_state.h` | The public contract and one of its providers. |
| Security counter (G8 only) | `crux_update_port_counter_load()`, `crux_update_port_counter_store()`, `crux_update_port_counter_corrupt()`, `crux_update_port_running_read()` | `load()` and `store()` take a copy, 0 or 1 (`CRUX_UPDATE_PORT_COUNTER_COPIES`). `load()` returns OK, empty, failed integrity check or unreadable for that copy. `store()` returns true only when the value is durable in that copy, never changes the other copy, and refuses a value lower than a valid one; after a cut, the copy holds the previous value, the new value or fails its integrity check. The store survives a product reset (above). `corrupt()` is the report of a store that failed its integrity check; the provider `crux_update_agent_security_events` records it as the security event `update.counter_corrupt` ([security event contract](security-event-contract.md#from-the-update-agent-port)). `running_read()` reads the running image's slot, read only. A composition without the option links none of them. |

The source is the caller's: a size and a random-access read. `crux_update_source_memory()` makes one over a buffer.

### Zephyr providers

`CONFIG_CRUX_UPDATE_AGENT` links the core with three providers (`components/update_agent/ports/zephyr`), and `CONFIG_CRUX_IMAGE_STATE` links the image state contract over MCUboot's bootutil library (`components/image_state/ports/zephyr`). Both need the mcuboot project of the `crux-boot` west group, and the agent needs PSA Crypto.

| Port | Provider | Composition input |
| --- | --- | --- |
| Slot | Flash areas on `slot0_partition` and `slot1_partition`. Sector size from the flash page layout, checked to be uniform; write block from `flash_area_align()`; the trailer area is every sector from the one that holds the swap information (`boot_swap_info_off()`) to the end. | The two partitions |
| Record | `CONFIG_CRUX_UPDATE_AGENT_RECORD_NVS`, the default: NVS on `crux_update_record_partition`, one id, the record encoded with a format version, a sequence number and a CRC-32 (`src/update_agent_record_codec.h`). Experimental, `CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH`: record slots on the same partition, for a write block that NVS refuses ([below](#attempt-record-on-a-flash-area)) | A dedicated partition (row W3): at least two erase sectors for NVS, at least four erase pages of one size for the record slots |
| Verify | PSA Crypto: SHA-256, and ECDSA P-256 over the digest after the DER signature entry is converted to raw r and s (`src/update_agent_der.h`), with each trusted key in turn (`src/update_agent_keys.h`) | `crux_update_zephyr_public_key()` and `crux_update_zephyr_standby_public_key()`: uncompressed P-256 points ([Trusted keys](#trusted-keys)) |
| Progress | none | `crux_update_port_progress()` |
| Image state | Slots through `boot_image_load_header()`, `boot_read_swap_state()` and `boot_set_next()`; boot data through `blinfo_lookup()` (`CONFIG_CRUX_IMAGE_STATE_BLINFO`) | `CONFIG_RETENTION_BOOTLOADER_INFO_OUTPUT_FUNCTION`, or the composition's own `crux_image_port_shared_data_get()` |
| Security counter, running-image read | Flash areas: the slot that the boot record names as running, bounds-checked, read only | none |
| Security counter store | Experimental, opt-in: `CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH` keeps the two copies on a flash area ([below](#counter-store-on-a-flash-area)); it is not tamper-resistant. It selects `CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE`. A composition may supply its own provider instead; the `native_sim` suite uses a RAM fake. | The partition `crux_update_counter_partition` |
| Security counter report | none: the composition supplies `crux_update_port_counter_corrupt()` and calls the provisioning step | The report provider and the manufacturing step |

`components/update_agent/ports/zephyr/update_agent_zephyr.h` declares the composition inputs. How a product obtains the public keys is open question Q3 of the proposal.

### Trusted keys

A product ships two trusted signing keys from its first release: an active key, which signs every release, and a standby key, which signs nothing until the active key is retired. The bootloader and the update agent must trust the same two keys, because a key that the bootloader does not hold cannot be added later without a new bootloader.

**Rule of the update agent.** The Zephyr verify provider checks the signature with the active key and, when present, the standby key, and accepts the image when one of them verifies it. It refuses every other key with `CRUX_UPDATE_ERR_SIGNATURE`. It checks both keys every time, so a broken standby key is found at the first update and not at the rotation that needs it. It fails closed:

| What the composition returns | Result |
| --- | --- |
| Active key and standby key, both 65 bytes | An image signed by either key verifies |
| Active key; `crux_update_zephyr_standby_public_key()` returns false | Only the active key verifies |
| `crux_update_zephyr_public_key()` returns false | Every image is refused, even with a standby key |
| A key that is returned without bytes, is not 65 bytes long, or is not a valid point (PSA Crypto does not import it) | Every image is refused, the other key's included |

The running-image check of G8 uses the same rule, so a running image signed by the standby key also verifies.

**Embedding both keys in MCUboot.** Pass both keys to sysbuild in one comma-separated list: the active key pair first, then the standby public key.

```sh
west build --sysbuild ... -- \
  -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"/abs/path/active.pem,/abs/path/standby-public.pem\"
```

- Sysbuild signs the application with the first entry only, and MCUboot embeds the public half of every entry.
- Every entry after the first must be a public-only key file of the same signature type; the MCUboot build fails otherwise.
- Keep `CONFIG_BOOT_BYPASS_KEY_MATCH` off: MCUboot's Kconfig help says the key list does not work with it, or with `CONFIG_BOOT_HW_KEY` or `CONFIG_BOOT_BUILTIN_KEY`.
- The composition returns the same two public keys, as uncompressed points, from `crux_update_zephyr_public_key()` and `crux_update_zephyr_standby_public_key()`.

**Moving to the standby key.** Sign the next release with the standby key: put the standby key pair first in the list, then the active public key, so that sysbuild signs with it. The keys that MCUboot embeds stay the same. The bootloader and the agent on devices in the field accept it with no other change. In that release, the composition may return the standby key from `crux_update_zephyr_public_key()` and false from `crux_update_zephyr_standby_public_key()`; the agent then refuses images signed by the retired key.

**Limits.**

- No revocation in the bootloader. MCUboot trusts every embedded key for the life of the bootloader. An image signed by a retired or leaked key still boots if it reaches a slot by another route, such as service programming. Removing a key needs a new bootloader, and the update agent does not update the bootloader.
- One signature per image. The agent refuses an image with two signature entries (`CRUX_UPDATE_ERR_FORMAT`), while MCUboot reads every signature entry (`image_validate.c`). Sign each release with one key only.
- One rotation only. After the move, no standby key is left; a new standby key also needs a new bootloader.
- Key selection differs. MCUboot picks the key by the key-hash entry that `imgtool sign` adds by default, and ignores a signature without a matching entry. The agent ignores that entry and tries both keys. An image that the agent accepts but whose key-hash entry is missing or wrong is staged, and MCUboot then refuses it at the next reset, so the running image stays (Inference from `image_validate.c`; no test covers it). Images from `imgtool sign` with its default key format carry the entry.
- Production keys, their custody and the reporting of a leaked key are outside this page.

### Counter store on a flash area

`update_agent_counter_flash.c` maps the partition `crux_update_counter_partition` onto the portable store in `src/update_agent_counter_store.h`. On the target the partition lies in the eMMC user area, through the `crux,flash-disk` driver, like the slots of the [eMMC boot path](boot-emmc-boot-path.md). Keep it out of every file system, settings area and factory-reset erase, as the requirement on a counter store provider above says.

**Security limit.** This store does not meet the requirement above that only trusted code may write the store. The CRC-32 detects damage, not tampering: it is not a message authentication code. Anyone who can write the eMMC user area can forge a record with any counter, erase all four slots, or restore an older image of the partition, and so lower the floor. Erasing both copies lowers the floor to the running image's verified counter, and no security event reports it, because the core reads two empty copies as a store that was never written. No store that meets the requirement has been chosen. This store protects against power cuts and accidental damage only.

**Layout.** The partition is at least four erase pages of one size. Each copy has two record slots, each at the start of its own page: copy 0 in the first two pages, copy 1 in the last two. A slot holds one record, padded with zero bytes to whole write blocks (the record area), at most 512 bytes.

**Native unit.** A torn eMMC write can leave its whole native unit indeterminate, not only the sectors it wrote. So the partition must start on a native unit and hold at least four, and each erase page must be a whole number of native units. Then no two slots share a unit. `CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH_NATIVE_UNIT` sets the unit, 4096 bytes by default, as the [trailer replay](evidence/boot-emmc/trailer-replay/README.md) models it. The build checks the partition's start and size, and the store refuses a page that is not whole native units. The value for a product's eMMC part is not verified.

**Record**, 20 bytes, little-endian:

| Bytes | Field |
| --- | --- |
| 0 to 3 | Magic `0x52544E43` (`CNTR` in byte order) |
| 4 | Format, 1 |
| 5, 6 | Copy (0 or 1) and slot (0 or 1) the record was written for |
| 7 | Reserved, 0 |
| 8 to 11 | Sequence number |
| 12 to 15 | Counter: the stored minimum |
| 16 to 19 | CRC-32/ISO-HDLC over bytes 0 to 15, as the attempt record uses |

**Reading a slot.** A slot is *valid* when its record decodes for that copy and slot and the rest of the record area is zero. It is *erased* when every byte of the record area is `0x00`, or every byte is `0xFF`. Anything else is *damaged*. Both erased patterns count because an eMMC reports its erased content per device, and Zephyr's MMC stack does not read that report. A slot that cannot be read makes the copy unreadable.

**One copy's result**, which the core then combines as the [table above](#security-counter-check-g8) says:

| Slot A | Slot B | Copy result |
| --- | --- | --- |
| Unreadable | any | `IO` |
| any | Unreadable | `IO` |
| Valid | Valid, erased or damaged | `OK`, the higher counter of the valid slots |
| Erased or damaged | Valid | `OK`, that slot's counter |
| Erased | Erased | `EMPTY` |
| Damaged | Erased or damaged | `CORRUPT` |
| Erased | Damaged | `CORRUPT` |

**Store order.** A store reads both slots of the copy and refuses when one cannot be read or the value is below the copy's value. It then picks the slot that does not hold the copy's value: the valid slot with the higher counter is kept, and between equal counters the one with the newer sequence number (serial number arithmetic). With no valid slot it picks slot 0. It erases that slot's page with `flash_area_flatten()`, writes the record with the newest valid sequence number plus 1, and reads it back; it returns true only when the read-back matches. It never touches the other slot or the other copy.

**After a power cut** at any point of a store, the record that holds the copy's value is still in its own page. So the copy reads as its previous value or the new one. A copy that had no valid record reads as `EMPTY`, `CORRUPT` or the new value. The core writes copy 0 and then copy 1, so a cut changes at most one copy.

**Stack.** A store's deepest call chain in the portable code is 1888 bytes on Host (macOS arm64, AppleClang 17, `-O2 -fstack-usage`): the store 1152, reading a copy 672, decoding a record 64 and the CRC 0. The medium's read, write and erase add their own. The figure on the target (Cortex-M7, GCC) is not measured.

### Attempt record on a flash area

Experimental, `CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH`. Zephyr NVS refuses a device whose write block is above 32 bytes (`nvs_mount()` in `subsys/kvss/nvs/nvs.c`), so it cannot keep the attempt record on an eMMC-class device with a 512-byte write block. `update_agent_record_flash.c` maps `crux_update_record_partition` onto the portable store in `src/update_agent_attempt_store.h` instead. It reuses the [counter store's](#counter-store-on-a-flash-area) layout, native-unit rule, erased patterns, erase with `flash_area_flatten()` and read-back; `CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH_NATIVE_UNIT` sets the unit. Keep the partition apart from the counter store's.

**Record**, 32 bytes, little-endian: magic `0x43525441` (`ATRC` in byte order), format 1, the copy and slot it was written for, a kind byte (1 holds an attempt, 0 records a clear), the 20-byte attempt record of `src/update_agent_record_codec.h` with its own sequence number and CRC-32 (all-zero attempt for a clear), and a CRC-32 over bytes 0 to 27.

**Load.** A slot that cannot be read fails the load. Otherwise the valid record with the newest sequence number across both copies (serial number arithmetic) decides: an attempt is returned, a clear reads as no record. With no valid record, an area whose every slot is erased has no record, and any damaged slot fails the load, so the agent starts with `record_lost`.

**Store and clear** write the newest sequence number plus 1 into copy 0 and then copy 1: in each copy, into the slot that does not hold that copy's newest valid record. Each write erases the slot's page, writes and reads back; the call returns true only when both copies hold the new record. A cut at any point leaves every other slot unchanged, so a load returns the previous or the new record.

**A cut in the very first store**, while no slot holds a valid record, leaves one of three results: every slot still erased (no record), copy 0 valid (the new record), or a damaged slot of copy 0 beside erased slots. In the last case the load fails, and the agent starts with `record_lost` and treats it as no record (TR5), as the port allows for a detected torn store. This is safe. The first store is either the TR8 record, written before the first change to the slot, so the staging slot is still as it was and the running image is unchanged; or a clear after a failure before TR8, which also means no record. The suite `UpdateAgent.attempt_store` cuts a store and a clear from an empty area at every write and erase, and torn after every byte.

**Limit.** The CRCs detect damage, not tampering. The attempt record carries no security decision.

## Update commands

Experimental, like the agent. An authenticated operator installs an image in two steps: upload the signed image by SFTP into a File service area, then run `update apply`. The commands are on the serial console and on SSH. No command resets the device; the operator restarts it by the product's own means, such as the reboot service.

Owner: `components/update_agent/management`. Public header `<crux/update_agent_cli.h>`, usage target `crux::update_agent_management`. Host: built when the update agent, the command line and the File service are built. Zephyr: `CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT`, which needs `CONFIG_CRUX_UPDATE_AGENT`, `CONFIG_CRUX_CLI_CONSOLE` and `CONFIG_CRUX_FILE_SERVICE`; off by default. A build without them contains none of this. The application adds `crux_update_agent_cli_commands()` to `crux_cli_init()`, after `crux_file_service_start()` and `crux_update_start()`.

| Command | Permission | Agent call | What the operator sees on success |
| --- | --- | --- | --- |
| `update apply <area> <file>` | `update.install` | `crux_update_begin()` over the file | The image was checked and staged, and a restart boots it on trial |
| `update status` | `update.read` | `crux_update_status_get()` | State, last result, outcome, the attempt's version and progress |
| `update confirm` | `update.install` | `crux_update_confirm()` | The running image is confirmed |
| `update acknowledge` | `update.install` | `crux_update_acknowledge()` | The outcome is cleared |
| `update cancel` | `update.install` | `crux_update_cancel()` | The running attempt stops before the test boot |

**Who checks what.** The agent checks no permission. Each command checks its permission with `crux_access_check()` before it does anything else, so `update apply` without `update.install` reads no file; Access records the denial. `update apply` then opens the file through the File service with the same session, so the File service checks that the session may read the area. Its refusal and a missing file give one answer, `refused: no such file, or the area may not be read`, so the answer does not tell what exists. The file is closed on every path.

**The image source.** `update apply` builds a `crux_update_source_t` over the File service's `read` with the caller's session, and the agent reads the file twice: once to check it, once to write it. A file that changes between the two ends as a verify failure (`failed: the staged copy does not match the checked image`), never as a request. A file larger than `SIZE_MAX` is refused.

**Threads.** `update apply` runs in the caller's session thread and holds it until the attempt ends. `update status` and `update cancel` answer from another session while it runs; `update confirm`, `update acknowledge` and a second `update apply` answer `busy`.

**Answers.** Each refusal of the agent's checks prints its own words, such as `refused: the signature is missing or not from a trusted key` or `refused: the image is not newer than the running one`, and leaves the staging slot and the attempt record unchanged. A failure after the checks prints `failed:` and the reason, and `update status` then shows state `failed` until `update acknowledge`. Before `crux_update_start()`, the state-changing commands answer `update agent not ready`, and `update status` shows state `not started`.

**Events.** `update.requested`, `update.refused`, `update.failed`, `update.cancelled` and `update.confirmed`, in [the security event contract](security-event-contract.md#from-the-update-commands). No event or log line carries a file name, an image byte or a key.

**Operator flow.** Upload by SFTP; `update apply`; restart; `update status` shows outcome `testing`; check the product; `update confirm`. If the new image does not run, or the device restarts again before `update confirm`, the bootloader reverts it, and `update status` shows outcome `reverted` or `not booted` until `update acknowledge`.

| Choice | Label | Source |
| --- | --- | --- |
| Test boot first, confirm by an explicit command, revert by the bootloader | Standard | MCUboot design (docs.mcuboot.com/design.html, read 2026-12-22): a test swap boots the image once, the application sets image-ok to make it permanent, and an unconfirmed image is reverted at the next reset. MCUmgr's image group has the same test and confirm requests. |
| The whole image is checked before the first write | Project-specific (stricter than the common practice) | Zephyr SMP group 1 (smp_group_1.html, read 2026-12-22): an upload writes each chunk as it arrives, and an optional whole-image hash match comes at the end. Here gates G1 to G8 run first. |
| Commands on the Crux command line, not MCUmgr image upload | Project-specific | Zephyr MCUmgr (mcumgr.html, read 2026-12-22) lists UART, raw UART, shell, Bluetooth, UDP, LoRaWAN and SPI transports, with no SSH, and the page describes no access control. The file arrives over SFTP, already behind Access. |
| The apply blocks the caller's session thread; no worker thread | Project-specific | The commands own no thread, stack or state; status and cancel still work from another session, because the agent allows both from any thread. Rejected alternative: a worker thread, which needs its own stack and a lifetime beyond the session. |
| One permission for every state change, a separate one to read | Project-specific | Follows the reboot and network settings commands, which check one permission with `crux_access_check()`. A monitoring role can read the state without being able to install. |

## Design choices and their sources

A CRA point in this table is an engineering mapping to Annex I of the EU Cyber Resilience Act, under the rule in [eMMC boot path, labels and CRA mapping](boot-emmc-boot-path.md#labels-and-cra-mapping).

| Choice | Label | Source |
| --- | --- | --- |
| Test boot first, confirm by the application, revert by the bootloader | Standard (not verified here) | MCUboot's design, as the [image state contract proposal](plans/image-state-contract-proposal.md) records it. Not read again for this change. |
| Strictly newer version, checked by the application before any write | Project-specific workaround for a standard requirement (not verified here) | Proposal U3 and owner decisions 4 and 5. The planning record cites RFC 9019 and MCUboot's overwrite-only downgrade prevention; neither was read for this change. |
| Anti-rollback is an application-side check only: gate G5, and with the counter option gate G8. | Project-specific (decision: an application-side check only until products may use the closed security configuration; see the [HAB status page](boot-hab-status.md#owner-decisions-on-record)) | Verified on repository source: G5 and G8 run in the agent (`src/update_agent.c`). Without the counter option it looks up only the SHA-256 and signature entries; with it, also the security counter entry (`counter_entry()`, under `CRUX_UPDATE_AGENT_COUNTER`). |
| G8: a stored minimum, and refusal of an image with a lower security counter | Standard | RFC 9124 (SUIT information model), 3.2 "Monotonic Sequence Number" and REQ.SEC.SEQUENCE, read 2026-12-07: a device rejects a sequence number smaller than the one it holds. |
| G8 refuses an image without a security counter entry | Standard | RFC 9124, 3.2: the element is required. An image without it would pass around the check. |
| The stored minimum rises only after a confirmed trial boot, to a verified counter | Documented but optional | PSA Certified Firmware Update API 1.0, 4.2.1, 4.2.5 and 4.5.4, read 2026-12-07: a trial must be accepted explicitly to become permanent, without compromising rollback prevention. No source read states the exact moment of the raise; raising at staging would block the revert. |
| The comparison value includes the running image's verified counter; a store that fails its integrity check falls back to it and is reported | Project-specific workaround | TUF specification section 5 and Uptane Standard 2.1.0 5.4.4, read 2026-12-07: errors should not leave a device unrecoverable; neither defines the handling of a damaged stored counter. Treating a damaged store as empty would reset the floor to zero. |
| A store that fails its integrity check, with no verified running counter, refuses the update (fail closed) | Project-specific | No source read covers this case. |
| An empty store, with no verified running counter, refuses the update (fail closed) | Project-specific | No source read covers this case. Provisioning writes the store before the first update, so an empty store afterwards means it was erased. |
| Recovery from an unusable store by service programming of a signed current image; any reset that a product adds is authenticated and recorded | Documented but optional | PSA Certified, "Anti-rollback explained", read 2026-12-09: rollback should be possible for recovery, but only if authorised. CRA: Annex I Part I (2)(h), the running image keeps running; Part II (2) and (7) need the store usable again before the next security update. |
| Two copies of the stored minimum, combined and repaired by the core over a per-copy port | Project-specific | Not verified against an external source. The core combines the copies, so every provider gets the same rules and the Host suite tests them. |
| The store survives a product reset and data erase; the agent has no call that clears it | Project-specific | Not verified against an external source. An erase would otherwise lower the floor to the running image's counter. |
| The provider keeps each copy integrity-checked, writable only by trusted code where the hardware allows, and holding nothing but the value | Documented but optional | PSA Certified, "Anti-rollback explained", read 2026-12-09: the record must be stored where an attacker cannot alter it. TF-M, "Rollback protection in TF-M secure boot", read 2026-12-09: a version counter survives for the device's lifetime and only trusted access may increment it. CRA: Annex I Part I (2)(f), integrity of programs and report on corruptions. (2)(m) asks that users can remove all data and settings permanently, and (2)(b) asks for a reset to the original state. Keeping the store through a factory reset is in tension with both. The engineering reading is that the stored minimum is neither user data nor a setting, and that keeping it keeps (2)(f) and (2)(c); this reading is not verified with a legal source. |
| Flash-area store: the counter copies on a dedicated partition through the flash map, in the eMMC user area through `crux,flash-disk` | Documented but optional for the flash map; project-specific for the partition in the user area | Zephyr `include/zephyr/storage/flash_map.h` at `41d10b59`, read: `flash_area_flatten()` erases, or fills where a device needs no erase; `flash_area_align()` gives the write block. The eMMC slots use the same path. *Rejected alternative:* `disk_access_*` on a block range from Kconfig, which has no devicetree partition and no erase. CRA: Annex I Part I (2)(f). |
| Each copy is a pair of record slots, each in its own erase page; a store erases and writes the slot that does not hold the copy's value, with the next sequence number, so a cut leaves that value | Documented but optional | littlefs `DESIGN.md`, "Metadata pairs", in the west workspace (revision not checked), read: two blocks, a revision count compared with sequence arithmetic, a CRC-32, and the other block erased for an update. littlefs keeps the newer block; here the copy's value is the higher counter, so the slot holding it is kept, and the sequence number only breaks ties. *Rejected alternative:* one record per copy, erased in place, which reads as empty after a cut in the erase. |
| A record area that is all `0x00` or all `0xFF` reads as erased; the medium's reported erase value is not used | Project-specific workaround | Linux v6.12 `drivers/mmc/core/mmc.c`, `mmc_decode_ext_csd()`, read: the eMMC register field `ERASED_MEM_CONT` sets the erased byte to `0x00` or `0xFF` per device. Zephyr `41d10b59` `subsys/sd`, `include/zephyr/sd` and `drivers/disk` do not read that field (searched). `crux,flash-disk` reports `0xFF` while the medium may read `0x00` ([eMMC backend prototype](boot-emmc-backend-prototype.md)), so a never-written partition would otherwise read as damaged and provisioning would fail. The eMMC standard was not read. |
| Copy 0 at the start of the partition and copy 1 at its end; each page whole native units, checked by the build and the store | Project-specific | The [trailer replay](evidence/boot-emmc/trailer-replay/README.md) models a torn write that changes other data in the same 4 KiB native unit (`torn-native`). The native unit and erase group of a product's eMMC part are not verified; the JEDEC eMMC standard was not read. |
| Read back every record after its write; the store returns true only on a match | Project-specific workaround | Read-after-write is common practice; no external source read for it. A write that lands wrong is caught before the agent counts it. |
| A private provisioning function writes the first value, only from a confirmed image | Project-specific | No source read covers provisioning. |
| Security counter entry: type `0x50`, a 4-byte value, in the protected area | Standard (MCUboot image format) for the type; project-specific for the little-endian reading | Verified on pinned source for the type: `IMAGE_TLV_SEC_CNT` in `boot/bootutil/include/bootutil/image.h` at MCUboot `d7a6b3d9` (as at `725d63c9`), restated in `src/update_agent_image.h`. The 4-byte length and the little-endian byte order are the core's reading in `counter_entry()` and are not verified against `imgtool` or bootutil. |
| Protected area at most 1024 bytes | Project-specific | The core copies it into a static buffer of that size (`TLV_AREA_MAX` in `src/update_agent.c`) during the hash pass, so G8 reads the bytes that G6 hashed. |
| Header and metadata layout: magic `0x96f3b83d`, RAM-load flag `0x20`, metadata magics `0x6907` and `0x6908`, entries of a 16-bit type and a 16-bit length, `SHA256` `0x10`, `ECDSA_SIG` `0x22` | Standard (MCUboot image format) | Verified on pinned source: MCUboot `d7a6b3d9` (the revision `west.yml` pins; the file is the same as at `725d63c9`), `boot/bootutil/include/bootutil/image.h`. Restated in `src/update_agent_image.h`, not copied. |
| The signed range is header, body and protected area | Standard | Verified on pinned source for the pure-signature path: `boot/bootutil/src/image_validate.c` at `d7a6b3d9` (the signed range as at `725d63c9`). That the SHA-256 entry covers the same range on the hashed path is Inference (the hashing function was not read). |
| The agent looks for the SHA-256 and signature entries in the unprotected area only | Project-specific | The bootloader accepts the signature entry in either area (`image_validate.c`). An image that carries it in the protected area is refused, which is the safe side. |
| Header written last, magic block last within it | Project-specific | Proposal U4. Whether a real device tears a write as the Host model assumes is Not verified. |
| Seqlock for the status snapshot, try-lock for the calls | Not verified (no external source read) | The try-lock matches `crux/image_state.h`. A seqlock over atomics is a common reader-never-blocks-writer pattern; no external source was read for it here. |
| Test request with `boot_set_next(fa, false, false)` on the inactive slot, confirm with `boot_set_next(fa, true, true)` on the running slot | Standard | Verified on pinned source: `boot/bootutil/src/bootutil_public.c` at MCUboot `d7a6b3d9`, the revert variant, built with `MCUBOOT_BOOTUTIL_LIB_FOR_REVERT`. `boot/zephyr/include/mcuboot_config/mcuboot_config.h` defines it when Zephyr selects `CONFIG_MCUBOOT_BOOTUTIL_LIB_FOR_REVERT`, which `modules/Kconfig.mcuboot` at Zephyr `41d10b59` does for RAM load with revert. Magic unset: magic, and with confirm also copy_done, then image_ok; no swap information. Magic good: with confirm, copy_done when it is unset, then image_ok when it is unset. Magic bad: an error, no write. Before `d7a6b3d9` (MCUboot commit `37dbc31b`) such an application built the swap variant, which also wrote the swap information; the provider still accepts that variant (`ports/zephyr/image_state_bootutil.c`). Zephyr's `boot_write_img_confirmed()` makes the same confirm call (`subsys/dfu/boot/mcuboot.c` at Zephyr `41d10b59`, v4.5.0). `boot_set_pending()` is not used because it always names the secondary slot. |
| Signature entry as DER `Ecdsa-Sig-Value`, converted to raw r and s for `psa_verify_hash()` | Standard | MCUboot parses this encoding: `bootutil_decode_sig()` in `boot/bootutil/include/bootutil/crypto/ecdsa.h` at `d7a6b3d9` (unchanged since `725d63c9`), read. It accepts bytes after the sequence; the agent's parser refuses them. `imgtool` at `d7a6b3d9` pads the entry with zero bytes only with `--pad-sig`, which is off by default (`scripts/imgtool/keys/ecdsa.py` and `main.py`, read), so the agent refuses a padded entry (Inference; no case uses an `imgtool` image). |
| MCUboot embeds the active and the standby public key from a comma-separated `SB_CONFIG_BOOT_SIGNATURE_KEY_FILE`; sysbuild signs the application with the first entry | Documented but optional | Verified on pinned source: the help text of `BOOT_SIGNATURE_KEY_FILE` in `boot/zephyr/Kconfig`, the key loop in `boot/zephyr/CMakeLists.txt` and `bootutil_keys[]` in `boot/zephyr/keys.c` at MCUboot `d7a6b3d9` (as at `725d63c9`); `share/sysbuild/images/bootloader/Kconfig` and `sysbuild_mcuboot_application_signature_key_file()` in `share/sysbuild/cmake/modules/sysbuild_extensions.cmake` at Zephyr `41d10b59`. The key list is a constant array built into the bootloader, so removing a key needs a new bootloader. No Crux check builds a bootloader with two keys. |
| The agent accepts a signature by the active or the standby key, checking both | Project-specific workaround | MCUboot picks the key by the key-hash entry instead (`bootutil_find_key()` in `boot/bootutil/src/bootutil_find_key.c` and `bootutil_img_validate()` in `image_validate.c` at `d7a6b3d9`, as at `725d63c9`). Trying both keys keeps the verify port unchanged. *Rejected alternative:* match the key-hash entry as MCUboot does; the core would have to parse that entry and pass it to the port. |
| Exactly two keys, through a second composition hook; the existing hook keeps its signature and meaning | Project-specific (owner decision on two trusted keys, active and standby) | *Rejected alternative:* one indexed hook for any number of keys, as MCUboot's list allows. It would rename the existing hook in every composition and invite more keys than the decision asks for. |
| A missing active key, or a key without bytes, of the wrong size or not a valid point, refuses every image; both keys are checked every time | Project-specific | No source read covers this case. A configuration error then shows at the first update test instead of being hidden by the other key until a rotation. |
| Attempt record in NVS on a dedicated partition, with its own CRC-32 | Documented but optional | Zephyr NVS (`include/zephyr/kvss/nvs.h` at `41d10b59`, read); the dedicated partition is row W3, the own CRC row U2. CRA: Annex I Part I (2)(h), recovery after a failed update; (2)(l) only in part, because the record keeps the state of one update attempt and is not a security log with a user opt-out. |
| Attempt record on record slots, the counter store's layout, for a write block above 32 bytes; NVS stays the default | Project-specific, reusing the documented-but-optional record-slot pattern of the counter store (littlefs metadata pairs, row above) | Zephyr v4.4.0 (`684c9e8f`, the workspace revision) `subsys/kvss/nvs/nvs_priv.h` and `nvs_mount()` in `nvs.c`, read: `NVS_BLOCK_SIZE` is 32 and a larger write block is refused. *Rejected alternative:* NVS on the flash simulator beside eMMC slots, as the suite's emmc configuration does; a product with only eMMC has no such device. |
| Provisioned-product option: a store with no valid copy refuses every update even when the running image verifies, and still reports a failed integrity check; default off | Project-specific (owner-approved WP2 plan, items DD6 and DD16) | NIST SP 800-193, 4.2.1.3 item 2, read: the authenticated update mechanism shall be capable of preventing unauthorized updates to an earlier authentic version with a known weakness. After provisioning, an empty store means it was erased, and falling back to the running image would let a set-back unit accept older releases. *Rejected alternative:* change the default, which would break units that were never provisioned. |
| With the provisioned-product option, provisioning writes an empty store only in an image built with the manufacturing option; any other image refuses with `COUNTER_IO` | Project-specific (approved in the pull request that added it) | No source read covers when provisioning may run. The guard is in the code that ships and needs no new port, result code or hardware state: an image without the option rebuilds an erased store only through the counter recovery, which writes only when its caller supplies a minimum M and states an authenticated session, and never below M. The guard removes the one path that needs no minimum. *Rejected alternatives:* a separate manufacturing entry point, which a field image would still link and could call; a runtime flag from the composition, which field code can set like any caller; a hardware lifecycle state, such as the PSA RoT provisioning state that RFC 9783 section 4.3.1 names (read; it defers the rules of each state to the PSA Security Model, which was not read), which needs a new port and the closed security configuration that products do not use yet. |
| Counter recovery: a minimum M from outside the unit, the release image checked against M before any write, programmed before the store is erased, then provisioned and read back against M; without M nothing is written or reset; authentication and M are separate | Project-specific rule, consistent with NIST SP 800-193 | NIST SP 800-193, read: 4.4.1 items 3 and 4 (a recovery image is verified by an authenticated update mechanism before it is restored), 4.2.1.3 item 2 (no unauthorized update to an earlier version with a known weakness) and 3.5.3 (a secure local update authorises through physical presence, apart from authentication of the image). The source of M and how a service session authenticates are the product's. |
| Write block up to 512 bytes, one eMMC sector. The provider reads the write block from the device; the core refuses one that is larger than its static 512-byte buffer or does not divide it. | Project-specific for the 512-byte bound (the core's own buffer). Standard for reading the write block from the device. | Verified on repository source: `CHUNK_SIZE` and `geometry_ok()` in `src/update_agent.c`. Zephyr's flash map gives the write alignment of a flash area through `flash_area_align()` (`include/zephyr/storage/flash_map.h` at `41d10b59`, read). CRA: Annex I Part I (2)(c), security updates can be installed on an eMMC slot. |
| Trailer area from `boot_swap_info_off()`, rounded down to a sector | Project-specific | `boot_swap_info_off()` is public in `bootutil_public.h` at `d7a6b3d9`. The trailer offsets are in `boot/bootutil/src/bootutil_misc.h`: magic at the end, then image_ok, copy_done and swap information, each `BOOT_MAX_ALIGN` lower; the swap size, encryption keys and swap status lie below the swap information. That RAM load without encryption uses none of those lower fields is Inference, not verified. `BOOT_MAX_ALIGN` comes from `CONFIG_MCUBOOT_BOOT_MAX_ALIGN` (Zephyr `modules/Kconfig.mcuboot` at `41d10b59`). If the bootloader is built with another value, its trailer fields lie elsewhere (Inference from these offsets). For the [eMMC boot path](boot-emmc-boot-path.md), `make_emmc_boot_image.py layout` compares the two built values. No check covers the NOR boot composition. |
| `CONFIG_MCUBOOT_BOOT_MAX_ALIGN=512` in the application of the eMMC boot path and in the suite's emmc configuration, the value of MCUboot's own build | Documented but optional | Zephyr `modules/Kconfig.mcuboot` at `41d10b59`, read: a settable integer whose help text offers it as an override, with the write block of the chosen `zephyr,flash` as its default. For the eMMC application that default comes from the NOR, not the slots' device. The application links bootutil because `CONFIG_RETENTION_BOOTLOADER_INFO_TYPE_MCUBOOT` selects `CONFIG_MCUBOOT_BOOTUTIL_LIB` (`subsys/retention/Kconfig.blinfo`, read). CRA: Annex I Part I (2)(c), the application can write the trailer that makes MCUboot try an update. |
| The bootloader model pads every write to the slot's write block with the erased value, and refuses a block above `BOOT_MAX_ALIGN` | Standard | MCUboot's `boot_write_trailer()` pads to `flash_area_align()` with `flash_area_erased_val()` and refuses an alignment above `BOOT_MAX_ALIGN` (`boot/bootutil/src/bootutil_public.c` at `d7a6b3d9`, read). Test code only. |
| Fuzz targets with the entry point `LLVMFuzzerTestOneInput()`, built for libFuzzer with AddressSanitizer and UndefinedBehaviorSanitizer only when `CRUX_HOST_FUZZ` is on, and replayed over their corpus in every other build | Standard | LLVM libFuzzer documentation, sections "Fuzz Target" (the target does not depend on libFuzzer), "Corpus" (a corpus serves as a regression check) and "Fuzzer Usage" (combine with the sanitizers), read. The framework's fuzz targets do the same |
| Fixed mutations of every seed in the replay, a dictionary of the image's magic numbers, and the digest and signature entries written again by the target | Documented but optional | Dictionaries: LLVM libFuzzer documentation, section "Dictionaries", read. The fixed mutations and the rewritten entries are this project's choice, so that the replay reaches every gate without libFuzzer; the same documentation names checksums as a fuzzing obstacle ("Fuzzer-friendly build mode") |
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
| `UpdateAgent.keys` | The trusted key rule over a fake check for one key: either key verifies and both are always checked, a third key is refused, a missing standby key leaves the active key alone, a missing active key or a malformed key refuses every image with no check, and a key that the check cannot use refuses every image |
| `UpdateAgent.counter` | With the counter option: G8 against the stored minimum and the running counter; missing, unprotected, duplicate and malformed entries; each store result, the fall-back and the fail-closed cases; the two copies, their combination and repair; the raise at confirm and its retry at staging, never on trial and never lower; power cuts at the store of either copy; the store unchanged by acknowledge, a lost record and a failed attempt; provisioning, including its refusal while the image is on trial and its success after a confirm in the same boot; the status fields `stored_minimum_behind` and `stored_minimum_reset` |
| `UpdateAgent.counter_store` | The flash-area store's portable part over a fake medium: the record encoding (every single-bit flip refused), the layout and the native-unit rule, every pair of slot states of a copy, both erased patterns, read, write and erase failures, a write caught by the read-back, and a power cut at every write and erase of one store and of both copies in the core's order, as landed, torn, garbled, page-garbled and lost, at write blocks of 1 and 512 and erase values `0xFF` and `0x00`. Every write and erase is also torn after every byte. The start states include a copy whose newer record holds the lower counter. After each cut the copy reads as its previous or new value, the other copy is unchanged, and a retry succeeds. The fake is not an eMMC device |
| `UpdateAgent.attempt_store` | The record-slot attempt record store over the same fake medium: the record encoding (every single-bit flip refused, a clear, the inner record), store, store, clear and store at write blocks of 1 and 512 and erase values `0xFF` and `0x00`, a damaged newest record in one or both copies, read, write and erase failures, the read-back, and a refused geometry. A store and a clear from five start states (empty, one record, two, cleared, and copies that differ after a cut) are cut at every write and erase, as landed, torn, garbled, page-garbled and lost, and torn after every byte. After each cut the load returns the previous or the new record, or fails only where no valid record existed before; a retry succeeds. The fake is not an eMMC device |
| `UpdateAgent.counter_provisioned`, `UpdateAgent.counter_provisioned.manufacturing` | With the provisioned-product option, without and with the manufacturing option: an empty store and a store with no valid copy and a damaged one refuse with `COUNTER_IO` and no write, even when the running image verifies, the damaged one with one report per boot; without the manufacturing option, provisioning refuses an empty store with `COUNTER_IO` and no write, also when the running image has no counter, and still repairs an empty copy beside a valid one; with it, provisioning writes an empty store, after which an update stages; a damaged store still refuses provisioning; the raise after confirm writes nothing to an empty or damaged store; a valid copy beside an empty or damaged one works and is repaired; `crux_update_start()` reads nothing |
| `UpdateAgent.counter_recovery`, `UpdateAgent.counter_recovery.provisioned`, `UpdateAgent.counter_recovery.manufacturing` | The counter recovery, with the counter option, with the provisioned-product option, and with the manufacturing option added. (a) With M, the stored minimum becomes the release image's counter and is at or above M, also for a counter equal to M and an empty store. (b) A release image below M is refused before any write, and the finish refuses a running image below M. (c) Without M the route writes nothing, resets nothing and reports `SERVICE_OR_QUARANTINE`. (d) An authenticated session without M writes nothing either; M without an authenticated session is refused. (e) A cut at every write and erase of the route, the service's modelled steps (programming, erasing each copy) and the device's provisioning writes, as landed, torn and lost: afterwards the unit is as service found it, or holds no valid copy below M and refuses a candidate below M; the route then runs again to the release image's counter. Also: a valid store is not reset, an unverified image or one without a counter or with extra bytes is refused, a copy that was not erased fails the finish, a failed write is retried. The service tool's steps are modelled in the test, not Crux code |
| `UpdateAgent.security_events` | The corrupt-store provider against the recording fake of the security event contract: one `update.counter_corrupt` record, `FAILED`, subject `recovered` or `refused`, no user or channel |
| `UpdateAgent.counter_off` | Without the option: no counter port is called, an image without an entry, with a lower counter or with a larger protected area is accepted as before, and both status fields stay false |
| `UpdateAgent.power_cut.counter_on`, `UpdateAgent.power_cut_replay.<geometry>.counter_on` | The power-cut suites above, repeated with the counter option |
| `UpdateAgent.fuzz_image`, `UpdateAgent.fuzz_image_counter_on`, `UpdateAgent.fuzz_signature`, `UpdateAgent.fuzz_seeds` | The fuzz targets of `tests/update_agent/fuzz/`, run without libFuzzer over their seed corpus and fixed mutations of every seed. A candidate image through `crux_update_begin()`, as it is and with its digest and signature entries written again: the result is success or a TR6 refusal; a refusal makes no medium operation; an accepted image is well formed by a separate reference walk and is staged whole. The metadata lookup agrees with that reference walk on any area. The DER conversion accepts only the minimal encoding of non-zero r and s. The seed corpus is what the test image builder makes |

The fakes are not real facilities. The digest is not SHA-256 and the signature is not ECDSA: they stand in for the verify port. The bootloader is the image state contract's hand model, not MCUboot. A pass shows that the agent follows its own tables over these fakes, and nothing more.

**The `native_sim` suite** (`tests/update_agent/zephyr`, run by `scripts/test-update-agent-native.sh`) runs the agent over the Zephyr providers, MCUboot's bootutil library and TF-PSA-Crypto, with images signed by keys generated at run time. Its default configuration keeps the slots on the flash simulator and the attempt record in NVS; the emmc, record_flash and emmc_counter_store configurations below move them. It covers a confirmed test boot, a revert, refusals that leave the staging slot untouched (an untrusted key, the standby key when the composition has none, and every image when the standby key is of the wrong size or not a valid point; then an image signed by the standby key boots on trial), the version rule against the model's transcription of MCUboot's `boot_compare_version()` (image state case V2), the NVS record with a cut at every byte of a store and a clear, a corrupt record that starts the agent with `record_lost`, and power cuts at sampled operations of a whole attempt followed by recovery. Between two boots a hand model of the bootloader applies the rules of the Host double; it is not MCUboot's loader and does not validate images. The suite supplies the boot data itself. **Result:** every case passed on `native_sim/native/64` in the CI check `update-agent-native-sim` of the `psa-crypto` job. The [evidence record](evidence/update-agent/package-results.md) gives the revision, the run and the mapping to the criteria of #297 for the first six cases. The corrupt-record case passed with them, 7 of 7, at `fcbedf9c` in [run 46834361115](https://github.com/wonny-labs/crux/actions/runs/46834361115). This is software evidence only ([ADR-0005](decisions/0005-native-sim-test-watchdog-for-system-consumers.md)). It shows nothing about a board or a real bootloader.

A second configuration of the suite, `crux.update_agent.native.tf_psa_crypto.counter`, turns on `CONFIG_CRUX_UPDATE_AGENT_COUNTER` with a RAM fake of the counter store (`src/counter_store.c`). It runs the seven cases above with a counter entry in every image, and five more: a lower counter refused, the entry read from the signed protected area, the raise at confirm, the running image verified through the flash provider's running-image read (signed by the active or the standby key), and provisioning. Its result is recorded in the pull request that adds it.

**The suite's emmc configuration** (`emmc.overlay` and `emmc.conf` in the same directory) puts both slots on the eMMC model through the `crux,flash-disk` driver, at a write block of 512 and 4 KiB pages, and keeps the NVS record on the flash simulator, because NVS refuses a write block above 32 bytes. It sets `CONFIG_MCUBOOT_BOOT_MAX_ALIGN=512`: without that, bootutil refuses every trailer flag write. It runs the default configuration's cases except the power cuts, which freeze only the flash simulator, and adds a case for the 512-byte write block, the trailer alignment and the staged header block. **Result:** see the CI evidence in [#741](https://github.com/wonny-labs/crux/pull/741). Software evidence only: the eMMC model is not a device, and a torn eMMC sector is not modelled here.

**The suite's record_flash configuration** (`crux.update_agent.native.tf_psa_crypto.record_flash`, `record_flash.overlay`) runs the seven cases of the default configuration with the record-slot provider (`CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH`) in place of NVS, on a record partition of four 4 KiB pages of the flash simulator. The record case cuts a store and a clear at every byte; the corrupt-record case writes bytes that do not decode into the first record slot; the power-cut case also cuts the very first record store of an attempt. **Result:** recorded in the pull request that adds it. Software evidence only: the flash simulator's write block is 1, not an eMMC sector.

**The suite's emmc_counter_store configuration** (`crux.update_agent.native.tf_psa_crypto.emmc_counter_store`, `emmc_counter_store.overlay` and `emmc_counter_store.conf`) keeps all of the agent's storage on the eMMC model: the slots as in the emmc configuration, then the counter store through its flash-area provider (`CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH`, in place of the RAM fake), then the attempt record on record slots, then a data partition with LittleFS and Zephyr's Settings File backend. It runs the emmc configuration's cases with the five counter cases, except the record cut case, because the cut freezes only the flash simulator. Four cases check the [requirement on a counter store provider](#security-counter-check-g8): a settings erase as a [factory reset](management-in-a-product.md#factory-reset) does it, a format of the data partition, and an erase of the whole data partition each leave every byte of the counter partition unchanged, read as it would survive a power cut, and the agent still refuses an image whose counter is below the stored minimum and above the running image's counter. The fourth case is the control: an erase of the counter partition itself changes those bytes, and the agent then accepts that image. **Result:** recorded in the pull request that adds it. Software evidence only: the layout is the suite's, and Crux's [eMMC file composition](emmc-reliance-composition.md) uses Reliance Edge, which this configuration does not run. That composition keeps the volume off the counter partition only through `CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET` and `CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT`; at their defaults the volume is the whole disk, so the counter partition lies inside it.

**Not verified:**

- The Zephyr providers on a board target: no check builds them for any board, and none ran on one.
- Power cuts at the operations that the suite does not sample.
- Staging over a 512-byte write block on a real eMMC device: the emmc and emmc_counter_store configurations stage on the eMMC model through the `crux,flash-disk` driver, and the model is not a device.
- PSA verification with known-answer vectors: no such case exists. The suite signs with keys generated at run time.
- The boot data through `blinfo_lookup()` (`image_state_blinfo.c`): compiled by `update-agent-header-privacy`, never run. The suite sets `CONFIG_CRUX_IMAGE_STATE_BLINFO=n`, and no bootloader runs on `native_sim`.
- An image signed by `imgtool`: the suite builds and signs its own images, the security counter entry included.
- MCUboot with two embedded keys: no check builds or boots such a bootloader, and the suite's images carry no key-hash entry.
- The flash-area counter store on Zephyr beyond the suite's emmc_counter_store configuration (above): no board composition has the partition `crux_update_counter_partition`, and no cut interrupts the provider on Zephyr; the Host suite `UpdateAgent.counter_store` cuts the portable store. How a real eMMC tears a write, and whether its native unit and erase group match the layout, is not tested. The store does not resist an attacker who can write the eMMC user area ([security limit](#counter-store-on-a-flash-area)).
- A settings erase, a format or a factory reset through Crux's own compositions (the Reliance Edge volume, the credential erase): the emmc_counter_store configuration runs LittleFS and Zephyr's Settings File backend on a partition of its own.
- The record-slot attempt record provider (`CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH`) on Zephyr beyond the suite's record_flash and emmc_counter_store configurations (above): no board composition uses it, and no cut interrupts it on the eMMC model. How a real eMMC tears a write is not tested.
- The provisioned-product option, the manufacturing option and the counter recovery on Zephyr: no `native_sim` configuration runs them, and no Zephyr build turns on either option. The source of M, the authentication of a service session and the service tool's programming and erase steps are the product's and are not tested here.
- The running-image verification of G8 reports no progress, so a watchdog is not fed during it.
- NVS garbage collection under a cut.
- Coverage-guided fuzzing of the image parser: the libFuzzer build (`CRUX_HOST_FUZZ`) has no CI check, so only the fixed mutations of the replay run in a check. The running image that G8 parses is the test composition's own image and is not fuzzed.
- Board items (section U7 of the proposal): the real bootloader's select, erase and validation; how a real device tears a header, magic or flag write; erase durations and watchdog behaviour; any board or power-fixture case.
