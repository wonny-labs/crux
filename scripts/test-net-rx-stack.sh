#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The stack of Zephyr's network receive thread for an incoming TCP connection (tests/zephyr/net_rx_stack),
# built for and run on an emulated Cortex-M3, the QEMU of the Zephyr SDK. No board is operated.
#
#   scripts/test-net-rx-stack.sh [all|tf-psa-crypto]
#
# all:           TF-PSA-Crypto and wolfPSA (default). Needs the optional crux-secure-management group.
# tf-psa-crypto: TF-PSA-Crypto only, so that no GPL stack is needed. CI uses this: a default workflow must
#                not select the wolf stacks (scripts/check-ssh-boundaries.py).
set -euo pipefail

scope="${1:-all}"
scenarios=(crux.net_rx_stack.mbedtls)
case "$scope" in
    all) scenarios+=(crux.net_rx_stack.wolfpsa) ;;
    tf-psa-crypto) ;;
    *)
        printf 'usage: %s [all|tf-psa-crypto]\n' "$0" >&2
        exit 2
        ;;
esac

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
export ZEPHYR_BASE="$workspace/zephyr"
unset ZEPHYR_TOOLCHAIN_VARIANT # the emulated target needs the toolchain of the Zephyr SDK
out="$repo/build/zephyr/twister-net-rx-stack"

selection=()
for scenario in "${scenarios[@]}"; do selection+=(--scenario "$scenario"); done
(cd "$workspace" && west twister -j 2 -p mps2/an385 -T "$repo/tests/zephyr/net_rx_stack" \
    "${selection[@]}" -O "$out" --inline-logs)

# Twister also succeeds when it filters a scenario out or only builds it.
python3 - "$out/twister.json" "${scenarios[@]}" <<'PY'
import json
import sys

suites = json.load(open(sys.argv[1]))["testsuites"]
found = {s["name"].rsplit("/", 1)[-1]: (s["status"], [c["status"] for c in s["testcases"]]) for s in suites}
if found != {name: ("passed", ["passed"]) for name in sys.argv[2:]}:
    sys.exit(f"expected one passed case in each of {sys.argv[2:]}, got {found}")
PY
printf 'Network receive stack (%s): emulated Cortex-M3 only. No board was operated.\n' "$scope"
