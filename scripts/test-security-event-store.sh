#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The security event store on LittleFS over a RAM disk, on both simulator widths; never a target
# board. The Host suites of the store (SecurityEventStore.*) run in scripts/check-host.sh.
set -euo pipefail

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
export ZEPHYR_BASE="$workspace/zephyr"
export ZEPHYR_TOOLCHAIN_VARIANT=host
littlefs="$(cd "$workspace" && west list littlefs -f '{abspath}')"
out="$repo/build/zephyr/twister-security-event-store"

(cd "$workspace" && west twister -j 2 \
    -p native_sim/native -p native_sim/native/64 \
    -T "$repo/tests/native/security_event_store" \
    -O "$out" --inline-logs \
    --extra-args="ZEPHYR_MODULES=$littlefs")

# Twister passes a suite that it skipped or did not run, so every case must have run and passed.
python3 - "$out/twister.json" <<'PY'
import json
import sys

suites = json.load(open(sys.argv[1], encoding='utf-8'))['testsuites']
expected = {'native_sim/native': 2, 'native_sim/native/64': 2}
if {suite['platform'] for suite in suites} != set(expected) or len(suites) != len(expected):
    raise SystemExit('security event store: unexpected or missing simulator suites')
for suite in suites:
    cases = suite.get('testcases', [])
    if (suite.get('status') != 'passed' or not suite.get('runnable') or
            len(cases) != expected[suite['platform']] or
            any(case.get('status') != 'passed' for case in cases)):
        raise SystemExit(f"security event store {suite['platform']}: cases did not all run and pass")
    print(f"security event store {suite['platform']}: {len(cases)} executed cases PASS")
PY
