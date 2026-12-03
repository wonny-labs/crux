#!/usr/bin/env bash
# The update agent on native_sim/native/64 over its Zephyr providers and the real MCUboot bootutil
# library (tests/update_agent/zephyr): a confirmed test boot, a revert, refused images, the version
# rule against the bootloader model (case V2), the NVS record with a cut at every byte, a corrupt
# record, and power cuts across a whole attempt. Software evidence only: no board, no bootloader
# binary, no power fixture. The test images are signed with keys that the suite generates at run
# time; no key is read or stored.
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
(cd "$workspace" && west twister -j 2 -p native_sim/native/64 -T "$repo/tests/update_agent/zephyr" \
    -O "$out" --inline-logs)

# Every configuration must have run and passed, and every case of the suite with it.
mkdir -p "$(dirname "$summary")"
python3 - "$out/twister.json" "$summary" <<'PY'
import json, sys
suites = json.load(open(sys.argv[1]))["testsuites"]
with open(sys.argv[2], "w") as summary:
    for s in suites:
        for c in s.get("testcases", []):
            summary.write(f"{s['name']} {c.get('identifier')} {c.get('status')}\n")
if len(suites) != 1 or suites[0]["status"] != "passed":
    sys.exit(f"expected one passed configuration, got {[(s['name'], s['status']) for s in suites]}")
cases = suites[0].get("testcases", [])
expected = 7
passed = [c for c in cases if c.get("status") == "passed"]
if len(passed) != expected or len(cases) != expected:
    sys.exit(f"expected {expected} passed cases, got {[(c.get('identifier'), c.get('status')) for c in cases]}")
print(f"update agent native_sim: {len(passed)} cases passed (software evidence, no board)")
PY
