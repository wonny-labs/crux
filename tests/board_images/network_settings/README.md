# Base image with network settings that a restart keeps

For a developer who tests [saved network settings and DHCP](../../../docs/framework/capabilities.md#network-address) on
the RT1060-EVKB Rev B: the base image (`tests/framework/fixture/image`) with its volume on the microSD card, so that
accounts, the saved address and the choice of DHCP are still there after a reset. The base image itself keeps its volume
in RAM and has no saved settings.

No result from a board exists for these images. Programming and resetting the board are board operations and need their
own approval.

| File | What it adds to the base image |
| --- | --- |
| `network_settings.conf` | LittleFS on the card, the settings file, network settings and DHCP |
| `network_settings.overlay` | The volume `crux_framework_storage` on the card's disk `SD` |
| `prepare.conf` | For the preparation image only: a volume that does not mount is formatted |

## What the images write

- **The microSD card, all of it.** The volume has no partition table, so the preparation image destroys whatever the
  card holds. Use a card that you can lose.
- **No QSPI flash while they run.** No flash driver is in the image.

Programming the image is another matter: like the base image, it runs without a bootloader and is linked to the start of
the QSPI NOR (`0x60000000`, about 380 KiB). It replaces a bootloader there and the start of the first image slot.

## Build

From the repository root, in the framework's west workspace (the same workspace as the base image's CI build). The
normal image never formats a card:

```sh
west build -p always -b 'mimxrt1060_evk@B//qspi' -d build/network-settings \
  tests/framework/fixture/image -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON \
  "-DEXTRA_CONF_FILE=conf/base.conf;$PWD/tests/board_images/network_settings/network_settings.conf" \
  "-DEXTRA_DTC_OVERLAY_FILE=boards/net.overlay;boards/management.overlay;boards/retained.overlay;$PWD/tests/board_images/network_settings/network_settings.overlay"
```

The preparation image makes the volume on a card that does not mount as LittleFS:

```sh
west build -p always -b 'mimxrt1060_evk@B//qspi' -d build/network-settings-prepare \
  tests/framework/fixture/image -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON \
  "-DEXTRA_CONF_FILE=conf/base.conf;$PWD/tests/board_images/network_settings/network_settings.conf;$PWD/tests/board_images/network_settings/prepare.conf" \
  "-DEXTRA_DTC_OVERLAY_FILE=boards/net.overlay;boards/management.overlay;boards/retained.overlay;$PWD/tests/board_images/network_settings/network_settings.overlay"
```

Each image is `zephyr/zephyr.bin` in its build folder. The configuration step warns about five `FS_FATFS_*` options of
`conf/base.conf`, which have no effect without FatFs.

## Use

1. Insert the card, start the preparation image once, wait for the log line `phase storage access ok`, then program
   the normal image. The preparation image also formats after a read error, so do not leave it on the board.
2. Create the first account on the serial command line (LPUART3). The log is on LPUART1.
3. Change the address with the commands of
   [network settings](../../../docs/framework/capabilities.md#network-address). A change applies at the next restart.
4. Restart with `reboot`, which waits for the save. Before a hardware reset, check that `network show` does not say
   `last save: pending`.

A card belongs to one board: the credential store is sealed to the chip that wrote it. The preparation image leaves a
card that still mounts as it is, so to start again, erase the start of the card (for example the first MiB) on a PC
first. The card holds the accounts and the TLS key, which the store does not keep confidential against someone who has
the card and the chip ID: erase the whole card before you pass it on.

| Log line at a start | Meaning |
| --- | --- |
| `default address 192.168.77.2/24 applied: nothing saved` | Nothing was saved yet |
| `saved address <address>/<prefix> applied` | The address of `network set` |
| `DHCP started: no address until a server gives one` | `network set dhcp` was saved |
| `default address 192.168.77.2/24 applied: asked for by network recover` | `network recover` was run |
| `storage volume not mounted (error <n>), not formatted` | The normal image found no volume: restart first, then prepare the card |
