#!/usr/bin/env bash
set -euo pipefail
if [[ "$(uname -s)" != Linux ]]; then
    printf 'Integration probe software checks require the Linux development environment.\n' >&2
    exit 2
fi
repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
export ZEPHYR_BASE="$workspace/zephyr"
# shellcheck source=lib/board.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib/board.sh"
board="$(crux_board_target 'mimxrt1060_evk@B//qspi')"
crux_board_require "$board" 'mimxrt1060_evk@B//qspi'
inputs="$repo/build/evidence/integration-probe-inputs.json"
pending="$repo/build/evidence/integration-probe-inputs.pending.json"
after="$repo/build/evidence/integration-probe-inputs.after.json"
rm -f "$inputs" "$pending" "$after"
python3 "$repo/scripts/record-build-provenance.py" --workspace "$workspace" --capture-inputs "$pending"
python3 "$repo/tests/native/mdio_completion/test_driver.py"
(cd "$workspace" && west twister -j 2 -p native_sim/native/64 -T "$repo/tests/integration_probe/device_health" \
    -T "$repo/tests/integration_probe/network" -T "$repo/tests/integration_probe/network_stack" \
    -T "$repo/tests/integration_probe/integrated" -T "$repo/tests/native/deferred_output" \
    -T "$repo/tests/native/network_output_burst" -T "$repo/tests/native/integrated_output" \
    -T "$repo/tests/native/logger_phase" \
    -O "$repo/build/zephyr/twister-integration-probe" --inline-logs)
python3 "$repo/tests/native/deferred_output/verify_output.py" "$repo/build/zephyr/twister-integration-probe"
python3 "$repo/tests/native/network_output_burst/verify_output.py" "$repo/build/zephyr/twister-integration-probe"
python3 "$repo/tests/native/integrated_output/verify_output.py" "$repo/build/zephyr/twister-integration-probe"
python3 "$repo/tests/native/logger_phase/verify_output.py" "$repo/build/zephyr/twister-integration-probe"
for profile in probe normal; do
    configuration="$repo/tests/board_images/integration_probe/device_health_probe.conf"
    if [[ "$profile" == normal ]]; then
        configuration+=";$repo/tests/board_images/integration_probe/without_test_commands.conf"
    fi
    (cd "$workspace" && west build -p always -b "$board" \
        -d "$repo/build/zephyr/integration-probe-$profile-evkb" "$repo/tests/board_images/integration_probe" -- \
        -DZEPHYR_EXTRA_MODULES="$repo" -DEXTRA_CONF_FILE="$configuration" \
        -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
done
(cd "$workspace" && west build -p always -b "$board" \
    -d "$repo/build/zephyr/integration-probe-network-evkb" "$repo/tests/board_images/integration_probe" -- \
    -DZEPHYR_EXTRA_MODULES="$repo" \
    -DEXTRA_CONF_FILE="$repo/tests/board_images/integration_probe/network_probe.conf" \
    -DDTC_OVERLAY_FILE="$repo/samples/boards/nxp/mimxrt1060_evk/common/network.overlay" \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
# Keep the correction opt-in; retain the ordinary upstream-driver build above.
(cd "$workspace" && west build -p always -b "$board" \
    -d "$repo/build/zephyr/integration-probe-mdio-candidate-evkb" "$repo/tests/board_images/integration_probe" -- \
    -DZEPHYR_EXTRA_MODULES="$repo" \
    -DEXTRA_CONF_FILE="$repo/tests/board_images/integration_probe/network_probe.conf;$repo/tests/board_images/integration_probe/mdio_completion_fix.conf" \
    -DDTC_OVERLAY_FILE="$repo/samples/boards/nxp/mimxrt1060_evk/common/network.overlay" \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
# A separate observation build must not replace the ordinary or corrected probes.
(cd "$workspace" && west build -p always -b "$board" \
    -d "$repo/build/zephyr/integration-probe-mdio-trace-evkb" "$repo/tests/board_images/integration_probe" -- \
    -DZEPHYR_EXTRA_MODULES="$repo" \
    -DEXTRA_CONF_FILE="$repo/tests/board_images/integration_probe/network_probe.conf;$repo/tests/board_images/integration_probe/phy_diagnostic.conf;$repo/tests/board_images/integration_probe/mdio_completion_fix.conf;$repo/tests/board_images/integration_probe/mdio_failure_trace.conf" \
    -DDTC_OVERLAY_FILE="$repo/samples/boards/nxp/mimxrt1060_evk/common/network.overlay" \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
# Deferred output remains a separate, unqualified startup diagnostic.
(cd "$workspace" && west build -p always -b "$board" \
    -d "$repo/build/zephyr/integration-probe-deferred-output-evkb" "$repo/tests/board_images/integration_probe" -- \
    -DZEPHYR_EXTRA_MODULES="$repo" \
    -DEXTRA_CONF_FILE="$repo/tests/board_images/integration_probe/network_probe.conf;$repo/tests/board_images/integration_probe/phy_diagnostic.conf;$repo/tests/board_images/integration_probe/mdio_completion_fix.conf;$repo/tests/board_images/integration_probe/mdio_failure_trace.conf;$repo/tests/board_images/integration_probe/deferred_output.conf" \
    -DDTC_OVERLAY_FILE="$repo/samples/boards/nxp/mimxrt1060_evk/common/network.overlay" \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
# Full-network native output candidate, without startup or PHY diagnostic observers.
(cd "$workspace" && west build -p always -b "$board" \
    -d "$repo/build/zephyr/integration-probe-native-output-evkb" "$repo/tests/board_images/integration_probe" -- \
    -DZEPHYR_EXTRA_MODULES="$repo" \
    -DEXTRA_CONF_FILE="$repo/tests/board_images/integration_probe/network_probe.conf;$repo/tests/board_images/integration_probe/mdio_completion_fix.conf;$repo/tests/board_images/integration_probe/native_output.conf" \
    -DDTC_OVERLAY_FILE="$repo/samples/boards/nxp/mimxrt1060_evk/common/network.overlay" \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
for profile in integrated-probe integrated-normal; do
    # Keep the qualified client/MDIO path; integrated output has its own physical gate.
    configuration="$repo/tests/board_images/integration_probe/device_health_probe.conf;$repo/tests/board_images/integration_probe/integrated.conf;$repo/tests/board_images/integration_probe/mdio_completion_fix.conf;$repo/tests/board_images/integration_probe/native_output.conf"
    if [[ "$profile" == integrated-normal ]]; then
        configuration+=";$repo/tests/board_images/integration_probe/without_test_commands.conf"
    fi
    (cd "$workspace" && west build -p always -b "$board" \
        -d "$repo/build/zephyr/integration-probe-$profile-evkb" "$repo/tests/board_images/integration_probe" -- \
        -DZEPHYR_EXTRA_MODULES="$repo" -DEXTRA_CONF_FILE="$configuration" \
        -DDTC_OVERLAY_FILE="$repo/samples/boards/nxp/mimxrt1060_evk/common/network.overlay" \
        -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
done
python3 "$repo/scripts/record-build-provenance.py" --workspace "$workspace" --capture-inputs "$after"
cmp "$pending" "$after"
mv "$pending" "$inputs"
