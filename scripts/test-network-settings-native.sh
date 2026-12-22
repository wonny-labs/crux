#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The Zephyr apply port of the network settings service on native_sim/native/64
# (tests/network_settings/zephyr): the boot's defaults on the default interface, the saved set that
# the boot after a `network set` applies in their place, a repeated apply, a link-local address, a
# failed add and a netmask set elsewhere followed by the fallback, no running values without an
# address, and refused arguments. Software evidence only: the interface is the loopback one, so no
# address reaches another host, and nothing runs on a board.
#
#   scripts/test-network-settings-native.sh
set -euo pipefail

if [[ "$(uname -s)" != Linux ]]; then
    printf 'Zephyr tests are configured for Linux only; reopen this repository in the Dev Container.\n' >&2
    exit 2
fi

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
out="${CRUX_NETWORK_SETTINGS_NATIVE_OUT:-$repo/build/zephyr/twister-network-settings}"
if [[ ! -f "$workspace/.west/config" || ! -d "$workspace/zephyr" ]]; then
    printf 'Run scripts/bootstrap-zephyr.sh before Zephyr tests.\n' >&2
    exit 2
fi

export ZEPHYR_BASE="$workspace/zephyr"
export ZEPHYR_TOOLCHAIN_VARIANT=host
mkdir -p "$(dirname "$out")"
(cd "$workspace" && west twister -p native_sim/native/64 -T "$repo/tests/network_settings/zephyr" \
    -O "$out" --inline-logs)

# The one configuration must have run, and every case of it must have passed.
python3 - "$out/twister.json" <<'PY'
import json, sys
suites = json.load(open(sys.argv[1]))["testsuites"]
expected = 8
names = [s["name"].rsplit("/", 1)[-1] for s in suites]
if names != ["crux.network_settings.apply_zephyr"]:
    sys.exit(f"expected the one configuration crux.network_settings.apply_zephyr, got {names}")
cases = suites[0].get("testcases", [])
passed = [c for c in cases if c.get("status") == "passed"]
if suites[0]["status"] != "passed" or len(cases) != expected or len(passed) != expected:
    sys.exit(f"expected {expected} passed cases, got {suites[0]['status']} "
             f"{[(c.get('identifier'), c.get('status')) for c in cases]}")
print(f"network settings apply port on native_sim: {len(passed)} cases passed "
      "(loopback interface, software evidence, no board)")
PY
