#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The prototype flash-API driver over the MMC disk (zephyr/drivers/flash/flash_disk.c) on
# native_sim/native/64 against the eMMC simulator: the five driver profiles and the init case
# (tests/native/emmc_flash_disk, tests/native/emmc_flash_disk_init), the failed reads and writes
# (tests/native/emmc_flash_disk_fault), the erase in a serial recovery session
# (tests/native/emmc_flash_disk_recovery), the build guards, and the trailer replay of the update
# steps through the driver (tests/native/emmc_flash_replay).
# Software evidence only: results are about the simulator and the models of
# docs/evidence/boot-emmc/trailer-replay, not about an eMMC device. No board, no bootloader.
set -euo pipefail

if [[ "$(uname -s)" != Linux ]]; then
    printf 'Zephyr tests are configured for Linux only; reopen this repository in the Dev Container.\n' >&2
    exit 2
fi

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
if [[ ! -f "$workspace/.west/config" || ! -d "$workspace/zephyr" ]]; then
    printf 'Run scripts/bootstrap-zephyr.sh before Zephyr tests.\n' >&2
    exit 2
fi
export ZEPHYR_BASE="$workspace/zephyr"
export ZEPHYR_TOOLCHAIN_VARIANT=host
out="$repo/build/zephyr/emmc-flash-disk"
mkdir -p "$out"

# The driver profiles, the init case, the faults and the erase in recovery.
(cd "$workspace" && west twister -j 2 -p native_sim/native/64 \
    -T "$repo/tests/native/emmc_flash_disk" -T "$repo/tests/native/emmc_flash_disk_init" \
    -T "$repo/tests/native/emmc_flash_disk_fault" -T "$repo/tests/native/emmc_flash_disk_recovery" \
    -O "$out/twister" --inline-logs)

# A filtered or build-only run must not pass: every configuration must run and pass with exactly
# the expected number of passed and skipped cases, so that a dropped or newly skipped case fails.
# Cases that do not apply to a profile skip themselves. Update the counts with the tests.
python3 - "$out/twister/twister.json" <<'PY'
import json
import sys

expected = {  # configuration: (passed, skipped)
    'crux.emmc.flash_disk.cached': (21, 3),
    'crux.emmc.flash_disk.nocache': (19, 5),
    'crux.emmc.flash_disk.read_only': (11, 13),
    'crux.emmc.flash_disk.refuse_erase': (18, 6),
    'crux.emmc.flash_disk.flush_control': (19, 5),
    'crux.emmc.flash_disk.init_partition_beyond_disk': (1, 0),
    'crux.emmc.flash_disk.fault': (13, 0),
    'crux.emmc.flash_disk.recovery': (1, 0),
}
suites = json.load(open(sys.argv[1]))['testsuites']
found = {s['name'].rsplit('/', 1)[-1]: s for s in suites}
if len(suites) != len(found) or set(found) != set(expected):
    sys.exit(f'unexpected or missing configurations: {sorted(found)}')
for name, suite in sorted(found.items()):
    cases = suite.get('testcases', [])
    passed = [c for c in cases if c.get('status') == 'passed']
    skipped = [c for c in cases if c.get('status') == 'skipped']
    if (suite.get('status') != 'passed' or not suite.get('runnable') or
            len(passed) + len(skipped) != len(cases)):
        sys.exit(f'{name}: the cases did not all execute and pass')
    if (len(passed), len(skipped)) != expected[name]:
        sys.exit(f'{name}: expected {expected[name][0]} passed and {expected[name][1]} skipped, '
                 f'got {len(passed)} passed and {len(skipped)} skipped')
    print(f'{name}: {len(passed)} passed, {len(skipped)} skipped')
PY

# The build refuses what the driver cannot make safe. The test skips itself without cmake or
# ninja, so a skip fails here.
python3 "$repo/tests/native/emmc_flash_disk/test_build_guards.py" -v 2>&1 | tee "$out/build_guards.log"
grep -Eq '^Ran 14 tests in ' "$out/build_guards.log"
grep -Eq '^OK$' "$out/build_guards.log"

# The replay harness without a build, then the replay over the driver and the control without
# the flush, which must lose an acknowledged confirm.
python3 "$repo/tests/native/emmc_flash_replay/test_driver_replay.py" -v 2>&1 | tee "$out/replay_harness.log"
grep -Eq '^Ran 5 tests in ' "$out/replay_harness.log"
grep -Eq '^OK$' "$out/replay_harness.log"
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$out/replay" \
    "$repo/tests/native/emmc_flash_replay")
(cd "$workspace" && west build -p always -b native_sim/native/64 -d "$out/replay-control" \
    "$repo/tests/native/emmc_flash_replay" -- -DCONFIG_CRUX_FLASH_DISK_FLUSH_CONTROL=y)
python3 "$repo/tests/native/emmc_flash_replay/run_driver_replay.py" \
    --exe "$out/replay/zephyr/zephyr.exe" --exe-nofix "$out/replay-control/zephyr/zephyr.exe" \
    --out "$out/replay.json"
