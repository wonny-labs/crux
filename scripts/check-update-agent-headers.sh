#!/usr/bin/env bash
# Build only, on native_sim/native/64 (tests/update_agent/zephyr_headers): MCUboot's bootutil
# headers and the private headers of the image state and update agent components are reachable
# from no include directory that their Zephyr targets export, and the image state provider's boot
# data reader over blinfo_lookup() compiles. Nothing runs: no board, no bootloader.
#
# Needs TF-PSA-Crypto (crux-secure-management west group) and MCUboot (crux-boot west group). Run
# outside CI it changes the local workspace like scripts/test-update-agent-native.sh: it adds
# +crux-boot to manifest.group-filter and fetches the mcuboot project.
set -euo pipefail

if [[ "$(uname -s)" != Linux ]]; then
    printf 'Zephyr tests are configured for Linux only; reopen this repository in the Dev Container.\n' >&2
    exit 2
fi

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
out="${CRUX_UPDATE_AGENT_HEADERS_OUT:-$repo/build/zephyr/twister-update-agent-headers}"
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

filter="$(cd "$workspace" && west config manifest.group-filter 2>/dev/null || true)"
if [[ ",$filter," != *",+crux-boot,"* ]]; then
    (cd "$workspace" && west config manifest.group-filter -- "${filter:+$filter,}+crux-boot")
fi
(cd "$workspace" && west update mcuboot)

export ZEPHYR_BASE="$workspace/zephyr"
export ZEPHYR_TOOLCHAIN_VARIANT=host
mkdir -p "$(dirname "$out")"
# A probe that reaches a forbidden header stops the build with #error, so the build fails.
(cd "$workspace" && west twister -p native_sim/native/64 -T "$repo/tests/update_agent/zephyr_headers" \
    --build-only -O "$out" --inline-logs)

# The one configuration must have built, and its compile database must name the boot data reader
# and the four probes: a check that compiled none of them would prove nothing.
python3 - "$out" <<'PY'
import json, sys
from pathlib import Path

out = Path(sys.argv[1])
suites = json.load(open(out / "twister.json"))["testsuites"]
if len(suites) != 1 or suites[0].get("status") != "not run":
    sys.exit(f"expected one built configuration, got {[(s['name'], s.get('status')) for s in suites]}")
databases = list(out.rglob("compile_commands.json"))
if len(databases) != 1:
    sys.exit(f"expected one compile database under {out}, found {len(databases)}")
files = [Path(entry["file"]).name for entry in json.load(open(databases[0]))]
probes = files.count("header_probe.c")
if "image_state_blinfo.c" not in files:
    sys.exit("image_state_blinfo.c was not compiled")
if probes != 4:
    sys.exit(f"expected 4 header probes, compiled {probes}")
print("update agent header privacy: 4 probes and image_state_blinfo.c compiled (build only, no board)")
PY
