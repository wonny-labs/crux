#!/usr/bin/env bash
# Build and check the eMMC boot composition of docs/boot-emmc-boot-path.md: MCUboot linked for RAM
# with its IVT at 0x400 and its slots on the eMMC flash-disk driver, and an application, on the
# RT1060-EVK Rev B as the reference board. Build only: the EVKB has no eMMC, and nothing is
# programmed, booted, debugged or reset. No key is generated or stored; the application is signed
# with MCUboot's published public test key, which must never be used on a board.
#
# Run outside CI it changes the local workspace as scripts/test-boot-composition.sh does: it adds
# +crux-boot to manifest.group-filter and pip-installs the MCUboot requirements into $CRUX_PYTHON.
set -euo pipefail

if [[ "$(uname -s)" != Linux ]]; then
    printf 'The eMMC boot composition check needs the Linux development environment.\n' >&2
    exit 2
fi

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
python="${CRUX_PYTHON:-python3}"
# shellcheck source=lib/board.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib/board.sh"
board="$(crux_board_target 'mimxrt1060_evk@B//qspi')"
crux_board_require "$board" 'mimxrt1060_evk@B//qspi'
files="$repo/zephyr/boot/boards/mimxrt1060_evk_mimxrt1062_qspi_B/emmc"
app="$repo/tests/boot_fixture/zephyr"
image="$(basename "$app")"
build="$repo/build/zephyr/boot-composition-emmc"
mcuboot="$workspace/bootloader/mcuboot"
public_key="$mcuboot/root-ec-p256.pem"
tool="$repo/zephyr/boot/make_emmc_boot_image.py"
emmc_image="$build/mcuboot.bootable.bin"

fail() {
    printf 'eMMC boot composition check failed: %s\n' "$1" >&2
    exit 1
}

if [[ ! -f "$workspace/.west/config" || ! -d "$workspace/zephyr" ]]; then
    printf 'Run scripts/bootstrap-zephyr.sh before the eMMC boot composition check.\n' >&2
    exit 2
fi
for name in mcuboot.conf mcuboot.overlay app.conf app.overlay; do
    [[ -f "$files/$name" ]] || fail "$files/$name is missing"
done

filter="$(cd "$workspace" && west config manifest.group-filter 2>/dev/null || true)"
if [[ ",$filter," != *",+crux-boot,"* ]]; then
    (cd "$workspace" && west config manifest.group-filter -- "${filter:+$filter,}+crux-boot")
fi
(cd "$workspace" && west update mcuboot)
[[ -f "$public_key" ]] || fail "the public test key is not in the MCUboot checkout: $public_key"
"$python" -m pip install --disable-pip-version-check --no-cache-dir \
    -r "$mcuboot/scripts/requirements.txt" \
    -c "$repo/scripts/requirements-constraints.txt"

export ZEPHYR_BASE="$workspace/zephyr"
(cd "$workspace" && west build --sysbuild -p always -b "$board" -d "$build" "$app" -- \
    -DZEPHYR_EXTRA_MODULES="$repo" \
    -DPython3_EXECUTABLE="$(command -v "$python")" \
    -DSB_CONFIG_BOOTLOADER_MCUBOOT=y \
    -DSB_CONFIG_MCUBOOT_MODE_RAM_LOAD_WITH_REVERT=y \
    -DSB_CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=y \
    "-Dmcuboot_EXTRA_CONF_FILE=$files/mcuboot.conf" \
    "-Dmcuboot_EXTRA_DTC_OVERLAY_FILE=$files/mcuboot.overlay" \
    "-D${image}_EXTRA_CONF_FILE=$files/app.conf" \
    "-D${image}_EXTRA_DTC_OVERLAY_FILE=$files/app.overlay")

# The bootloader is configured as the design page says. A Kconfig line that Zephyr drops with only
# a warning would otherwise go unnoticed.
config="$build/mcuboot/zephyr/.config"
app_config="$build/$image/zephyr/.config"
[[ -f "$config" && -f "$app_config" ]] || fail 'a configuration is missing from the build'
grep -qx '# CONFIG_XIP is not set' "$config" || fail "MCUboot is built with XIP in $config"
for line in \
    CONFIG_BOOT_RAM_LOAD=y \
    CONFIG_BOOT_RAM_LOAD_REVERT=y \
    CONFIG_NXP_IMXRT_BOOT_HEADER=y \
    CONFIG_DEVICE_CONFIGURATION_DATA=y \
    CONFIG_IMAGE_VECTOR_TABLE_OFFSET=0x400 \
    CONFIG_CRUX_FLASH_DISK=y \
    CONFIG_CRUX_MMC_CACHE_FLUSH=y \
    CONFIG_MCUBOOT_BOOT_MAX_ALIGN=512 \
    CONFIG_BOOT_MAX_IMG_SECTORS=768 \
    CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START=0x80000000 \
    CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE=33554432; do
    grep -qx "$line" "$config" || fail "$line is not set in $config"
done
grep -qx '# CONFIG_CRUX_FLASH_DISK_READ_ONLY is not set' "$config" ||
    fail 'the flash-disk driver is read only, but RAM load with revert writes the trailer'

# The device image: the tool refuses an image that breaks the layout rules, and the structure
# checker reads the result for the eMMC medium. This checks structure, not what a boot ROM accepts.
"$python" "$tool" make "$build/mcuboot/zephyr/zephyr.bin" --config "$config" -o "$emmc_image" --allow-test-key ||
    fail 'the eMMC boot image was refused'
"$python" "$tool" layout --mcuboot-config "$config" --app-config "$app_config" --image "$emmc_image" ||
    fail 'the RAM layout of the two images was refused'
"$python" "$repo/tests/target/check_hab_structure.py" check "$emmc_image" --medium emmc --csf absent --dcd present ||
    fail 'the eMMC boot image structure is inconsistent'

# The application is signed for RAM load, the signature verifies with the public test key, and no
# padded, confirmed image is written (imgtool cannot align its trailer to the 512-byte write block).
signed="$build/$image/zephyr/zephyr.signed.bin"
[[ -f "$signed" ]] || fail "the build did not produce $signed"
"$python" "$mcuboot/scripts/imgtool.py" verify -k "$public_key" "$signed" ||
    fail 'the signed image does not verify with the public test key'
[[ ! -e "$build/$image/zephyr/zephyr.signed.confirmed.bin" ]] ||
    fail 'a confirmed image was written, but its trailer cannot match the 512-byte write block'
grep -qx CONFIG_RETENTION_BOOTLOADER_INFO_TYPE_MCUBOOT=y "$app_config" ||
    fail 'the application configuration lacks the bootloader information type'

printf 'eMMC boot composition check passed (build only): %s, %s bytes\n' \
    "$emmc_image" "$(stat -c %s "$emmc_image")"
