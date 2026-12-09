#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The update agent on native_sim/native/64 over its Zephyr providers and the real MCUboot bootutil
# library (tests/update_agent/zephyr): a confirmed test boot, a revert, refused images, the version
# rule against the bootloader model (case V2), the NVS record with a cut at every byte, a corrupt
# record, and power cuts across a whole attempt. A second configuration repeats them with the
# security counter check and adds its cases. A third runs the same cases with the slots on the eMMC
# model at a write block of 512 (no power cuts there, which reach only the flash simulator) and a
# geometry case. Then the ZMS record provider (tests/update_agent/zephyr_zms_record) on the eMMC
# model, on a medium without explicit erase and on a partition of two erase pages, and the power-cut
# replay of its store, clear and recovery through the eMMC model's trace. Software evidence only: no
# board, no bootloader binary, no power fixture, no eMMC device. The test images are signed with
# keys that the suite generates at run time; no key is read or stored.
#
# Needs TF-PSA-Crypto (crux-secure-management west group) and MCUboot (crux-boot west group). Run
# outside CI it changes the local workspace like scripts/test-boot-composition.sh: it adds +crux-boot
# to manifest.group-filter and fetches the mcuboot project.
set -euo pipefail

if [[ "$(uname -s)" != Linux ]]; then
    printf 'Zephyr tests are configured for Linux only; reopen this repository in the Dev Container.\n' >&2
    exit 2
fi

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
out="${CRUX_UPDATE_AGENT_NATIVE_OUT:-$repo/build/zephyr/twister-update-agent}"
# The PSA job of CI uploads build/psa-crypto/*.txt, so the summary lands there.
summary="$repo/build/psa-crypto/update-agent-native.txt"
if [[ ! -f "$workspace/.west/config" || ! -d "$workspace/zephyr" ]]; then
    printf 'Run scripts/bootstrap-zephyr.sh before Zephyr tests.\n' >&2
    exit 2
fi
for module in mbedtls tf-psa-crypto; do
    if [[ ! -d "$workspace/modules/crypto/$module" ]]; then
        printf '%s is missing. Enable the optional stacks: west config manifest.group-filter -- +crux-secure-management && west update\n' \
            "$module" >&2
        exit 2
    fi
done

# MCUboot is the plain project in the optional group crux-boot, enabled the way
# scripts/test-boot-composition.sh enables it, keeping a filter that is already set.
filter="$(cd "$workspace" && west config manifest.group-filter 2>/dev/null || true)"
if [[ ",$filter," != *",+crux-boot,"* ]]; then
    (cd "$workspace" && west config manifest.group-filter -- "${filter:+$filter,}+crux-boot")
fi
(cd "$workspace" && west update mcuboot)

export ZEPHYR_BASE="$workspace/zephyr"
export ZEPHYR_TOOLCHAIN_VARIANT=host
mkdir -p "$(dirname "$out")"
# Every stage runs even when an earlier one fails, so that one run shows every failure; the script
# fails at the end if any stage failed.
status=0
(cd "$workspace" && west twister -j 2 -p native_sim/native/64 -T "$repo/tests/update_agent/zephyr" \
    -T "$repo/tests/update_agent/zephyr_zms_record" -O "$out" --inline-logs) || status=1

# Every configuration must have run and passed with exactly the expected numbers of passed and
# skipped cases, so that a dropped or newly skipped case fails. Cases that do not apply to a
# configuration skip themselves. Update the counts with the tests.
mkdir -p "$(dirname "$summary")"
python3 - "$out/twister.json" "$summary" <<'PY' || status=1
import json, sys
# The counter configuration adds five cases to the default seven. The emmc configuration leaves out
# the power-cut case and adds the 512-byte geometry case.
expected = {  # configuration: (passed, skipped)
    "crux.update_agent.native.tf_psa_crypto": (7, 0),
    "crux.update_agent.native.tf_psa_crypto.counter": (12, 0),
    "crux.update_agent.native.tf_psa_crypto.emmc": (7, 0),
    "crux.update_agent.zms_record.emmc": (7, 3),
    "crux.update_agent.zms_record.ramlike": (1, 9),
    "crux.update_agent.zms_record.twopage": (1, 9),
}
suites = json.load(open(sys.argv[1]))["testsuites"]
with open(sys.argv[2], "w") as summary:
    for s in suites:
        for c in s.get("testcases", []):
            summary.write(f"{s['name']} {c.get('identifier')} {c.get('status')}\n")
found = {s["name"].rsplit("/", 1)[-1]: s for s in suites}
if len(suites) != len(found) or set(found) != set(expected):
    sys.exit(f"unexpected or missing configurations: {sorted(found)}")
for name, suite in sorted(found.items()):
    cases = suite.get("testcases", [])
    passed = [c for c in cases if c.get("status") == "passed"]
    skipped = [c for c in cases if c.get("status") == "skipped"]
    if suite["status"] != "passed" or len(passed) + len(skipped) != len(cases):
        sys.exit(f"{name}: {[(c.get('identifier'), c.get('status')) for c in cases]}")
    if (len(passed), len(skipped)) != expected[name]:
        sys.exit(f"{name}: expected {expected[name][0]} passed and {expected[name][1]} skipped, "
                 f"got {len(passed)} passed and {len(skipped)} skipped")
    print(f"{name}: {len(passed)} passed, {len(skipped)} skipped (software evidence, no board)")
PY

# The power-cut replay of the ZMS record provider through the eMMC model's trace, after the
# harness's own tests. Every model that damages no more than the sector being written must load
# the old or the new record, or fail the load (record_lost), and the next store must recover.
zms_out="$repo/build/zephyr/update-agent-zms-record"
if (cd "$workspace" && west build -p always -b native_sim/native/64 -d "$zms_out/replay" \
    "$repo/tests/update_agent/zephyr_zms_record"); then
    python3 "$repo/tests/update_agent/zephyr_zms_record/run_record_replay.py" \
        --exe "$zms_out/replay/zephyr/zephyr.exe" --out "$zms_out/replay.json" 2>&1 \
        | tee "$(dirname "$summary")/update-agent-zms-record-replay.txt" || status=1
else
    status=1
fi
exit "$status"
