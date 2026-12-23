#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The update commands of a framework image (CONFIG_CRUX_FRAMEWORK_UPDATE):
#
#   scripts/framework/check-update-image.sh native-sim
#   scripts/framework/check-update-image.sh board
#
# native-sim builds and runs the scenario tests/framework/update on native_sim/native/64: an operator
# installs, confirms and acknowledges a signed image over two restarts. Then it builds the scenario with a
# source that calls the update agent and that the compile database does not list, and that build must fail.
# board builds the base image with the update commands for the board in BOARD, checks the resolved options
# and the linked symbols, and prints the size. It programs and runs nothing.
#
# Software evidence only: no bootloader runs, and no board is used.
#
# Run it on Linux from a clone in the west workspace of the framework, with the group
# crux-secure-management on (docs/framework/native-setup.md). It adds the group crux-boot to
# manifest.group-filter for its own time, fetches the mcuboot project, and installs MCUboot's Python
# requirements into $CRUX_PYTHON (python3 by default). The builds go to build/update-image*. board also
# needs the Zephyr SDK with its Arm toolchain in ZEPHYR_SDK_INSTALL_DIR.
set -euo pipefail

mode=${1:-}
if [[ $# -ne 1 || ("$mode" != native-sim && "$mode" != board) ]]; then
    printf 'Usage: %s native-sim|board\n' "$0" >&2
    exit 2
fi
if [[ "$(uname -s)" != Linux ]]; then
    printf 'Zephyr builds are configured for Linux only; reopen this repository in the Dev Container.\n' >&2
    exit 2
fi

if [[ "$mode" == board && ! -d "${ZEPHYR_SDK_INSTALL_DIR:-}" ]]; then
    printf 'Set ZEPHYR_SDK_INSTALL_DIR to the folder of the Zephyr SDK: the check reads the image with its nm.\n' >&2
    exit 2
fi

repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
workspace=${CRUX_WORKSPACE:-$(dirname "$repo")}
python=${CRUX_PYTHON:-python3}
if [[ ! -f "$workspace/.west/config" || ! -d "$workspace/zephyr" ]]; then
    printf 'No west workspace at %s: see docs/framework/native-setup.md.\n' "$workspace" >&2
    exit 2
fi
for module in mbedtls tf-psa-crypto; do
    if [[ ! -d "$workspace/modules/crypto/$module" ]]; then
        printf '%s is missing: west config manifest.group-filter -- +crux-secure-management && west update\n' \
            "$module" >&2
        exit 2
    fi
done
cd "$workspace"

# MCUboot stays out of the workspace's other builds: the filter goes back at the end.
filter=$(west config --local manifest.group-filter 2>/dev/null || true)
restore_filter() {
    if [[ -n "$filter" ]]; then
        west config --local manifest.group-filter -- "$filter"
    else
        west config --local -d manifest.group-filter
    fi
}
trap restore_filter EXIT
west config --local manifest.group-filter -- "${filter:+$filter,}+crux-boot"
west update mcuboot
"$python" -m pip install --disable-pip-version-check --no-cache-dir \
    -r bootloader/mcuboot/scripts/requirements.txt -c "$repo/scripts/requirements-constraints.txt"
export ZEPHYR_BASE="$workspace/zephyr"

run_native_sim() {
    local build="$repo/build/update-image-native" refused="$repo/build/update-image-refused" run status=0
    west build -p always -b native_sim/native/64 -d "$build" "$repo/tests/framework/update" -- \
        -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON
    # The program keeps its simulated flash in the current folder and starts again from there.
    run=$(mktemp -d "$build/run.XXXXXX")
    (cd "$run" && timeout 300 "$build/zephyr/zephyr.exe") | tee "$run/output.txt" || status=$?
    if [[ "$status" -ne 0 ]]; then
        printf 'The update scenario failed with status %s.\n' "$status" >&2
        exit 1
    fi
    for line in 'update scenario start 1' 'update scenario start 2' 'update scenario start 3' \
        'PROJECT EXECUTION SUCCESSFUL'; do
        grep -qF "$line" "$run/output.txt" || {
            printf 'The update scenario did not print: %s\n' "$line" >&2
            exit 1
        }
    done

    # The same image with product code that calls the agent: the check of the callers stops the build.
    if west build -p always -b native_sim/native/64 -d "$refused" "$repo/tests/framework/update" -- \
        -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON -DCRUX_UPDATE_SCENARIO_CALLS_AGENT=ON > "$refused.log" 2>&1; then
        printf 'The build accepted product code that calls the update agent.\n' >&2
        exit 1
    fi
    if ! grep -q 'refused_call.c.*crux_update_confirm' "$refused.log"; then
        tail -n 40 "$refused.log" >&2
        printf 'The build failed, and not because of the refused call.\n' >&2
        exit 1
    fi
    printf 'Update commands on native_sim: installed, confirmed, acknowledged, and a refused caller stops the build.\n'
}

build_board() {
    local board=${BOARD:-mimxrt1060_evk@B//qspi} build="$repo/build/update-image-board"
    local image="$repo/tests/board_images/framework_update" option symbol nm symbols
    west build -p always -b "$board" -d "$build" "$repo/tests/framework/fixture/image" -- \
        -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON \
        "-DZEPHYR_EXTRA_MODULES=$image" \
        "-DEXTRA_CONF_FILE=conf/base.conf;$image/update.conf" \
        "-DEXTRA_DTC_OVERLAY_FILE=boards/net.overlay;boards/management.overlay;boards/retained.overlay;$image/update.overlay"
    # An unmet Kconfig dependency only warns, so the resolved options are checked.
    for option in CONFIG_CRUX_FRAMEWORK_UPDATE=y CONFIG_CRUX_FRAMEWORK_FILE_AREA=y \
        CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT=y CONFIG_CRUX_UPDATE_AGENT_COUNTER=y \
        CONFIG_CRUX_IMAGE_STATE_BLINFO=y CONFIG_MCUBOOT_BOOTLOADER_MODE_RAM_LOAD_WITH_REVERT=y; do
        grep -qxF "$option" "$build/zephyr/.config" || {
            printf 'missing %s\n' "$option" >&2
            exit 1
        }
    done
    nm=$(find "$ZEPHYR_SDK_INSTALL_DIR" -name arm-zephyr-eabi-nm -type f | head -n 1)
    if [[ -z "$nm" ]]; then
        printf 'no nm in the SDK\n' >&2
        exit 1
    fi
    symbols=$("$nm" "$build/zephyr/zephyr.elf")
    for symbol in crux_framework_update_start crux_framework_update_reset_reserve crux_update_begin \
        crux_update_reset_prepare; do
        grep -qE " [Tt] ${symbol}\$" <<< "$symbols" || {
            printf 'not linked: %s\n' "$symbol" >&2
            exit 1
        }
    done
    "${nm%nm}size" "$build/zephyr/zephyr.elf"
    printf 'Built the base image with the update commands for %s. No flash, reset or hardware command was run.\n' \
        "$board"
}

if [[ "$mode" == native-sim ]]; then
    run_native_sim
else
    build_board
fi
