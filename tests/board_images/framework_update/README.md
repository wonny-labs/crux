# Base image with the update commands

For a developer who composes a framework image with the
[update commands](../../../docs/framework/capabilities.md#update-commands): the product's part of that composition for
the RT1060-EVK Rev B, which a CI check builds. **Build only. Never program this image to a board.** Its public key
belongs to a private key that everybody knows, it is not signed, and it is linked to run from flash, while the
bootloader mode that it selects copies an image to RAM.

| File | What it supplies |
| --- | --- |
| `update.conf` | The options of the update commands, the update agent, the boot data reader and MCUboot's library |
| `update.overlay` | The partitions of the attempt record and of the security counter store, and the boot data region behind the framework's retained region |
| `src/public_keys.c` | The two functions of the key port |

A product signs its image, links it for its RAM address ([boot composition](../../../docs/boot-composition.md)) and
supplies its own keys.

## Build

On Linux, from the root of a clone in the framework's west workspace, with the group `crux-secure-management` on
([setup](../../../docs/framework/native-setup.md)) and the Zephyr SDK's folder in `ZEPHYR_SDK_INSTALL_DIR`:

```sh
scripts/framework/check-update-image.sh board
```

The script checks the resolved options and the linked functions, and prints the size.
