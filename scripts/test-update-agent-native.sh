#!/usr/bin/env bash
# The update agent on native_sim/native/64 over its Zephyr providers and the real MCUboot bootutil
# library (tests/update_agent/zephyr): a confirmed test boot, a revert, refused images, the change
# of the image signing key to the standby key, the version rule against the bootloader model (case
# V2), the NVS record with a cut at every byte, a corrupt record, and power cuts across a whole
# attempt. A second configuration repeats them with the
# security counter check and adds its cases. A third runs the same cases with the slots on the eMMC
# model at a write block of 512 (no power cuts there, which reach only the flash simulator) and a
# geometry case. Another keeps the counter store, the attempt record and a data partition on the
# eMMC model as well, and checks that a settings erase, a format or an erase of the data partition
# leaves the counter store unchanged. The last, all_options, adds the provisioned-product option
# and an image that imgtool signs at build time. Software evidence only: no board, no bootloader
# binary, no power fixture. The test images are signed with keys that the suite generates at run
# time, or that imgtool generates at build time in a temporary folder; no key is read or stored.
#
# Needs TF-PSA-Crypto (crux-secure-management west group) and MCUboot (crux-boot west group). Run
# outside CI it changes the local workspace like scripts/test-boot-composition.sh: it adds +crux-boot
# to manifest.group-filter, fetches the mcuboot project and pip-installs the MCUboot requirements
# into $CRUX_PYTHON (python3 by default).
set -euo pipefail

if [[ "$(uname -s)" != Linux ]]; then
    printf 'Zephyr tests are configured for Linux only; reopen this repository in the Dev Container.\n' >&2
    exit 2
fi

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
python="${CRUX_PYTHON:-python3}"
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

# The all_options configuration signs a test image with imgtool while it builds, and imgtool
# imports packages that the Zephyr requirements do not list. The MCUboot checkout names them for
# its own revision, as scripts/test-boot-composition.sh installs them.
"$python" -m pip install --disable-pip-version-check --no-cache-dir \
    -r "$workspace/bootloader/mcuboot/scripts/requirements.txt" \
    -c "$repo/scripts/requirements-constraints.txt"

export ZEPHYR_BASE="$workspace/zephyr"
export ZEPHYR_TOOLCHAIN_VARIANT=host
mkdir -p "$(dirname "$out")"
(cd "$workspace" && west twister -j 2 -p native_sim/native/64 -T "$repo/tests/update_agent/zephyr" \
    -O "$out" --inline-logs)

# Every configuration must have run and passed with at least one case, and every case with it.
mkdir -p "$(dirname "$summary")"
python3 - "$out/twister.json" "$summary" <<'PY'
import json, sys
suites = json.load(open(sys.argv[1]))["testsuites"]
with open(sys.argv[2], "w") as summary:
    for s in suites:
        for c in s.get("testcases", []):
            summary.write(f"{s['name']} {c.get('identifier')} {c.get('status')}\n")
# The configurations differ in their cases. The emmc configuration has the 512-byte geometry case in
# place of the power-cut case. The counter configuration adds the counter cases. The
# emmc_counter_store configuration has both changes, leaves out the record cut case and adds the
# cases of the counter store beside the data partition. The all_options configuration replaces the
# provisioning case with the provisioned-product option's refusals of an empty and of a damaged
# store, and adds the case of the image that imgtool signed at build time.
expected = {
    "crux.update_agent.native.tf_psa_crypto",
    "crux.update_agent.native.tf_psa_crypto.counter",
    "crux.update_agent.native.tf_psa_crypto.emmc",
    "crux.update_agent.native.tf_psa_crypto.record_flash",
    "crux.update_agent.native.tf_psa_crypto.emmc_counter_store",
    "crux.update_agent.native.tf_psa_crypto.all_options",
}
found = {s["name"].rsplit("/", 1)[-1]: s for s in suites}
if len(suites) != len(expected) or set(found) != expected:
    sys.exit(f"expected configurations {sorted(expected)}, got {[(s['name'], s['status']) for s in suites]}")
for name in sorted(expected):
    s = found[name]
    cases = s.get("testcases", [])
    if s["status"] != "passed" or not cases or any(c.get("status") != "passed" for c in cases):
        sys.exit(f"{name}: expected at least one case and every case passed, got {s['status']} "
                 f"{[(c.get('identifier'), c.get('status')) for c in cases]}")
    print(f"update agent native_sim {name}: {len(cases)} cases passed (software evidence, no board)")
PY
