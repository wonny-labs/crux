# Update agent contract

For integrators and reviewers of `components/update_agent`. It says what the agent does, what the core needs from a composition, and what is verified.

The header carries `Status: Experimental` (row W4 of the [update agent design proposal](plans/update-agent-design-proposal.md)); what that tier means for your code, and what is verified, is in the [readiness table](component-readiness.md#readiness-table). The agent has a portable core with Host fakes (pull request 2 of the U8 work package), and Zephyr providers with a `native_sim` suite (pull request 3). The CI check `update-agent-native-sim` builds the providers and runs the suite on `native_sim`, with a model in place of the bootloader; the build-only check `update-agent-header-privacy` keeps the bootutil and private headers off the exported include paths and compiles the boot data reader over `blinfo_lookup()` ([result](#what-is-verified-and-by-what)). The check `update-image-native-sim` runs the agent with its commands in a framework image, and `update-image-board-build` builds such an image for the RT1060-EVKB. There is no board or power-fixture result.

Owner: `components/update_agent`. Public header `<crux/update_agent.h>`, usage target `crux::update_agent`, build option `CRUX_BUILD_UPDATE_AGENT` (needs `CRUX_BUILD_IMAGE_STATE`). The header includes `<stdbool.h>`, `<stddef.h>`, `<stdint.h>` and `<crux/image_state.h>` only. The experimental security counter check (gate G8, [below](#security-counter-check-g8)) is off by default: build option `CRUX_UPDATE_AGENT_COUNTER` on the Host, `CONFIG_CRUX_UPDATE_AGENT_COUNTER` on Zephyr. A second public header, `<crux/update_agent_service.h>` with the usage target `crux::update_agent_service`, holds the provisioning and recovery of the counter store, for manufacturing and service images only ([Service functions](#service-functions)). A third, `<crux/update_agent_key_port.h>` with the usage target `crux::update_agent_key_port`, declares the two functions that a product writes on Zephyr ([What a product supplies](#what-a-product-supplies)).

## What it does

One attempt at a time, on the caller's thread. The agent never resets the device and never makes a permanent request.

| Call | Rows | What it does |
| --- | --- | --- |
| `crux_update_start()` | TR1 to TR5 | Starts the [image state contract](image-state-contract.md), loads the attempt record and classifies the outcome. Writes nothing. A failed contract start leaves the agent `UNAVAILABLE`. |
| `crux_update_begin()` | TR6 to TR13, TR16, TR17, TR19 | Checks the whole image, then stages it in the inactive slot and asks for a test boot. |
| `crux_update_cancel()` | TR16, TR19 | Stops the attempt that runs when the call takes effect, between two sector operations and before the request. It never affects an attempt that begins after the call returns. |
| `crux_update_confirm()` | TR14 | Confirms the running image on trial. With G8, then raises the stored minimum, best effort. |
| `crux_update_acknowledge()` | TR15 | Clears the attempt record after an outcome or a failure. |
| `crux_update_previous_verify()` | | On trial: checks the content of the previous image ([Before a return to the previous image](#before-a-return-to-the-previous-image)). |
| `crux_update_status_get()` | | A consistent snapshot, readable from another thread during an attempt. |
| `crux_update_reset_prepare()`, `crux_update_reset_abandon()` | | Reserve the agent for a restart, and give it back ([Restart during an update](#restart-during-an-update)). |

The states, events and transitions are the table in section U1 of the proposal. The power-interruption cases are the table in section U5.

### Restart during an update

Code that resets the device calls `crux_update_reset_prepare()` right before the reset. The call takes the agent's lock without waiting and keeps it.

| Result | Meaning | What the caller does |
| --- | --- | --- |
| `CRUX_UPDATE_OK` | No call of the agent runs, and none can start | Reset. If the reset does not happen, call `crux_update_reset_abandon()`, from any thread |
| `CRUX_UPDATE_ERR_BUSY` | An attempt, a confirm, an acknowledge, a check of the previous image or a service function runs, or a restart has already reserved the agent | Do not reset, and try later |

- While the agent is reserved, a new begin, confirm, acknowledge, start or provisioning returns `BUSY`, and the recovery functions return `NOT_READY`. The status and the cancel still work.
- The call does not judge the update. In `TESTING` a reset ends the trial, and in `WAITING_RESET` it starts one. The caller reads the state and decides.
- `crux_update_reset_abandon()` gives back any reservation, whoever made it. So only one piece of code in an image reserves the agent. In a framework image that is [the framework](framework/capabilities.md#update-commands).
- An attempt that hangs in the storage never gives the lock back. A caller that resets the device in spite of `BUSY` cuts the attempt as a power loss does, and the staging order below covers that. A reset during a confirm can leave the stored minimum at its old value ([Known limits](#known-limits-of-the-check)). The [progress reports](#progress) show whether an attempt still moves.

### Before a return to the previous image

The state of a slot comes from the trailer and the image header. It does not show damage in the rest of the image. Code that resets the device on purpose, so that the bootloader returns to the previous image, first calls `crux_update_previous_verify()`. In a framework image that is [the health check of a new image](framework/capabilities.md#health-check-of-a-new-image).

The function reads the whole image in the inactive slot and checks the SHA-256 (G6) and the signature (G7) with the agent's trusted keys, as for a candidate. It writes nothing and works in `TESTING` only. It does not read the state of the slot. Each call reads the image again.

The health check of a new image checks the previous image at most twice in a boot. After a first `CRUX_UPDATE_ERR_VERIFY` it neither resets nor confirms, and it repeats the check about 10 s after the first check started. The second result is final.

| Result | Meaning |
| --- | --- |
| `CRUX_UPDATE_OK` | The image verifies |
| `CRUX_UPDATE_ERR_VERIFY` | It does not verify, or it cannot be read. Do not reset for a return on this result |
| `CRUX_UPDATE_ERR_BUSY` | Another call of the agent runs. Nothing is known about the image |

What MCUboot checks when it starts that image can differ (read in `loader.c` and `image_validate.c` at the pinned revision):

| Check | Agent | MCUboot |
| --- | --- | --- |
| SHA-256 and signature | Yes | Yes |
| Key-hash entry (`0x01`) | One entry of 32 bytes before the signature entry, with the SHA-256 of the key that made the signature | The entry before the signature entry selects the key. Without a match MCUboot skips the signature and refuses the image |
| Keys | The keys that the running image trusts | The keys embedded in the bootloader. An image signed with a key that only the bootloader trusts is refused here |
| Security counter | Not checked | Only with its own rollback protection, which this agent does not use |
| Load address and trailer | Not checked | Yes. The digest covers the load address, and the slot's state covers the trailer |

*Label: project-specific.* MCUboot verifies an image when it starts it (`loader.c`). This check comes earlier, before the reset.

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
| G7 | The ECDSA signature entry verifies over that digest with a trusted key: the active or the standby key ([Trusted keys](#trusted-keys)). Required (W5). The unprotected area holds exactly one key-hash entry (`0x01`), of 32 bytes and before the signature entry, with the SHA-256 of that key. | `CRUX_UPDATE_ERR_SIGNATURE` |
| G8 | Only with the counter option. The protected area holds exactly one security counter entry of 4 bytes, and its value is at least the comparison value below. The protected area is at most 1024 bytes. | `CRUX_UPDATE_ERR_COUNTER` for a missing entry or a lower value; `FORMAT` for a duplicate or malformed entry or a larger area; `CRUX_UPDATE_ERR_COUNTER_IO` when the stored minimum cannot be used |

### Security counter check (G8)

In a default build rollback protection is not enabled and the update agent reads no security counter.

The comparison value is the higher of the stored minimum and the counter of the running image. The agent uses the running image's counter only after it has verified that image in full, as G6 and G7 verify a candidate, but without the key-hash entry. `crux_update_start()` reads nothing for G8; with the counter option, `crux_update_begin()` reads the store and the running image before G1.

The store keeps the stored minimum in two independent copies. The agent combines them as the first column of the table says, and uses the higher valid copy.

| Stored minimum (both copies) | Running image verified, with a counter | Running image not verified, or without a counter |
| --- | --- | --- |
| At least one copy valid | Compare with the higher of the valid copy and the running counter | Compare with the valid copy |
| Both copies empty (never written) | Compare with the running counter | Refuse with `COUNTER_IO` (fail closed) |
| No copy valid, and one fails its integrity check | Compare with the running counter, and report through `counter_corrupt(true, value)` once per boot | Refuse with `COUNTER_IO`, and report through `counter_corrupt(false, 0)` (fail closed) |
| A copy cannot be read | Refuse with `COUNTER_IO`, and report through `counter_unreadable()` once per boot | The same |

An unreadable copy refuses even when the other copy is valid, because it may hold the higher value. The raise after `crux_update_confirm()` reports it too, and writes nothing. The service functions report neither a damaged nor an unreadable store: their caller gets the result.

**Provisioned products.** A product whose manufacturing provisions the store builds the agent with the option `CRUX_UPDATE_AGENT_COUNTER_PROVISIONED` (Host CMake) or `CONFIG_CRUX_UPDATE_AGENT_COUNTER_PROVISIONED` (Zephyr). It needs the counter option and is off by default; without it, the table above applies unchanged. With it, two rows change, whether or not the running image verifies:

| Stored minimum (both copies) | With the provisioned-product option |
| --- | --- |
| Both copies empty | Refuse with `COUNTER_IO`. No report. |
| No copy valid, and one fails its integrity check | Refuse with `COUNTER_IO`, and report `counter_corrupt(false, 0)` once per boot through the [security counter report](#zephyr-providers). `stored_minimum_reset` stays false. |

The raise after `crux_update_confirm()` then writes nothing to such a store, so the agent never rebuilds it from the running image. `crux_update_counter_provision()` also refuses an empty store with `COUNTER_IO` and writes nothing, whether or not the running image verifies, because it would set the floor from the running image with no minimum and no authentication. Only the manufacturing image of the product, built with the option `CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING` (Host CMake) or `CONFIG_CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING` (Zephyr), provisions an empty store. Any other image writes an emptied store only through the [counter recovery](#recovery-from-an-unusable-store), which writes a store that service has erased, against a minimum from outside the unit. The manufacturing option needs the provisioned-product option and the [service option](#service-functions), and changes nothing else. A copy that is empty or damaged beside a valid copy is still repaired as below, by provisioning too. `crux_update_start()` still reads nothing for G8.

**Requirement on a provisioned product.** Build the manufacturing image with the manufacturing option, and every image that ships to the field without it. A field image built with the option provisions an erased store again, as a product without the provisioned-product option does. Why a build option: [Design choices](#design-choices-and-their-sources).

Both copies rise to the target: the higher of the valid copies and the running image's verified counter, or the running image's counter alone when no copy is valid. The agent never writes a copy below a valid copy. A copy that is damaged, empty or lower than the other is repaired at the same points, so a refusal still writes nothing:

- after `crux_update_confirm()` succeeds, best effort; a failure is retried at the next staging;
- at staging, before TR8. A failed write fails the attempt: the state is `FAILED`, the last result is `COUNTER_IO`, no attempt record is written and the slot is not changed. A copy written before the failure keeps the new value.

The agent writes the copies in order and stops at the first failure, so a cut between them leaves one copy at the new value. A cut that tears the write of copy 0 over an empty store can leave copy 0 failing its integrity check beside an empty copy 1; the next load reads that as a damaged store, as the table above says, and reports it through the [security counter report](#zephyr-providers). An image on trial does not raise the store, so a revert stays possible.

Provisioning writes the first value: the [service function](#service-functions) `crux_update_counter_provision()` stores the counter of the confirmed, verified running image in both copies. The first minimum is therefore the counter of the image that runs at that moment: give a manufacturing image a security counter that is not above the one of the first release, or the unit refuses that release. It refuses with `CRUX_UPDATE_ERR_NOT_READY` before a successful start, `NOT_CONFIRMED` while that image is on trial or unconfirmed, `COUNTER` when it does not verify or has no counter, `COUNTER_IO` when a copy cannot be read or written or no copy is valid and one fails its integrity check, and `BUSY` during another call. With the provisioned-product option it also refuses an empty store with `COUNTER_IO`, except in a manufacturing image (above). It never lowers a copy. An image confirmed by `crux_update_confirm()` counts as confirmed at once, without a reboot.

Two status fields report the store. Both are false when the option is not built in.

| Field | True when |
| --- | --- |
| `stored_minimum_behind` | At the last load of this boot (begin, confirm, provisioning or the recovery finish, whose read-back does not count), no copy was valid or the higher valid copy was below the verified running counter: a raise is still due. A successful write clears it. False when no verified running counter exists, because there is nothing to compare, and before the first load. |
| `stored_minimum_reset` | Since this boot, no copy was valid, one failed its integrity check, and the comparison value fell back to the verified running counter. A new boot clears it. |

The agent has no call that clears the store, and acknowledging an outcome, a lost attempt record and a failed attempt leave it unchanged.

**Requirement on a counter store provider.** Keep each copy with its own integrity check, apart from the attempt record, on storage that an update, a reset, a [factory reset](management-in-a-product.md#factory-reset), a settings erase and a file system format do not touch; where the hardware allows, only trusted code may write it. Store only the value and its integrity data: no personal data, identifier or setting. Reason: an erased or writable store lowers the floor to the running image's counter, so a device that was set back accepts every signed release above that image again; holding nothing else keeps the store outside the user data and settings that a factory reset must remove (CRA reasoning in [Design choices](#design-choices-and-their-sources)). *Rejected alternative:* erase the store with the other product data at a factory reset.

#### Recovery from an unusable store

The store is unusable when a copy cannot be read, or when no copy is valid (both empty, or failed integrity checks) and the running image does not verify or has no security counter entry. With the provisioned-product option, a store with no valid copy is unusable whatever the running image. Then the device fails closed, as the tables above say:

- `crux_update_begin()` refuses with `CRUX_UPDATE_ERR_COUNTER_IO` before it reads the candidate. It writes nothing, and the agent state, the slot, the attempt record and the store stay unchanged. A failed integrity check is also reported through the [security counter report](#zephyr-providers).
- The running image keeps running. Only updates are refused, until the store is usable again.
- The raise after `crux_update_confirm()` writes nothing, and `crux_update_counter_provision()` refuses: `COUNTER_IO` for an unreadable copy or a failed integrity check, `COUNTER` for an empty store without a verified running counter. With the provisioned-product option it refuses every empty store with `COUNTER_IO`, except in a manufacturing image.

Crux has no reset or clear call, local or remote. The recovery that it supports is service work through the product's factory or service programming access. It never sets the floor below a minimum that service establishes outside the unit:

1. **Minimum.** Service establishes M, the lowest security counter the unit may accept, from evidence outside the unit, such as the manufacturer's record of the highest release confirmed on it. An authenticated service session alone does not supply M. The erase in step 3 discards what the store holds, so M must cover any value that either copy may still hold; when one copy is unreadable, the check in step 2 does not compare the image with the other. Without M, service writes nothing (no store copy, no slot, no image), resets nothing, and the unit goes to service recovery with such evidence, or to quarantine.
2. **Release image.** The device checks the release image before anything is written: `crux_update_counter_recovery_check()` verifies its digest and signature, as G6 and G7 verify a candidate, but not its key-hash entry, and refuses it when its security counter is below M. It writes nothing. It does not check that the image is built for this unit: service must ensure the header size (G1), the load address (G2), that the image fits the slot (G4) and that it carries a key-hash entry that MCUboot accepts (`imgtool sign` writes it by default). Service then programs that image into the running slot with a confirmed trailer. Use the current release, because the floor becomes that image's counter. For an unreadable copy, also repair or replace the storage.
3. **Erase.** Service erases both copies of the store.
4. **Provision and compare.** After a reset, `crux_update_counter_recovery_finish()` verifies the running image, writes the store as provisioning does, reads both copies back, and succeeds only when each holds at least the value that the store should now hold: the higher of the valid copies found and the running image's counter. That value is at or above M, because the running image's counter is compared with M before the write.

The two functions are [service functions](#service-functions). The composition's service session calls them with a request that holds two separate facts: that it has authenticated the requester (the agent authenticates no one), and M, when known. Any result other than `OK` is a failure, also a value that this table does not name:

| Result | Meaning | Written |
| --- | --- | --- |
| `OK` | Check: the release image may be programmed. Finish: each copy read back holds at least the value that the store should now hold ([step 4](#recovery-from-an-unusable-store)), itself at or above M. | Finish only: each copy that did not already hold that value, so none when both did |
| `SERVICE_OR_QUARANTINE` | No M, whether or not the session is authenticated | Nothing |
| `NOT_AUTHENTICATED` | M, but no authenticated session | Nothing |
| `NOT_NEEDED` | Check: every copy can be read and at least one is valid; erasing the store could only lower the floor. With an unreadable copy the check goes on, whatever the other copy holds, and M decides | Nothing |
| `IMAGE` | The image cannot be read, does not verify or carries no valid security counter entry, or (check) the source holds more than the image. A source that is NULL, has a NULL `read` or holds 4 GiB or more also gives this result | Nothing |
| `BELOW_MINIMUM` | The image's security counter is below M | Nothing |
| `NOT_READY` | One of four causes: not started or `UNAVAILABLE`; another call holds the lock; the running image on trial or unconfirmed (finish); a NULL `stored` (finish). Only the lock is worth a retry | Nothing |
| `FAILED` | Finish: a copy could not be read or written, no copy is valid and one that service did not erase fails its integrity check, or a copy read back is not valid or is below the value that the store should now hold | Copies written before the failure |

The order matters. The image is programmed before the store is erased, so a power cut at any point leaves either the unit as service found it, or a unit that refuses every candidate below M: the running image's counter is then at least M, and without the provisioned-product option an empty or damaged store falls back to it. The suites `UpdateAgent.counter_recovery` and `UpdateAgent.counter_recovery.provisioned` test this with a cut at every write and erase of the route, the service's modelled steps included, and then run the route again. Without the provisioned-product option, once the running image verifies with a counter, the agent compares with that counter and the next confirm or staging writes both copies; for an empty store and a confirmed running image, the provisioning step writes them at once. Such a unit does not need the route to update, but service may still use it to restore the floor to M.

**Requirement on a product.** Restrict the factory or service programming access to the manufacturer, and write the procedure into the product's service documentation. A product that adds another recovery, such as a service command that resets the store, must authenticate the requester as authorised by the manufacturer, record each use as a security event, and must not lower or clear the stored minimum without that authentication.

#### Service functions

`<crux/update_agent_service.h>` (Experimental) declares the three functions that provision and recover the counter store. An agent has them only when it is built with the service option, which is off by default.

| | Host CMake | Zephyr |
| --- | --- | --- |
| Option | `CRUX_UPDATE_AGENT_SERVICE` | `CONFIG_CRUX_UPDATE_AGENT_SERVICE` |
| Needs | `CRUX_UPDATE_AGENT_COUNTER` | `CONFIG_CRUX_UPDATE_AGENT_COUNTER` |
| Needed by | `CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING` | `CONFIG_CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING` |

The configuration stops with an error when one of these needs is not met. One case escapes it on Zephyr: the manufacturing option also needs `CONFIG_CRUX_UPDATE_AGENT_COUNTER_PROVISIONED`, and without that Kconfig drops it with a warning only. The image then behaves as one without the provisioned-product option: an update falls back to the running image's counter when no copy is valid. Kconfig drops the provisioned-product option in a field image in the same way when the counter check is missing. So configure manufacturing and field images with `-DKCONFIG_WARNING_AS_ERROR=y`, which makes every Kconfig warning an error. On the Host this case stops the configuration too.

To call the functions, link `crux::update_agent_service`; it brings `crux::update_agent` with it. The target exists only with the option, and the header does not compile without the target.

| Image | Service option | Manufacturing option | Calls |
| --- | --- | --- | --- |
| Field image | Off | Off | None: the functions are not in the image |
| Manufacturing image | On | On for a [provisioned product](#security-counter-check-g8) | `crux_update_counter_provision()`, once, after the factory image is programmed and confirmed and after `crux_update_start()` |
| Service image | On | Off | `crux_update_counter_recovery_check()` and `crux_update_counter_recovery_finish()`, in the [recovery procedure](#recovery-from-an-unusable-store) |

**Who may call them.** Only the product's manufacturing step or its authenticated service session. Never call them for a remote command that the product has not authorised.

**What they do not check.** The product is responsible for each of these:

- They authenticate no one. The recovery functions take `authenticated` and the minimum M from the request as given.
- `crux_update_counter_provision()` takes no minimum from outside the unit. It stores the running image's counter.
- The recovery check does not tell whether the release image is built for this unit ([step 2](#recovery-from-an-unusable-store)).
- They record no security event. The product records each use.

**Execution.** Thread context only. They run on the caller's thread and share the agent's lock: during another call, provisioning returns `BUSY` and the recovery functions return `NOT_READY`. They read and verify a whole image, and [report progress](#progress) meanwhile.

#### Known limits of the check

Three cases leave the floor lower than the highest confirmed counter. The suite `UpdateAgent.counter` tests each one:

- **A set back inside the window between confirm and the raise** (`cut_between_confirm_and_raise: a set-back inside the window admits v6`). If the raise after `crux_update_confirm()` fails or is cut, the stored minimum stays at its earlier value until the next staging. A device that is set back to the earlier image in that window admits releases above that image again, including releases below the confirmed image's counter.
- **A wiped store after a set back** (`wiped_store_after_set_back_admits_releases`). With the store erased, the comparison value is the running image's counter, so the device admits every signed release above that image. The requirement on a counter store provider above exists to prevent the erase. With the provisioned-product option, a wiped store refuses every update instead, and provisioning refuses to rebuild it unless the image is a manufacturing build (`UpdateAgent.counter_provisioned`).
- **A factory image that was never provisioned** (`factory_confirmed_image_leaves_store_empty`). This applies with the counter option; in a default build rollback protection is not enabled and the update agent reads no security counter. An empty store stays empty until a confirm, a staging or the provisioning step writes it. Until then, a device set back to an older image admits releases above that older image. With the provisioned-product option, such a unit refuses every update instead, until a manufacturing image provisions it or the counter recovery writes it.

#### MCUboot's own check

Experimental, `CONFIG_CRUX_BOOT_COUNTER_FROM_AGENT_STORE` in the MCUboot image, off by default. G8 covers the update path only: an older signed image that arrives another way, by serial recovery or a debug probe, starts. With this option MCUboot itself refuses to start an image whose security counter is below the stored minimum.

**When to turn it on.** A product that ships MCUboot serial recovery must turn it on, because serial recovery writes an image without the agent's checks. For any other product it is a choice, with this cost: after an update that raises the stored minimum, MCUboot refuses the previous image, so it is no reserve if the new image is damaged later.

**What the MCUboot image needs.** The build stops when one of these options is wrong:

- `CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION=y`, without `CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION_LOCK`.
- One updateable image.
- `CONFIG_BOOT_VALIDATE_SLOT0=y`, MCUboot's default. Without it MCUboot can start the image in slot 0 without checking its counter.
- `CONFIG_MCUBOOT_USE_TLV_ALLOW_LIST=y`, MCUboot's default. Without it MCUboot accepts a counter entry outside the signed part of the image, so anyone can add one to an image that was signed without a counter.

The build cannot compare the MCUboot image with the application. The product makes sure that these are equal in both:

- The place and size of `crux_update_counter_partition`, and the native unit.
- The erase page of the flash device: `erase-block-size` of the `crux,flash-disk` node that holds the partition, or `CONFIG_SPI_NOR_FLASH_LAYOUT_PAGE_SIZE` on SPI NOR flash. The [places of the records](#counter-store-on-a-flash-area) depend on it. With another page MCUboot looks in the wrong places and can use a lower minimum or none, even without a warning.

Every image needs a security counter entry; MCUboot refuses an image without one. The images must be signed: with `CONFIG_BOOT_SIGNATURE_TYPE_NONE` anyone can change the counter in an image, and the check catches mistakes only. The build does not refuse that setting.

**Behaviour:**

- MCUboot only reads the store. The agent raises the stored minimum after the confirm, so an image on trial can still be taken back.
- The higher valid copy counts, and one valid copy is enough, also when the other cannot be read. The agent refuses an update in that case; MCUboot starts, because a unit that does not start cannot be repaired by an update.
- Without a valid copy the minimum is 0, and MCUboot refuses no image for its counter. A read failure of both copies has the same effect as an empty or damaged store.
- MCUboot logs a warning each time it reads the store and a copy is damaged or unreadable, or no copy is valid. The warning needs logging in the MCUboot image (`CONFIG_LOG=y` and a log output); without it nothing shows the state.
- MCUboot may erase an image that it refuses: in either slot with RAM load or direct XIP, in the secondary slot in the other two-slot modes.
- With `CONFIG_BOOT_SHARE_DATA_BOOTINFO`, MCUboot also passes the stored minimum to the application, as one more entry of 8 bytes in the shared data area. It is 0 when no copy is valid. With `CONFIG_SINGLE_APPLICATION_SLOT` MCUboot does not pass it.

**Security limit.** The [limit of the store](#counter-store-on-a-flash-area) applies: anyone who can write or erase the partition can switch the check off. It protects against an older image, not against an attacker with access to the storage.

**Temporary.** MCUboot 2.5.2 raises its counter at the first start of a new image in RAM load with revert, before the confirm. MCUboot commit `1e2f3408`, after 2.5.2, corrects this. Review the read-only functions when Crux moves to a release with that commit.

### Staging order

0. With G8, raise the stored minimum when it is due (above).
1. Record `{slot, version, requested = false}` (TR8).
2. Erase every sector that is not blank, header sector first, then blank-check the whole slot, trailer included (TR9).
3. Write the body (TR10), then the header with the write block that holds the magic last (TR11).
4. Read the slot back: digest of every byte, version, and the contract's slot state `STAGED` (TR12).
5. Record `requested = true`, then call `crux_image_request_test()` (TR13).

A failure after the header was written erases the header sector and the trailer sector (TR16, best effort). If that erase fails, the status says `slot_staged`. The bootloader refuses such an image at the next reset.

**What the bootloader does with a refused slot** is open to the bootloader's build: it erases the slot, or leaves it as it is ([image state contract](image-state-contract.md#what-it-is), "A refused slot"). The agent relies on neither, because step 2 erases every sector that is not blank. The agent itself must be able to erase: `CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE` is for the bootloader image only, and the build stops when an image with `CONFIG_CRUX_UPDATE_AGENT` sets it.

## What a composition provides

The core includes `src/update_agent_port.h`, a private header that no usage target exports. A composition links one provider of each port.

| Port | Functions | Contract |
| --- | --- | --- |
| Slot | `crux_update_port_slot_*` | Uniform sectors, sector 0 holds the header, trailer at the end. Refuses a slot that is not the staging slot. |
| Record | `crux_update_port_record_*` | `store()` returns true only when the record is durable. After a cut, `load()` returns the new or the previous record, never a mixture (U2). With the NVS provider, a stored record that fails its format or CRC check makes `load()` fail, so the agent starts with `record_lost`. Over record slots, a damaged slot beside a valid record reads as a torn write and `load()` returns the newest valid record, which can be older than the last stored one; with no valid record, a damaged slot makes `load()` fail. A cut in the very first store can leave such a slot, so the agent starts with `record_lost` ([below](#attempt-record-on-a-flash-area)). |
| Verify | `crux_update_port_hash_*`, `crux_update_port_signature_verify()` | SHA-256 in two independent contexts. The trusted public keys are the provider's input. |
| Progress | `crux_update_port_progress()` | Shows that the call which holds the lock goes on ([Progress](#progress)). May call `crux_update_cancel()` only. |
| Image state | `crux/image_state.h` | The public contract and one of its providers. |
| Security counter (G8 only) | `crux_update_port_counter_load()`, `crux_update_port_counter_store()`, `crux_update_port_counter_corrupt()`, `crux_update_port_running_read()` | `load()` and `store()` take a copy, 0 or 1 (`CRUX_UPDATE_PORT_COUNTER_COPIES`). `load()` returns OK, empty, failed integrity check or unreadable for that copy. `store()` returns true only when the value is durable in that copy, never changes the other copy, and refuses a value lower than a valid one; after a cut, the copy holds the previous value, the new value or fails its integrity check. The store survives a product reset (above). `corrupt()` is the report of a store that failed its integrity check ([Zephyr providers](#zephyr-providers)). `running_read()` reads the running image's slot, read only. A composition without the option links none of them. |

The source is the caller's: a size and a random-access read. `crux_update_source_memory()` makes one over a buffer.

### What a product supplies

On Zephyr, a product writes two functions and no other code for the agent's ports. `<crux/update_agent_key_port.h>` (Experimental) declares them: `crux_update_zephyr_public_key()` and `crux_update_zephyr_standby_public_key()`, which return the [trusted keys](#trusted-keys). The source that defines them links `crux::update_agent_key_port`. An image without them does not link.

This holds with Crux's own boot data reader (`CONFIG_CRUX_IMAGE_STATE_BLINFO`) and, for the security counter check, Crux's store (`CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH`). A composition that replaces one of them writes that port too. The rest is configuration and partitions, in the table below. The product also decides who may call the agent, calls `crux_update_start()`, and provisions the counter store ([Service functions](#service-functions)). In a [framework image](framework/capabilities.md#update-commands) the framework does the first two, and product code must not call the agent.

### Progress

The agent reports progress on the thread that called it. A report comes once when a begin, a confirm, an acknowledge or a check of the previous image starts its work, between two sector operations, and at every step of a read of a whole image, for the security counter check, in the service functions and for the check of the previous image. A call that the agent refuses with `BUSY` reports nothing.

On Zephyr a product receives the reports with `crux_service_progress_register()` of [`<crux/service_priority_zephyr.h>`](composition-interfaces.md#the-service-thread-progress), as `CRUX_SERVICE_THREAD_UPDATE`:

- The identifier is silent whenever no call of the agent runs. Do not give it a watchdog channel that must always be fed.
- A watchdog that watches the thread which calls the agent needs a registered function that feeds it. Otherwise a long update expires it.
- With the [update commands](#update-commands), a serial command also reports `CRUX_SERVICE_THREAD_CLI_CONSOLE`, because it blocks the console thread. An SSH command does not.
- The registered function must not call the agent. Use `crux_update_cancel()` from another thread.
- One image has one registration. A framework image has made it already; there the reports of the update decide whether a restart may [cut an update that hangs](framework/capabilities.md#update-commands).
- No report comes before the call has taken the lock and started its work, or while one sector operation runs. Allow for the longest erase before you treat a silent attempt as stalled.

### Zephyr providers

`CONFIG_CRUX_UPDATE_AGENT` links the core with its providers (`components/update_agent/ports/zephyr`), and `CONFIG_CRUX_IMAGE_STATE` links the image state contract over MCUboot's bootutil library (`components/image_state/ports/zephyr`). Both need the mcuboot project of the `crux-boot` west group, and the agent needs PSA Crypto.

| Port | Provider | Composition input |
| --- | --- | --- |
| Slot | Flash areas on `slot0_partition` and `slot1_partition`. Sector size from the flash page layout, checked to be uniform; write block from `flash_area_align()`; the trailer area is every sector from the one that holds the swap information (`boot_swap_info_off()`) to the end. | The two partitions |
| Record | `CONFIG_CRUX_UPDATE_AGENT_RECORD_NVS`, the default: NVS on `crux_update_record_partition`, one id, the record encoded with a format version, a sequence number and a CRC-32 (`src/update_agent_record_codec.h`). Experimental, `CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH`: record slots on the same partition, for a write block that NVS refuses ([below](#attempt-record-on-a-flash-area)) | A dedicated partition (row W3): at least two erase sectors for NVS, at least four erase pages of one size for the record slots |
| Verify | PSA Crypto: SHA-256, and ECDSA P-256 over the digest after the DER signature entry is converted to raw r and s (`src/update_agent_der.h`), with each trusted key in turn (`src/update_agent_keys.h`) | `crux_update_zephyr_public_key()` and `crux_update_zephyr_standby_public_key()`: uncompressed P-256 points ([Trusted keys](#trusted-keys)) |
| Progress | The progress reports of the service threads ([Progress](#progress)). With the update commands, their component supplies the port | none |
| Image state | Slots through `boot_image_load_header()`, `boot_read_swap_state()` and `boot_set_next()`; boot data through `blinfo_lookup()` (`CONFIG_CRUX_IMAGE_STATE_BLINFO`) | `CONFIG_RETENTION_BOOTLOADER_INFO_OUTPUT_FUNCTION`, or the composition's own `crux_image_port_shared_data_get()` |
| Security counter, running-image read | Flash areas: the slot that the boot record names as running, bounds-checked, read only | none |
| Security counter store | Experimental, opt-in: `CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH` keeps the two copies on a flash area ([below](#counter-store-on-a-flash-area)); it is not tamper-resistant. It selects `CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE`. A composition may supply its own provider instead; the `native_sim` suite uses a RAM fake. | The partition `crux_update_counter_partition` |
| Security counter report | `CONFIG_CRUX_UPDATE_AGENT_COUNTER_REPORT`, on with the counter check: the security events `update.counter_corrupt` and `update.counter_io_error` in an image with `CONFIG_CRUX_SECURITY_EVENT` ([security event contract](security-event-contract.md#from-the-update-agent-port)), and otherwise an error line of the Zephyr log source `crux_update_agent`. Only a test application can turn it off | none |
| Boot protection read and report | Experimental, opt-in: `CONFIG_CRUX_UPDATE_AGENT_BOOT_PROTECTION` ([below](#boot-protection-report)) | `slot0_partition` on a `crux,flash-disk` device, checked at build time |

**With the log off and no security events**, only the agent's answers show a problem with the store:

- **A damaged store:** the result `CRUX_UPDATE_ERR_COUNTER_IO`, `stored_minimum_reset`, and `stored_minimum_behind`, which is also true for an empty store and for a valid one below the running counter.
- **A store that cannot be read:** only the result `CRUX_UPDATE_ERR_COUNTER_IO` of a refused update. `stored_minimum_behind` is then false. After a confirm, whose result stays `CRUX_UPDATE_OK`, nothing shows it.

How a product obtains the public keys is open question Q3 of the proposal.

### Boot protection report

For a product whose bootloader sits in the boot partitions of an eMMC and protects them against writes before it starts the application. The option `CRUX_UPDATE_AGENT_BOOT_PROTECTION` (Host CMake) or `CONFIG_CRUX_UPDATE_AGENT_BOOT_PROTECTION` (Zephyr) is Experimental and off by default. With it, the first `crux_update_start()` of a boot reads the protection state and reports a missing protection once. The start then goes on as without the option, whatever the state. The report also comes when the image state cannot be read and the start itself fails.

| State | Meaning | Report |
| --- | --- | --- |
| Protected | Both boot partitions are protected, until the next power cycle or reset of the eMMC or for good | None |
| Not protected | The state was read, and at least one boot partition is not protected | `update.boot_protection`, subject `off` |
| Unreadable | The read failed, or what it returned fails a check below | `update.boot_protection`, subject `unreadable` |

Without the security events, an error line of the Zephyr log source `crux_update_agent_boot` takes the place of the event. With the log off as well, nothing reports the state.

**How the state is read on Zephyr.** The `crux,flash-disk` driver of the image slots reads the extended CSD register (EXT_CSD) of the eMMC once at its init, after the disk is up, and keeps the state. It sends one read command (CMD8) and no command that writes or changes a setting. After a failed read, the driver of the host controller may recover the bus, for example with a stop command (CMD12) and a reset of its own lines; that writes nothing to the eMMC either. A failed read does not fail the init, so the slots stay usable. The state counts as read only when all of these hold:

- the disk of the slots is a `zephyr,mmc-disk`, and the command succeeds;
- `SEC_COUNT` in the register equals the sector count of the disk, so that the data is this register;
- `EXT_CSD_REV` is 5 or higher, below which the status byte is not defined;
- neither field of `BOOT_WP_STATUS` (byte 174) has the reserved value 3.

**Limits.**

- The state is the one at the init of the driver. A later change is not seen.
- Zephyr's card init asks the host controller to turn the card power off and on, and then sends CMD0. Where either ends a power-on protection, the report says `off` at every start, and rightly so: the boot partitions are then open while the application runs. The behaviour of a real device here is not verified.
- A card that does not answer the read can delay the boot by one data timeout more (`CONFIG_SD_DATA_TIMEOUT`, 10 s by default).
- In an image with the security events, a report made before they are initialised is lost: it is only counted as dropped, no log line takes its place, and the agent does not repeat it in that boot. This can happen in a framework image whose services did not start.
- The report sets no protection, and tells nothing about who removed it. An attacker who controls the application can also suppress the report.
- Turn the option on only when a bootloader sets the protection. Otherwise every start reports.

### Trusted keys

A product ships two trusted signing keys from its first release: an active key, which signs every release, and a standby key, which signs nothing until the active key is retired. The bootloader and the update agent must trust the same two keys, because a key that the bootloader does not hold cannot be added later without a new bootloader.

**Rule of the update agent.** The Zephyr verify provider checks the signature with the active key and, when present, the standby key, and accepts the image when one of them verifies it. It refuses every other key with `CRUX_UPDATE_ERR_SIGNATURE`. It checks both keys every time, so a broken standby key is found at the first update and not at the rotation that needs it. For a candidate (G7) and the previous image, the key-hash entry must also name the key that verified the signature; the running-image check of G8 and the counter recovery check do not read that entry. The provider fails closed:

| What the product returns | Result |
| --- | --- |
| Active key and standby key, both 65 bytes | An image signed by either key verifies, subject to the key-hash entry rule above |
| Active key; `crux_update_zephyr_standby_public_key()` returns false | Only the active key verifies |
| `crux_update_zephyr_public_key()` returns false | Every image is refused, even with a standby key |
| A key that is returned without bytes, is not 65 bytes long, or is not a valid point (PSA Crypto does not import it) | Every image is refused, the other key's included |

The running-image check of G8 uses the same key rule, so a running image signed by the standby key also verifies.

**Embedding both keys in MCUboot.** Pass both keys to sysbuild in one comma-separated list: the active key pair first, then the standby public key.

```sh
west build --sysbuild ... -- \
  -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"/abs/path/active.pem,/abs/path/standby-public.pem\"
```

- Sysbuild signs the application with the first entry only, and MCUboot embeds the public half of every entry.
- Every entry after the first must be a public-only key file of the same signature type; the MCUboot build fails otherwise.
- Keep `CONFIG_BOOT_BYPASS_KEY_MATCH` off: MCUboot's Kconfig help says the key list does not work with it, or with `CONFIG_BOOT_HW_KEY` or `CONFIG_BOOT_BUILTIN_KEY`.
- The product returns the same two public keys, as uncompressed points, from `crux_update_zephyr_public_key()` and `crux_update_zephyr_standby_public_key()`.

**Moving to the standby key.** Sign the next release with the standby key: put the standby key pair first in the list, then the active public key, so that sysbuild signs with it. The keys that MCUboot embeds stay the same. The bootloader and the agent on devices in the field accept it with no other change. In that release, the product may return the standby key from `crux_update_zephyr_public_key()` and false from `crux_update_zephyr_standby_public_key()`; the agent then refuses images signed by the retired key. That includes the previous image, so [the health check of a new image](framework/capabilities.md#health-check-of-a-new-image) does not return to it at the trial deadline. To keep that return, let this release return the retired key as its standby key, and drop it in the next release.

**Limits.**

- No revocation in the bootloader. MCUboot trusts every embedded key for the life of the bootloader. An image signed by a retired or leaked key still boots if it reaches a slot by another route, such as service programming. Removing a key needs a new bootloader, and the update agent does not update the bootloader.
- One signature per image. The agent refuses an image with two signature entries (`CRUX_UPDATE_ERR_FORMAT`), while MCUboot reads every signature entry (`image_validate.c`). Sign each release with one key only.
- One rotation only. After the move, no standby key is left; a new standby key also needs a new bootloader.
- Key selection differs. MCUboot picks the key by the key-hash entry that `imgtool sign` adds by default, and ignores a signature without a matching entry. The agent checks the signature with both keys and then requires that the entry names the key that verified it, for a candidate (G7) and for [the previous image](#before-a-return-to-the-previous-image). It is stricter than MCUboot, which also accepts a repeated or a shortened entry. Images from `imgtool sign` carry one full entry; with `--public-key-format full` they carry the key instead, and the agent refuses them.
- Production keys, their custody and the reporting of a leaked key are outside this page.

### Counter store on a flash area

`update_agent_counter_flash.c` maps the partition `crux_update_counter_partition` onto the portable store in `src/update_agent_counter_store.h`. On the target the partition lies in the eMMC user area, through the `crux,flash-disk` driver, like the slots of the [eMMC boot path](boot-emmc-boot-path.md). Keep it out of every file system, settings area and factory-reset erase, as the requirement on a counter store provider above says. The build refuses a layout in which another partition, a Reliance Edge volume or LittleFS on a block device covers the counter or the record partition; the Kconfig help of `CONFIG_CRUX_UPDATE_AGENT_DISK_VOLUME_CHECK` gives the rules. It cannot see a FatFs volume, a partition of another partitions node on the same device, a partition of another `crux,flash-disk` device with the same `disk-name`, or a settings area or an erase that a product makes by offset alone.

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

Experimental, like the agent. An authenticated operator installs an image in two steps: upload the signed image by SFTP into a File service area, then run `update apply`. The command table allows the serial console and SSH. No command resets the device; the operator restarts it by the product's own means, such as the reboot service.

**Channels in a Zephyr image.** `CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT` needs `CONFIG_CRUX_CLI_CONSOLE`, which needs `CONFIG_CRUX_ACCESS`. Access takes either profile of PSA Crypto. On the Mbed profile `CONFIG_CRUX_SSH` is refused, so the commands are on the serial console only and there is no SFTP upload. On the Wolf profile, Kconfig does not refuse the option beside `CONFIG_CRUX_SSH` and SFTP. The commands are then on SSH too, for a session whose role holds the permission, so a product assesses that remote access before it turns the option on. On the Mbed profile the scenario `tests/framework/update` runs the flow on the serial console, with the file written through the file service instead of SFTP ([what is verified](#what-is-verified-and-by-what)). No Zephyr build covers the commands on the Wolf profile, and the upload over SFTP has no run.

Owner: `components/update_agent/management`. Public header `<crux/update_agent_cli.h>`, usage target `crux::update_agent_management`. The header sits in `components/update_agent/management/include/crux/`, not in the component's own `include/crux/`. This is a deliberate exception to the header placement rule in `CONTRIBUTING.md`: it keeps the commands, which a product may leave out, apart from the agent's header and build. Host: built when the update agent, the command line and the File service are built. Zephyr: `CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT`, which needs `CONFIG_CRUX_UPDATE_AGENT`, `CONFIG_CRUX_CLI_CONSOLE` and `CONFIG_CRUX_FILE_SERVICE`; off by default. A build without them contains none of this.

**Registration.** On Zephyr the option puts the commands in the image as the module record `crux_update_agent`. The application starts the File service (`crux_file_service_start()`) and the agent, and then passes the records of the image to `crux_cli_init()` ([Registering module commands at build time](cli-contract.md#registering-module-commands-at-build-time)). It must not pass `crux_update_agent_cli_commands()` beside them, because the registry refuses a command that is there twice. On the Host there are no records, and a composition passes the table.

**In a framework image**, `CONFIG_CRUX_FRAMEWORK_UPDATE` turns the commands on, and the build refuses `CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT` without it. The framework then calls `crux_file_service_start()` and `crux_update_start()`, gives its roles the permissions and refuses a restart during an update. The product makes none of these calls ([Update commands of the framework](framework/capabilities.md#update-commands)).

| Command | Permission | Agent call | What the operator sees on success |
| --- | --- | --- | --- |
| `update apply <area> <file>` | `update.install` | `crux_update_begin()` over the file | The image was checked and staged, and a restart boots it on trial |
| `update status` | `update.read` | `crux_update_status_get()` | State, last result, outcome, the attempt's version and progress |
| `update confirm` | `update.install` | `crux_update_confirm()` | The running image is confirmed |
| `update acknowledge` | `update.install` | `crux_update_acknowledge()` | The outcome is cleared |
| `update cancel` | `update.install` | `crux_update_cancel()` | `cancel requested: check 'update status' for the result` |

A sixth command, `update recovery`, is in an image only with [an option of its own](#request-for-serial-recovery).

**Who checks what.** The agent checks no permission. Each command checks its permission with `crux_access_check()` before it does anything else, so `update apply` without `update.install` reads no file; Access records the denial. `update apply` then opens the file through the File service with the same session, so the File service checks that the session may read the area. Its refusal and a missing file give one answer, `refused: no such file, or the area may not be read`, so the answer does not tell what exists. The file is closed on every path.

**The image source.** `update apply` builds a `crux_update_source_t` over the File service's `read` with the caller's session, and the agent reads the file twice: once to check it, once to write it. A file whose bytes change between the two ends as a verify failure (`failed: the staged copy does not match the checked image`), never as a request. A file that becomes shorter, or a session that ends, between the two ends as a read failure (`failed: the file could not be read while staging`). A session that ends, or loses its permission, after the last read does not stop the attempt: the image is checked and the test boot is requested. A session that ended during the attempt gets none of these answers: the command line shows `session ended` with status 1, also when the test boot was requested ([Output and the session](cli-contract.md#output-and-the-session)). The `update.*` record still names the user, and `update status` in a new session shows the result. A file larger than `SIZE_MAX` is refused. The file stays open as one File service transfer until the attempt ends, so a writer of that file is refused meanwhile.

**Threads.** `update apply` runs in the caller's session thread and holds it until the attempt ends. `update status` and `update cancel` answer from another session while it runs; `update confirm`, `update acknowledge` and a second `update apply` answer `busy`. The commands do not pause the session's own limits; whether an SSH time-out can end a long apply is not verified. A serial command keeps [reporting the console thread](#progress) while it is inside the agent, so a long apply does not expire the watchdog of the console. The stack use of the console thread during an apply is not measured.

**Refused or failed.** A refusal leaves the staging slot and the attempt record unchanged and leaves the state as it was. A failure comes after the checks. For a read error and for the agent's store error, which can be either, `update apply` decides by what happened in its own call: the source records whether the agent's check pass had read the whole file, and whether a later read failed. It never reads the agent's state afterwards, which may have been `failed` before the call or may have been changed by another session since.

**Answers.** Each refusal of the agent's checks prints its own words, such as `refused: the signature is missing or not from a trusted key, or the key-hash entry is missing or wrong` (one result, `CRUX_UPDATE_ERR_SIGNATURE`, covers the signature and the key-hash entry of G7) or `refused: the image is not newer than the running one`. A failure after the checks prints `failed:` and the reason, and `update status` then shows state `failed` until `update acknowledge`. Before `crux_update_start()`, `update apply`, `update confirm` and `update acknowledge` answer `update agent not ready`, `update cancel` answers `refused: no attempt is running`, and `update status` shows state `not started`. Three cases differ from this pattern:

- A cancel that the agent sees before it records the attempt ends with state `idle`, not `failed`; the answer is still `cancelled: the attempt stopped before the test boot`.
- A staging slot whose geometry the agent rejects answers `failed: the staging slot could not be written` and records `update.failed` with `write`, although nothing was read or written. It is a fault of the build, not of the image.
- A cancel that arrives after the agent's last cancel point, which follows the read-back, has no effect: the test boot is requested. `update cancel` still answers `cancel requested`, so the operator reads the result with `update status`.

**Events.** `update.requested`, `update.refused`, `update.failed`, `update.cancelled`, `update.confirmed` and `update.acknowledged`, in [the security event contract](security-event-contract.md#from-the-update-commands). Every `update apply` that passes its permission check leaves one `update.*` record, a refused open of the file included. So does every `update confirm`, `update acknowledge` and `update cancel`, refused ones included. The acknowledge clears the attempt record, which is the only stored trace of a revert. Its event names who cleared it, but **that event is best effort, like every security event**: it is recorded after the attempt record is cleared, a full event ring drops it, and a reset loses it unless the optional [file store](security-event-contract.md#file-store) or a collected log already has it. The trace of the revert is then gone. Three refused opens leave a second record from the File service: an area the session may not read (`access.permission_denied`, through Access), a rejected file name (`file.name_rejected`) and a storage failure (`file.storage_failed`). No event or log line carries a file name, an image byte or a key.

**Operator flow.** Upload by SFTP; `update apply`; restart; `update status` shows outcome `testing`; check the product; `update confirm`. If the new image does not run, or the device restarts again before `update confirm`, the bootloader reverts it, and `update status` shows outcome `reverted` or `not booted` until `update acknowledge`. A framework image can take the last two steps itself: its [health check](framework/capabilities.md#health-check-of-a-new-image) confirms a healthy image and resets one that is not healthy in time.

| Choice | Label | Source |
| --- | --- | --- |
| Test boot first, confirm by an explicit command, revert by the bootloader | Standard | MCUboot design (docs.mcuboot.com/design.html), "RAM loading" and "Revert mechanism in direct-xip and ram-load mode": ram-load mode selects the newest image by the version in its header and copies it to RAM; with `MCUBOOT_RAM_LOAD_REVERT`, an image that did not mark itself OK is erased at the next boot and the previous image is selected. MCUmgr's image group has the same test and confirm requests. |
| The whole image is checked before the first write | Project-specific (stricter than the common practice) | Zephyr SMP group 1 (smp_group_1.html): an upload writes each chunk as it arrives, and an optional whole-image hash match comes at the end. Here every check of the agent runs first. |
| Refused or failed decided by the reads of the call, not by the state after it | Project-specific | The agent's state is shared and another session may change it once the call returns. The source sees each read of this call. Rejected alternative: the state after the call, which is wrong from `failed` and after a concurrent `update acknowledge`. |
| Commands on the Crux command line, not MCUmgr image upload | Project-specific | Zephyr MCUmgr (mcumgr.html) lists UART, raw UART, shell, Bluetooth, UDP, LoRaWAN and SPI transports, with no SSH, and the page describes no access control. The file arrives over SFTP, already behind Access. |
| The apply blocks the caller's session thread; no worker thread | Project-specific | The commands own no thread, stack or state; status and cancel still work from another session, because the agent allows both from any thread. Rejected alternative: a worker thread, which needs its own stack and a lifetime beyond the session. |
| One permission for every state change, a separate one to read | Project-specific | Follows the reboot and network settings commands, which check one permission with `crux_access_check()`. A monitoring role can read the state without being able to install. |

### Request for serial recovery

Experimental, `CONFIG_CRUX_UPDATE_AGENT_RECOVERY_REQUEST`, off by default. For a build whose MCUboot has [serial recovery](boot-emmc-backend-prototype.md#without-an-image-that-starts), it adds `update recovery` as the module record `crux_update_recovery`. Permission `update.install`, on the serial console and SSH.

- `update recovery` requests nothing. It says what a recovery session allows, and how to confirm.
- `update recovery yes` sets Zephyr's retained boot mode to `BOOT_MODE_TYPE_BOOTLOADER`, reads it back, and answers `serial recovery requested: it opens at the next restart`. MCUboot reads and clears the mode at that restart. The product restarts the device.
- **Risk:** in the session the application does not run, and anyone at the serial port can install a signed image without a login. The session ends after `CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT` without a command.
- **Risk: MCUboot accepts an older signed image**, with its known defects, while its own counter check (`CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION`) is off. The counter check of the update agent does not run in a session. The older image starts when the other slot holds no newer one.
- **The outputs are the product's task.** Neither the command nor a session stops them. The product brings them to a safe state before the restart, and makes sure that they stay safe while no application runs. A session can also open without a request, when no image starts.
- The command does not call the update agent. It works while the agent is not ready, and it changes no slot and no attempt record.
- **No command withdraws a request.** After `failed: the request could not be stored`, the request may still be there.
- **Needs** `CONFIG_RETENTION_BOOT_MODE`, or the build stops, and an MCUboot with `CONFIG_BOOT_SERIAL_BOOT_MODE` and the same chosen node `zephyr,boot-mode`, with the same prefix and checksum. The build also stops when the node lacks one of the two ([why](boot-emmc-backend-prototype.md#without-an-image-that-starts)). **No check compares the two images:** with another bootloader the command reports success and no session opens.
- **Record:** `update.recovery_request`, `OK` or `FAILED`, in [the security event contract](security-event-contract.md#from-the-update-commands).
- **Not verified:** a Zephyr build with the option, and a board. The host tests run the command on the real registry and the port over a stand-in for the boot mode.

| Choice | Label | Source |
| --- | --- | --- |
| The retained boot mode carries the request | Documented but optional | `RETENTION_BOOT_MODE` in Zephyr's `subsys/retention/Kconfig`, which names this use, and `BOOT_SERIAL_BOOT_MODE` in MCUboot's `boot/zephyr/Kconfig.serial_recovery`, both read at the pinned revisions |
| The confirmation is a word on the command line | Project-specific | It also works in a single SSH command. Rejected alternative: a question that waits for an answer, which a single SSH command cannot get. |
| A record and an option of its own | Project-specific | An image with the update commands gets no way into recovery that it did not select. Rejected alternative: a sixth entry in the first table. |

## Design choices and their sources

A CRA point in this table is an engineering mapping to Annex I of the EU Cyber Resilience Act, under the rule in [eMMC boot path, labels and CRA mapping](boot-emmc-boot-path.md#labels-and-cra-mapping).

| Choice | Label | Source |
| --- | --- | --- |
| Test boot first, confirm by the application, revert by the bootloader | Standard (not verified here) | MCUboot's design, as the [image state contract proposal](plans/image-state-contract-proposal.md) records it. Not read again for this change. |
| Strictly newer version, checked by the application before any write | Project-specific workaround for a standard requirement (not verified here) | Proposal U3 and owner decisions 4 and 5. The planning record cites RFC 9019 and MCUboot's overwrite-only downgrade prevention; neither was read for this change. |
| Anti-rollback is an application-side check by default: gate G5, and with the counter option gate G8. | Project-specific (decision: an application-side check only until products may use the closed security configuration; see the [HAB status page](boot-hab-status.md#owner-decisions-on-record)) | Verified on repository source: G5 and G8 run in the agent (`src/update_agent.c`). Without the counter option it looks up only the SHA-256, key-hash and signature entries; with it, also the security counter entry (`counter_entry()`, under `CRUX_UPDATE_AGENT_COUNTER`). |
| G8: a stored minimum, and refusal of an image with a lower security counter | Standard | RFC 9124 (SUIT information model), 3.2 "Monotonic Sequence Number" and REQ.SEC.SEQUENCE, read 2026-12-07: a device rejects a sequence number smaller than the one it holds. |
| [MCUboot's own check](#mcuboots-own-check) through MCUboot's security counter functions | Documented but optional | MCUboot at `d7a6b3d9`, read: `boot/bootutil/include/bootutil/security_cnt.h`, and `MCUBOOT_HW_DOWNGRADE_PREVENTION` in `boot/zephyr/Kconfig`. MCUboot's design document asks for a trusted store, which this one is not. |
| MCUboot's raise of the counter does nothing | Project-specific workaround | `boot_update_hw_rollback_protection()` in MCUboot's `loader.c` at `d7a6b3d9`, read: with RAM load and revert it raises at the first start. Corrected upstream by commit `1e2f3408`, read. Rejected: a patch to MCUboot, which Crux would have to carry until the next release. |
| The build refuses MCUboot's own check without `CONFIG_BOOT_VALIDATE_SLOT0` and `CONFIG_MCUBOOT_USE_TLV_ALLOW_LIST` | Project-specific; both options are MCUboot's defaults | MCUboot at `d7a6b3d9`, read: `context_boot_go()` in `loader.c` and `boot_go()` in `boot/zephyr/single_loader.c` skip the check of slot 0 without the first, in the swap, overwrite and single-slot modes; `bootutil_img_validate()` in `image_validate.c` reads the counter entry from the unsigned area too, and only the allow list refuses it there. |
| MCUboot starts without a valid stored minimum, with a warning | Project-specific | No source read covers this case. Whoever can damage the store can also write a valid one, so a stop would add no protection and one more way to a unit that does not start. |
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
| A provisioning function writes the first value, only from a confirmed image | Project-specific | No source read covers when a counter store is provisioned. |
| Provisioning and recovery in a header of their own, apart from the run-time interface | Documented but optional | MCUboot `boot/bootutil/include/bootutil/security_cnt.h` at `d7a6b3d9`, read: the security counter functions have their own header. PSA Certified Firmware Update API 1.0, architecture overview, read: the provisioning of trust anchors is outside that interface. Neither prescribes the split for a counter. *Rejected alternative:* the functions in `crux/update_agent.h`, where every consumer of the agent sees them. |
| A build option for them, off by default and off in a field image | Documented but optional | Zephyr v4.5.0 (`41d10b59`), read: `TFM_DUMMY_PROVISIONING` in `modules/trusted-firmware-m/Kconfig.tfm` is a provisioning option that must not be used in production, and `MCUMGR_GRP_ZBASIC_STORAGE_ERASE` in `subsys/mgmt/mcumgr/grp/zephyr_basic/Kconfig` builds one erase command only when selected. |
| A usage target of its own, `crux::update_agent_service`, that carries the definition the header requires | Standard for the target; project-specific for the `#error` | CMake manual, `cmake-buildsystem(7)`, read: a target gives its consumers their compile definitions. The `#error` is there because the public headers of a component share one include directory ([CONTRIBUTING.md](../CONTRIBUTING.md#public-headers-and-module-dependencies)). *Rejected alternative:* a second include directory. |
| The configuration refuses the service option without the counter check, and the manufacturing option without the service option | Project-specific workaround | Zephyr v4.5.0 (`41d10b59`) `scripts/kconfig/kconfig.py` and `doc/build/kconfig/setting.rst`, read: a symbol that does not get its assigned value, for example through an unmet dependency, gives only a warning, unless the build sets `KCONFIG_WARNING_AS_ERROR`. *Rejected alternative:* rely on that variable, which is off by default. |
| Security counter entry: type `0x50`, a 4-byte value, in the protected area | Standard (MCUboot image format) for the type; project-specific for the little-endian reading | Verified on pinned source for the type: `IMAGE_TLV_SEC_CNT` in `boot/bootutil/include/bootutil/image.h` at MCUboot `d7a6b3d9` (as at `725d63c9`), restated in `src/update_agent_image.h`. The 4-byte length and the little-endian byte order are the core's reading in `counter_entry()` and are not verified against `imgtool` or bootutil. |
| Protected area at most 1024 bytes | Project-specific | The core copies it into a static buffer of that size (`TLV_AREA_MAX` in `src/update_agent.c`) during the hash pass, so G8 reads the bytes that G6 hashed. |
| Header and metadata layout: magic `0x96f3b83d`, RAM-load flag `0x20`, metadata magics `0x6907` and `0x6908`, entries of a 16-bit type and a 16-bit length, `KEYHASH` `0x01`, `SHA256` `0x10`, `ECDSA_SIG` `0x22` | Standard (MCUboot image format) | Verified on pinned source: MCUboot `d7a6b3d9` (the revision `west.yml` pins; the file is the same as at `725d63c9`), `boot/bootutil/include/bootutil/image.h`. Restated in `src/update_agent_image.h`, not copied. |
| The signed range is header, body and protected area | Standard | Verified on pinned source for the pure-signature path: `boot/bootutil/src/image_validate.c` at `d7a6b3d9` (the signed range as at `725d63c9`). That the SHA-256 entry covers the same range on the hashed path is Inference (the hashing function was not read). |
| The agent looks for the SHA-256, key-hash (`0x01`) and signature entries in the unprotected area only | Project-specific | The bootloader accepts the signature entry in either area (`image_validate.c`). An image that carries it in the protected area is refused, which is the safe side. |
| Header written last, magic block last within it | Project-specific | Proposal U4. Whether a real device tears a write as the Host model assumes is Not verified. |
| Seqlock for the status snapshot, try-lock for the calls | Not verified (no external source read) | The try-lock matches `crux/image_state.h`. A seqlock over atomics is a common reader-never-blocks-writer pattern; no external source was read for it here. |
| Test request with `boot_set_next(fa, false, false)` on the inactive slot, confirm with `boot_set_next(fa, true, true)` on the running slot | Standard | Verified on pinned source: `boot/bootutil/src/bootutil_public.c` at MCUboot `d7a6b3d9`, the revert variant, built with `MCUBOOT_BOOTUTIL_LIB_FOR_REVERT`. `boot/zephyr/include/mcuboot_config/mcuboot_config.h` defines it when Zephyr selects `CONFIG_MCUBOOT_BOOTUTIL_LIB_FOR_REVERT`, which `modules/Kconfig.mcuboot` at Zephyr `41d10b59` does for RAM load with revert. Magic unset: magic, and with confirm also copy_done, then image_ok; no swap information. Magic good: with confirm, copy_done when it is unset, then image_ok when it is unset. Magic bad: an error, no write. Before `d7a6b3d9` (MCUboot commit `37dbc31b`) such an application built the swap variant, which also wrote the swap information; the provider still accepts that variant (`ports/zephyr/image_state_bootutil.c`). Zephyr's `boot_write_img_confirmed()` makes the same confirm call (`subsys/dfu/boot/mcuboot.c` at Zephyr `41d10b59`, v4.5.0). `boot_set_pending()` is not used because it always names the secondary slot. |
| Signature entry as DER `Ecdsa-Sig-Value`, converted to raw r and s for `psa_verify_hash()` | Standard | MCUboot parses this encoding: `bootutil_decode_sig()` in `boot/bootutil/include/bootutil/crypto/ecdsa.h` at `d7a6b3d9` (unchanged since `725d63c9`), read. It accepts bytes after the sequence; the agent's parser refuses them. `imgtool` at `d7a6b3d9` pads the entry with zero bytes only with `--pad-sig`, which is off by default (`scripts/imgtool/keys/ecdsa.py` and `main.py`, read), so the agent refuses a padded entry (Inference; the all_options case uses an unpadded `imgtool` image, and no case uses a padded one). |
| MCUboot embeds the active and the standby public key from a comma-separated `SB_CONFIG_BOOT_SIGNATURE_KEY_FILE`; sysbuild signs the application with the first entry | Documented but optional | Verified on pinned source: the help text of `BOOT_SIGNATURE_KEY_FILE` in `boot/zephyr/Kconfig`, the key loop in `boot/zephyr/CMakeLists.txt` and `bootutil_keys[]` in `boot/zephyr/keys.c` at MCUboot `d7a6b3d9` (as at `725d63c9`); `share/sysbuild/images/bootloader/Kconfig` and `sysbuild_mcuboot_application_signature_key_file()` in `share/sysbuild/cmake/modules/sysbuild_extensions.cmake` at Zephyr `41d10b59`. The key list is a constant array built into the bootloader, so removing a key needs a new bootloader. No Crux check builds a bootloader with two keys. |
| The agent accepts a signature by the active or the standby key, checking both, and requires that the key-hash entry names the key that verified it | Project-specific workaround | MCUboot picks the key by the key-hash entry instead (`bootutil_find_key()` in `boot/bootutil/src/bootutil_find_key.c` and `bootutil_img_validate()` in `image_validate.c` at `d7a6b3d9`, as at `725d63c9`). `imgtool sign` at `d7a6b3d9` writes the entry by default (`scripts/imgtool/main.py` and `image.py`, read). Without this rule a candidate that MCUboot refuses would be staged and fail only at the reset, and a previous image that MCUboot refuses could leave nothing to boot. *Rejected alternative:* the rule for the previous image only. |
| The product's key functions are a public header with its own usage target, and the only port that a product writes | Project-specific workaround | The product-implemented port of [ADR-0004](decisions/0004-product-composition-of-management-services.md), decision C3, read. MCUboot instead embeds the keys at build time from `BOOT_SIGNATURE_KEY_FILE`. *Rejected alternative:* the private header on the product's include path, which would also expose the inner ports. |
| Crux supplies the progress port, over the progress reports of the service threads | Project-specific workaround | `<crux/service_priority_zephyr.h>`, read: the reports feed one task watchdog channel per thread. *Rejected alternative:* a public progress port of the agent, a second callback for the same watchdog. |
| Crux supplies the report of a damaged store, as a security event or as a log line | Project-specific workaround | The [security event contract](security-event-contract.md#from-the-update-agent-port). *Rejected alternative:* leave the port to the product: an image that forgets it does not link, and one that leaves it empty hides the damage. |
| A restart reserves the agent through the lock of its calls | Project-specific workaround | No source read defines such a reservation. *Rejected alternative:* read the state before the reset, because an attempt can start between the read and the reset. |
| Exactly two keys, through a second composition hook; the existing hook keeps its signature and meaning | Project-specific (owner decision on two trusted keys, active and standby) | *Rejected alternative:* one indexed hook for any number of keys, as MCUboot's list allows. It would rename the existing hook in every composition and invite more keys than the decision asks for. |
| A missing active key, or a key without bytes, of the wrong size or not a valid point, refuses every image; both keys are checked every time | Project-specific | No source read covers this case. A configuration error then shows at the first update test instead of being hidden by the other key until a rotation. |
| Attempt record in NVS on a dedicated partition, with its own CRC-32 | Documented but optional | Zephyr NVS (`include/zephyr/kvss/nvs.h` at `41d10b59`, read); the dedicated partition is row W3, the own CRC row U2. CRA: Annex I Part I (2)(h), recovery after a failed update; (2)(l) only in part, because the record keeps the state of one update attempt and is not a security log with a user opt-out. |
| Attempt record on record slots, the counter store's layout, for a write block above 32 bytes; NVS stays the default | Project-specific, reusing the documented-but-optional record-slot pattern of the counter store (littlefs metadata pairs, row above) | Zephyr v4.4.0 (`684c9e8f`, the workspace revision when read) `subsys/kvss/nvs/nvs_priv.h` and `nvs_mount()` in `nvs.c`, read: `NVS_BLOCK_SIZE` is 32 and a larger write block is refused. *Rejected alternative:* NVS on the flash simulator beside eMMC slots, as the suite's emmc configuration does; a product with only eMMC has no such device. |
| Provisioned-product option: a store with no valid copy refuses every update even when the running image verifies, and still reports a failed integrity check; default off | Project-specific (owner-approved WP2 plan, items DD6 and DD16) | NIST SP 800-193, 4.2.1.3 item 2, read: the authenticated update mechanism shall be capable of preventing unauthorized updates to an earlier authentic version with a known weakness. After provisioning, an empty store means it was erased, and falling back to the running image would let a set-back unit accept older releases. *Rejected alternative:* change the default, which would break units that were never provisioned. |
| With the provisioned-product option, provisioning writes an empty store only in an image built with the manufacturing option; any other image refuses with `COUNTER_IO` | Project-specific (approved in the pull request that added it) | No source read covers when provisioning may run. The guard is in the provisioning function itself, so it also holds in a service image, and it needs no new port, result code or hardware state: an image without the option rebuilds an erased store only through the counter recovery, which writes only when its caller supplies a minimum M and states an authenticated session, and never below M. The guard removes the one path that needs no minimum. *Rejected alternatives:* a separate manufacturing entry point, which a field image would still link and could call; a runtime flag from the composition, which field code can set like any caller; a hardware lifecycle state, such as the PSA RoT provisioning state that RFC 9783 section 4.3.1 names (read; it defers the rules of each state to the PSA Security Model, which was not read), which needs a new port and the closed security configuration that products do not use yet. |
| Counter recovery: a minimum M from outside the unit, the release image checked against M before any write, programmed before the store is erased, then provisioned and read back against the value that the store should now hold, which is at or above M; without M nothing is written or reset; authentication and M are separate | Project-specific rule, consistent with NIST SP 800-193 | NIST SP 800-193, read: 4.4.1 items 3 and 4 (a recovery image is verified by an authenticated update mechanism before it is restored), 4.2.1.3 item 2 (no unauthorized update to an earlier version with a known weakness) and 3.5.3 (a secure local update authorises through physical presence, apart from authentication of the image). The source of M and how a service session authenticates are the product's. |
| Write block up to 512 bytes, one eMMC sector. The provider reads the write block from the device; the core refuses one that is larger than its static 512-byte buffer or does not divide it. | Project-specific for the 512-byte bound (the core's own buffer). Standard for reading the write block from the device. | Verified on repository source: `CHUNK_SIZE` and `geometry_ok()` in `src/update_agent.c`. Zephyr's flash map gives the write alignment of a flash area through `flash_area_align()` (`include/zephyr/storage/flash_map.h` at `41d10b59`, read). CRA: Annex I Part I (2)(c), security updates can be installed on an eMMC slot. |
| [Boot protection report](#boot-protection-report): the protection is read from `BOOT_WP_STATUS`, EXT_CSD byte 174, area 1 in bits 1:0 and area 2 in bits 3:2, values 1 (power-on) and 2 (permanent) | Standard register; JESD84 itself not read | U-Boot `cmd/mmc.c` at `ece349ad`, `print_mmcinfo()`, read: the same byte, bits and values, printed only from EXT_CSD revision 5. Linux `include/linux/mmc/mmc.h` at `ec4bfec8`, read: `SEC_COUNT`, `EXT_CSD_REV` and the `BOOT_WP` bits; it does not name byte 174. |
| The driver sends the read command (CMD8) to the host controller itself, once, inside its own init | Project-specific workaround | Zephyr at `41d10b59`, read: `mmc_read_ext_csd()` in `subsys/sd/mmc.c` is static and drops the byte, and no public function returns the register. `sdhc_request()` is public and takes no card lock, so the read runs in init, where the init functions run one after the other and neither `main()` nor a static thread has started. A thread that another driver starts during init must not use the disk. Rejected alternatives: a patch of `mmc.c`, which every Zephyr update must carry, and a read on demand, which could fall between two commands of the stack. |
| A missing protection is a security event and does not stop the start; a protected state leaves no record | Project-specific (owner decision: go on, and report a failure at each start) | Stopping would take the product out of service for a state that its bootloader has to correct. A record at every good start would only fill the event ring. |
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
| `UpdateAgent.gates` | Every gate refuses with no medium operation and the state unchanged, also for a key-hash entry that is changed, missing, double, short or after the signature entry; the order of the staging writes; padding to the write block; a write block of 512 bytes (one eMMC sector) staged in whole blocks, while smaller write blocks keep 256-byte writes; a source that changes between its two reads is caught at TR12 |
| `UpdateAgent.table` | Every resting state against every event, the refused pairs included; re-entry from inside an attempt is busy; cancel at each phase; each step's failure; a concurrent status reader |
| `UpdateAgent.cancel_race`, `UpdateAgent.cancel_race.counter_on` | A cancel that took effect on an attempt, and is held while that attempt ends and the next one begins, stops the first and not the next one, without and with the counter option |
| `UpdateAgent.power_cut` | Rows PC0 to PC17 with their slot state, outcome and recovery, and a sweep that cuts every medium operation of an attempt as landed, torn and lost, with a write block of 1 and of 512 |
| `UpdateAgent.negative` | Tampered images, a signature by an untrusted fake key, truncated or malformed headers and metadata, and slot geometries that cannot hold the image are each refused with no medium operation, and the active slot, the staging slot, the attempt record and the state are unchanged. Run in the Host setup above, over the simulated medium only |
| `UpdateAgent.power_cut_replay.<geometry>` | A cut at every medium operation of an attempt, as landed, torn and lost, once per slot geometry in `tests/update_agent/CMakeLists.txt`; after the reset the old image runs or the new image runs whole, and when the old image runs, a tampered image is then refused and a valid retry succeeds. In the `emmc512` geometry a torn slot write lands no bytes, so for slot writes a torn cut and a lost cut leave the same bytes; a torn erase or a torn contract write can differ from a lost one, and record store and clear treat torn as lost in every geometry. The geometries are provisional until [plan decision D8](plans/secure-boot-development-plan.md#6-decisions-the-owner-needs-to-make). Run in the Host setup above, over the simulated medium and a hand model of the bootloader only: nothing here shows how a real eMMC device or the real bootloader behaves on a power cut |
| `UpdateAgent.nodiscard`, `UpdateAgent.service_nodiscard`, `UpdateAgent.boundary` | An ignored result fails the build; the public headers and the core name no Zephyr, bootloader, NVS or PSA facility |
| `UpdateAgent.encoding` | The record encoding rejects every single-bit flip, every torn prefix and every field outside its range; the DER signature conversion is strict |
| `UpdateAgent.keys` | The trusted key rule over a fake check for one key: either key verifies and both are always checked, a third key is refused, a missing standby key leaves the active key alone, a missing active key or a malformed key refuses every image with no check, and a key that the check cannot use refuses every image |
| `UpdateAgent.counter` | With the counter option: G8 against the stored minimum and the running counter; missing, unprotected, duplicate and malformed entries; each store result, the fall-back and the fail-closed cases; the two copies, their combination and repair; the raise at confirm and its retry at staging, never on trial and never lower; power cuts at the store of either copy; the store unchanged by acknowledge, a lost record and a failed attempt; provisioning, including the repair of the lower of two valid copies, its refusal while the image is on trial and its success after a confirm in the same boot; the status fields `stored_minimum_behind` and `stored_minimum_reset` |
| `UpdateAgent.counter_store` | The flash-area store's portable part over a fake medium: the record encoding (every single-bit flip refused), the layout and the native-unit rule, every pair of slot states of a copy, both erased patterns, read, write and erase failures, a write caught by the read-back, and a power cut at every write and erase of one store and of both copies in the core's order, as landed, torn, garbled, page-garbled and lost, at write blocks of 1 and 512 and erase values `0xFF` and `0x00`. Every write and erase is also torn after every byte. The start states include a copy whose newer record holds the lower counter. After each cut the copy reads as its previous or new value, the other copy is unchanged, and a retry succeeds. The fake is not an eMMC device |
| `UpdateAgent.boot_counter` | MCUboot's security counter functions over the real store code and the same fake medium, with stand-ins for MCUboot's headers: a lower, an equal and a higher counter, the higher copy, one valid copy of two, with a warning when the other is damaged or unreadable, an empty, damaged or unreadable store, and a raise that writes nothing. No MCUboot code runs in it, and no check builds MCUboot with the option. `tests/build/test_boot_counter_option.py` covers the option and the refused configurations. |
| `UpdateAgent.attempt_store` | The record-slot attempt record store over the same fake medium: the record encoding (every single-bit flip refused, a clear, the inner record), store, store, clear and store at write blocks of 1 and 512 and erase values `0xFF` and `0x00`, a damaged newest record in one or both copies, read, write and erase failures, the read-back, and a refused geometry. A store and a clear from five start states (empty, one record, two, cleared, and copies that differ after a cut) are cut at every write and erase, as landed, torn, garbled, page-garbled and lost, and torn after every byte. After each cut the load returns the previous or the new record, or fails only where no valid record existed before; a retry succeeds. The fake is not an eMMC device |
| `UpdateAgent.counter_provisioned`, `UpdateAgent.counter_provisioned.manufacturing` | With the provisioned-product option, without and with the manufacturing option: an empty store and a store with no valid copy and a damaged one refuse with `COUNTER_IO` and no write, even when the running image verifies, the damaged one with one report per boot; without the manufacturing option, provisioning refuses an empty store with `COUNTER_IO` and no write, also when the running image has no counter, and still repairs an empty copy beside a valid one; with it, provisioning writes an empty store, after which an update stages; a damaged store still refuses provisioning; the raise after confirm writes nothing to an empty or damaged store; a valid copy beside an empty or damaged one works and is repaired; `crux_update_start()` reads nothing |
| `UpdateAgent.counter_recovery`, `UpdateAgent.counter_recovery.provisioned`, `UpdateAgent.counter_recovery.manufacturing` | The counter recovery, with the counter option, with the provisioned-product option, and with the manufacturing option added. (a) With M, the stored minimum becomes the release image's counter and is at or above M, also for a counter equal to M and an empty store. (b) A release image below M is refused before any write, and the finish refuses a running image below M. (c) Without M the route writes nothing, resets nothing and reports `SERVICE_OR_QUARANTINE`. (d) An authenticated session without M writes nothing either; M without an authenticated session is refused. (e) A cut at every write and erase of the route, the service's modelled steps (programming, erasing each copy) and the device's provisioning writes, as landed, torn and lost: afterwards the unit is as service found it, or holds no valid copy below M and refuses a candidate below M; the route then runs again to the release image's counter. Also: a valid store is not reset; with one valid and one unreadable copy, in both orders, the check compares the image with M alone; a source or a running image that cannot be read, an unverified image or one without a counter or with extra bytes is refused, a copy that was not erased fails the finish, a failed write is retried, and a copy that cannot be read back, or reads back below the value that the store should now hold, fails the finish without changing `*stored`. The service tool's steps are modelled in the test, not Crux code |
| `UpdateAgent.security_events` | The report providers against the recording fake of the security event contract: one `FAILED` record for each report, `update.counter_corrupt`, `update.counter_io_error` or `update.boot_protection`, with its subject and no user or channel |
| `UpdateAgent.boot_protection.on`, `UpdateAgent.boot_protection.off` | With the boot protection option: one read and at most one report per boot, a value that the port does not define reported as unreadable, and the same result and state of the start as without the option. Without it: no boot protection port is called |
| `UpdateAgent.reset_interlock`, `UpdateAgent.reset_interlock.counter_on` | A reservation refuses every call that takes the lock, a call in progress refuses the reservation, and the abandon gives it back, also from another thread |
| `UpdateAgent.previous`, `UpdateAgent.previous.counter_on` | The previous image verifies when it is intact, also without a counter entry. One changed bit, a new digest without the key, an untrusted key, a key-hash entry that is changed, missing, double, short or after the signature entry, a length beyond the slot, a read error and an erased slot are refused. The check writes nothing, holds the lock and works in `TESTING` only |
| `UpdateAgent.progress`, `UpdateAgent.management.progress` | The Zephyr sources of the progress port over a recording stand-in: the update's identifier once per report, and the console's only while a serial command is inside the agent |
| `UpdateAgent.management.recovery` | `update recovery` on the real registry: without `yes` nothing is requested; with it one request and one named record, on both channels; a failed request, a missing permission and the command's own permission check |
| `UpdateAgent.counter_off` | Without the option: no counter port is called, an image without an entry, with a lower counter or with a larger protected area is accepted as before, and both status fields stay false |
| `UpdateAgent.power_cut.counter_on`, `UpdateAgent.power_cut_replay.<geometry>.counter_on` | The power-cut suites above, repeated with the counter option |
| `.keep` after the name of a power-cut suite | The same suite with a bootloader that leaves a refused slot as it is. It also checks that a reset changes no image byte of either slot, and checks the trailer through the slot state. The cuts also run while an image that was refused and kept, a failed trial or one without a request, is being replaced: afterwards the slot holds the old image whole and still refused, the new image whole, or no valid header. The slot then reads what it still holds (`STAGED`, `TRIED` or `INVALID`) where the other mode reads `EMPTY`. In two cases, PC7 and the second part of PC17, the outcome is `NOT_BOOTED` instead of `REVERTED`: the request never reached the slot, and the kept slot shows it |
| `UpdateAgent.fuzz_image`, `UpdateAgent.fuzz_image_counter_on`, `UpdateAgent.fuzz_signature`, `UpdateAgent.fuzz_seeds` | The fuzz targets of `tests/update_agent/fuzz/`, run without libFuzzer over their seed corpus and fixed mutations of every seed. A candidate image through `crux_update_begin()`, as it is and with its digest and signature entries written again: the result is success or a TR6 refusal; a refusal makes no medium operation; an accepted image is well formed by a separate reference walk and is staged whole. The metadata lookup agrees with that reference walk on any area. The DER conversion accepts only the minimal encoding of non-zero r and s. The seed corpus is what the test image builder makes |

The fakes are not real facilities. The digest is not SHA-256 and the signature is not ECDSA: they stand in for the verify port. The bootloader is the image state contract's hand model, not MCUboot. A pass shows that the agent follows its own tables over these fakes, and nothing more.

**The service interface** is checked by `tests/build/test_update_agent_service.py` on the Host. Without the service option the core library has none of the three functions, with it all three; a C and a C++ program that name only `crux::update_agent_service` link with it, over the test fakes of the ports, and call all three functions; a consumer of `crux::update_agent` cannot include the header; and each wrong combination of options stops the configuration. For Zephyr it runs the module's own checks and configures the port over stand-ins; it is not a Zephyr build.

**The key port and the choice of the Zephyr providers** are checked by `tests/build/test_update_agent_key_port.py` and `tests/build/test_update_agent_zephyr_ports.py` on the Host, over stand-ins for Zephyr: a consumer of `crux::update_agent_key_port` reaches that header and no private one, and each combination of options builds exactly one provider of the progress port and of the counter report. The check `update-agent-header-privacy` builds an image for Zephyr in which only the two key functions come from the application.

**The `native_sim` suite** (`tests/update_agent/zephyr`, run by `scripts/test-update-agent-native.sh`) runs the agent over the Zephyr providers, MCUboot's bootutil library and TF-PSA-Crypto, with images signed by keys generated at run time. Its default configuration keeps the slots on the flash simulator and the attempt record in NVS; the emmc, record_flash, emmc_counter_store and all_options configurations below move them. It covers a confirmed test boot, a revert, the [check of the previous image](#before-a-return-to-the-previous-image) (an intact image verifies, signed by the active or the standby key; a changed body byte and a changed key hash are refused), refusals that leave the staging slot untouched (an untrusted key, the standby key when the composition has none, and every image when the standby key is of the wrong size or not a valid point; then an image signed by the standby key boots on trial), the [move to the standby key](#trusted-keys) (a release signed by the standby key is confirmed, an image signed by the retired key is then refused with both slots unchanged, and without a confirm the old image comes back and trusts both keys again; the suite's key hooks follow the running slot, in place of two images built with different keys), the version rule against the model's transcription of MCUboot's `boot_compare_version()` (image state case V2), the NVS record with a cut at every byte of a store and a clear, a corrupt record that starts the agent with `record_lost`, and power cuts at sampled operations of a whole attempt followed by recovery. Between two boots a hand model of the bootloader applies the rules of the Host double; it is not MCUboot's loader and does not validate images. The suite supplies the boot data itself. **Result:** every case except the check of the previous image and the move to the standby key passed on `native_sim/native/64` in the CI check `update-agent-native-sim` of the `psa-crypto` job; the results of these cases are recorded in the pull requests that add them. The [evidence record](evidence/update-agent/package-results.md) gives the revision, the run and the mapping to the criteria of #297 for the first six cases. The corrupt-record case passed with them, 7 of 7, at `fcbedf9c` in [run 46834361115](https://github.com/wonny-labs/crux/actions/runs/46834361115). This is software evidence only ([ADR-0005](decisions/0005-native-sim-test-watchdog-for-system-consumers.md)). It shows nothing about a board or a real bootloader.

A second configuration of the suite, `crux.update_agent.native.tf_psa_crypto.counter`, turns on `CONFIG_CRUX_UPDATE_AGENT_COUNTER` and `CONFIG_CRUX_UPDATE_AGENT_SERVICE` with a RAM fake of the counter store (`src/counter_store.c`). It runs the cases above with a counter entry in every image, and five more: a lower counter refused, the entry read from the signed protected area, the raise at confirm, the running image verified through the flash provider's running-image read (signed by the active or the standby key), and provisioning. The suite counts the progress reports through `crux_service_progress_register()`, during a begin and during the check of the running image at confirm. Its result is recorded in the pull request that adds it.

**The suite's emmc configuration** (`emmc.overlay` and `emmc.conf` in the same directory) puts both slots on the eMMC model through the `crux,flash-disk` driver, at a write block of 512 and 4 KiB pages, and keeps the NVS record on the flash simulator, because NVS refuses a write block above 32 bytes. It sets `CONFIG_MCUBOOT_BOOT_MAX_ALIGN=512`: without that, bootutil refuses every trailer flag write. It runs the default configuration's cases except the power cuts, which freeze only the flash simulator, and adds a case for the 512-byte write block, the trailer alignment and the staged header block. **Result:** see the CI evidence in [#741](https://github.com/wonny-labs/crux/pull/741). Software evidence only: the eMMC model is not a device, and a torn eMMC sector is not modelled here.

**The suite's record_flash configuration** (`crux.update_agent.native.tf_psa_crypto.record_flash`, `record_flash.overlay`) runs the cases of the default configuration with the record-slot provider (`CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH`) in place of NVS, on a record partition of four 4 KiB pages of the flash simulator. The record case cuts a store and a clear at every byte; the corrupt-record case writes bytes that do not decode into the first record slot; the power-cut case also cuts the very first record store of an attempt. **Result:** recorded in the pull request that adds it. Software evidence only: the flash simulator's write block is 1, not an eMMC sector.

**The suite's emmc_counter_store configuration** (`crux.update_agent.native.tf_psa_crypto.emmc_counter_store`, `emmc_counter_store.overlay` and `emmc_counter_store.conf`) keeps all of the agent's storage on the eMMC model: the slots as in the emmc configuration, then the counter store through its flash-area provider (`CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH`, in place of the RAM fake), then the attempt record on record slots, then a data partition with LittleFS and Zephyr's Settings File backend. It runs the emmc configuration's cases with the five counter cases, except the record cut case, because the cut freezes only the flash simulator. Four cases check the [requirement on a counter store provider](#security-counter-check-g8): a settings erase as a [factory reset](management-in-a-product.md#factory-reset) does it, a format of the data partition, and an erase of the whole data partition each leave every byte of the counter partition unchanged, read as it would survive a power cut, and the agent still refuses an image whose counter is below the stored minimum and above the running image's counter. The fourth case is the control: an erase of the counter partition itself changes those bytes, and the agent then accepts that image. **Result:** recorded in the pull request that adds it. Software evidence only: the layout is the suite's, and Crux's [eMMC file composition](emmc-reliance-composition.md) uses Reliance Edge, which this configuration does not run. That composition keeps the volume off the counter partition only through `CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET` and `CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT`; at their defaults the volume is the whole disk, so the counter partition lies inside it, and the build of an image with both refuses that layout ([Counter store on a flash area](#counter-store-on-a-flash-area)).

**The suite's all_options configuration** (`crux.update_agent.native.tf_psa_crypto.all_options`, `all_options.conf` after the emmc_counter_store files) turns on every option of a field image together (`CONFIG_CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING` stays off), and the service option, because the suite calls provisioning: the counter check, the flash-area counter store, the record slots and the provisioned-product option. It runs the emmc_counter_store cases, with the provisioning case replaced by two cases of the option: a store whose copies read empty refuses every update with `COUNTER_IO`, writes nothing and is not provisioned; a damaged store refuses every update and the suite's count of calls of `crux_update_port_counter_corrupt()` (the composition's hook) is one per boot, as not recovered; no event is emitted. In the counter partition erase case, the emptied store refuses the image. One case stages an image that MCUboot's imgtool signed while the suite was built (`imgtool_image.py`), with a security counter and a throwaway key that imgtool generated in a temporary folder: a stored minimum above its counter refuses it, and over a lower minimum it boots on trial and the confirm raises the minimum to its counter. **Result:** pending until the CI check `update-agent-native-sim` passes for this configuration; the result is then recorded in the pull request that adds it. Software evidence only.

**The framework scenario** (`tests/framework/update`, check `update-image-native-sim`) runs the update commands in a framework image on the serial console of `native_sim`, on the Mbed profile, with the NVS record: a read-only account sees the status only, an image of an untrusted key is refused, and an administrator installs, starts, confirms and acknowledges an image signed by `imgtool`. A second image is reset at the trial deadline and reverted, then installed again and confirmed by the health check of the framework. The simulated process restarts six times. **Result** for the trial deadline and the health check: recorded in the pull request that adds them. Software evidence only. A hand model stands in for the bootloader. The check `update-image-board-build` builds the base image with the commands for the RT1060-EVKB and runs nothing.

**Not verified:**

- The Zephyr providers on a board: the check `update-image-board-build` builds them for the RT1060-EVKB and runs nothing.
- Power cuts at the operations that the suite does not sample.
- Staging over a 512-byte write block on a real eMMC device: the emmc, emmc_counter_store and all_options configurations stage on the eMMC model through the `crux,flash-disk` driver, and the model is not a device.
- PSA verification with known-answer vectors: no such case exists. The suite signs with keys generated at run time.
- The boot data through `blinfo_lookup()` (`image_state_blinfo.c`): compiled by `update-agent-header-privacy` and `update-image-board-build`, never run. `update-image-board-build` has the counter check on and the service option off, as an image for the field. The suite sets `CONFIG_CRUX_IMAGE_STATE_BLINFO=n`, and no bootloader runs on `native_sim`.
- An image signed by `imgtool` with other options (`--pad-sig`, a full public key, encryption), or one built by a product's sysbuild: the all_options configuration stages one image signed with the default options.
- MCUboot with two embedded keys: no check builds or boots such a bootloader. The images that the suite signs itself and the `imgtool` image carry a key-hash entry, which the agent checks.
- The flash-area counter store on Zephyr beyond the suite's emmc_counter_store and all_options configurations (above): on a board, only the build-only test image `tests/board_images/framework_update` has the partition `crux_update_counter_partition`, and no cut interrupts the provider on Zephyr; the Host suite `UpdateAgent.counter_store` cuts the portable store. How a real eMMC tears a write, and whether its native unit and erase group match the layout, is not tested. The store does not resist an attacker who can write the eMMC user area ([security limit](#counter-store-on-a-flash-area)).
- A settings erase, a format or a factory reset through Crux's own compositions (the Reliance Edge volume, the credential erase): the emmc_counter_store and all_options configurations run LittleFS and Zephyr's Settings File backend on a partition of their own.
- The record-slot attempt record provider (`CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH`) on Zephyr beyond the suite's record_flash, emmc_counter_store and all_options configurations (above): on a board, only the same build-only test image uses it, and no cut interrupts it on the eMMC model. How a real eMMC tears a write is not tested.
- The manufacturing option and the counter recovery on Zephyr: no `native_sim` configuration runs them. The provisioned-product option runs only in the suite's all_options configuration (above; its result is pending), with the suite's own report in place of Crux's. The source of M, the authentication of a service session and the service tool's programming and erase steps are the product's and are not tested here.
- NVS garbage collection under a cut.
- The update commands on a board, over SSH, on the Wolf profile, and with a file uploaded over SFTP. The counter report as a security event in a Zephyr image: `update-image-board-build` builds it, and nothing runs it.
- The time between two progress reports on a real device.
- The [boot protection report](#boot-protection-report) on a real eMMC, and beside the security events in one Zephyr image. On the eMMC model, which has the register and no boot partitions, `tests/native/emmc_boot_protection` runs the read and `tests/update_agent/boot_protection_native` the way from the register to the log line.
- Coverage-guided fuzzing of the image parser: the libFuzzer build (`CRUX_HOST_FUZZ`) has no CI check, so only the fixed mutations of the replay run in a check. The running image that G8 parses is the test composition's own image and is not fuzzed.
- Board items (section U7 of the proposal): the real bootloader's select, erase and validation; how a real device tears a header, magic or flag write; erase durations and watchdog behaviour; any board or power-fixture case.
