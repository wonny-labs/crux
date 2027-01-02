# Factory reset and boot data

For firmware developers and reviewers: what a factory reset of the framework erases, what it keeps, and
which case shows it. A factory reset changes no boot data. It keeps the private keys of the device, so it is
not enough for a change of owner. Removed data can also still be read from the medium (see
[Secrets that remain](#secrets-that-remain)).

## What it erases and keeps

"Shown" means that `src/test_factory_reset.c` checks it on `native_sim` after the reset: the boot data byte for
byte on the medium, the other rows through the file system and the credential store.

| Data | Where | After the reset | Shown |
|---|---|---|---|
| Both image slots, with the trailers of the bootloader | Slot partitions | Same bytes | Yes, with a pattern as the content |
| Stored minimum of the security counter, both copies | `crux_update_counter_partition` | Same bytes, and the store reads the same value | Yes |
| Attempt record of the update agent | `crux_update_record_partition` | Same bytes, and the store reads the same record | Yes |
| Everything else outside the volume's partition | The same disk | Same bytes | Yes |
| Settings | `CONFIG_SETTINGS_FILE_PATH` and its `.cmp` file | Removed; old bytes can remain | Yes, the settings file |
| Accounts, with roles, password hashes and SSH user keys | Credential store, both copies | Removed; old bytes can remain | Yes |
| Application data | `state` | Removed; old bytes can remain | Yes |
| Files of the file area, such as uploads | `update` | Removed; old bytes can remain | Yes |
| Log files | `log` | Removed; old bytes can remain | Yes |
| Crash records | `crash` | Removed; old bytes can remain | Yes |
| The same data of an older image | `app`, `sftp`, `logs`, `crashes` | Removed; old bytes can remain | Yes |
| Log lines and crash record in retained memory | RAM | Gone | No: this image has no retained memory |
| **TLS private key and certificate of the device** | Credential store, both copies | **Kept** | Yes, the key |
| **SSH host private key** | Credential store, both copies | **Kept** | Yes |
| **A file outside the directories above** | The volume | **Kept** | Yes, `other/note` |

## Secrets that remain

- **Device private keys.** The framework's factory reset is the account-only reset of
  [Management in a product](../../../docs/management-in-a-product.md#account-only-reset), for a device that
  stays with the same owner. The [framework specification](../../../docs/framework/design/framework-spec.md)
  (section 5.3) decided this, because operators know the device by its certificate. The guide asks for the full erase when the device changes owner, is resold or is
  decommissioned. The framework has no command for the full erase.
- **Old bytes on the medium.** Removing a file does not overwrite it. In this case the contents of the settings
  file, the crash record, the log, the application file and the upload are all still in the raw bytes of the
  volume, and so is the sealed copy that holds the account. The case prints this and does not judge it. The seal
  does not protect against a reader who has the medium and the chip ID
  ([credential store limits](../../../docs/credential-store.md#limits)).
- **Files that a product or a later feature puts elsewhere on the volume.** The reset does not know them. That
  includes the files of the security event store, which a framework image must not attach yet
  (`framework/src/storage_port.h`).

## Limits

The image has the stores of the update agent, not the agent or MCUboot. The case asks for the reset with the
call behind the serial command and stops where the device would reset. It covers no power cut during the reset
and nothing on a board. `tests/framework/storage` covers the command, a power cut before the accounts are
erased, and the next start.

## Run

The preconditions are those of the framework's scenarios, among them [the Mbed TLS modules](../../../docs/framework/native-setup.md#fetch-the-mbed-tls-modules).

```console
west twister -p native_sim/native/64 -T tests/framework/factory_reset_boot_data
```
