#!/usr/bin/env bash
# The MQTT-over-TLS publisher sample (samples/networking/mqtt_publisher). It operates no hardware.
#
#   scripts/test-mqtt-publisher.sh [all|native|target]
#
# native runs the publisher on native_sim against a local TLS broker (tests/native/mqtt_publisher).
# target only builds the EVKB image. Both need the mbedtls and tf-psa-crypto west projects.
set -euo pipefail

scope="${1:-all}"
case "$scope" in all | native | target) ;; *)
    printf 'usage: %s [all|native|target]\n' "$0" >&2
    exit 2
    ;;
esac

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
out="${CRUX_MQTT_PUBLISHER_OUTPUT:-$repo/build/mqtt-publisher}"
jobs="${CRUX_MQTT_PUBLISHER_JOBS:-4}"
sample="$repo/samples/networking/mqtt_publisher/zephyr"
test="$repo/tests/native/mqtt_publisher"
mkdir -p "$out"

build() { # name, board, source, CMake arguments
    local name="$1" board="$2" source="$3"
    shift 3
    (cd "$workspace" && ZEPHYR_BASE="$workspace/zephyr" west build -p always -b "$board" -d "$out/$name" \
        -o="-j$jobs" "$source" -- "$@") > "$out/$name.log" 2>&1 ||
        { tail -60 "$out/$name.log" >&2; printf 'FAIL: the %s build failed\n' "$name" >&2; exit 1; }
}

if [[ "$scope" != target ]]; then
    python3 "$test/test_mqtt_publisher.py" credentials "$out/credentials"
    ZEPHYR_TOOLCHAIN_VARIANT=host build native native_sim/native/64 "$test" \
        "-DCONFIG_CRUX_SAMPLE_MQTT_CA_FILE=\"$out/credentials/trusted/ca.crt\""
    python3 "$test/test_mqtt_publisher.py" run "$out/native/zephyr/zephyr.exe" "$out/credentials"
fi
if [[ "$scope" != native ]]; then
    build target 'mimxrt1060_evk@B//qspi' "$sample" \
        "-DDTC_OVERLAY_FILE=$repo/samples/boards/nxp/mimxrt1060_evk/common/network.overlay"
    tail -n 12 "$out/target.log"
fi
printf 'MQTT publisher (%s) finished.\n' "$scope"
