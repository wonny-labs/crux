#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The Budget check of one build configuration: build it with the Zephyr baseline gate required,
# check that the configuration is what was built, then collect its static resource use, check it
# against tests/framework/fixture/image/budgets/limits.json, compare it with the size baseline
# tests/framework/fixture/image/budgets/baseline.json (advisory, never fails) and summarise it.
# It prints the numbers to the log, and on GitHub also to the job summary.
# No image, ELF or map file is uploaded, because the repository publishes hashes only.
#
# The job env of the Budget jobs in scripts/ci/checks.toml gives BOARD, CONFIG (the configuration
# name), CONF (the fragments), OVERLAY (the overlays) and REQUIRE (the options that the build must
# have resolved). It runs in the west workspace folder, beside the clone crux.
set -eo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../../.."
export ZEPHYR_BASE="$PWD/zephyr"
: "${BOARD:?}" "${CONFIG:?}"

# Build the configuration with the baseline gate required.
build="crux/build/$CONFIG"
mkdir -p "$build/budget"
args=(-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON)
if [ -n "$CONF" ]; then args+=("-DEXTRA_CONF_FILE=$CONF"); fi
if [ -n "$OVERLAY" ]; then args+=("-DEXTRA_DTC_OVERLAY_FILE=$OVERLAY"); fi
west build -p always -b "$BOARD" -d "$build" crux/tests/framework/fixture/image -- \
  "${args[@]}" 2>&1 | tee "$build/budget/build.log"
west build -d "$build" -t rom_report > "$build/budget/rom_report.log" 2>&1
west build -d "$build" -t ram_report > "$build/budget/ram_report.log" 2>&1

# Check that the configuration is what was built.
# An unmet Kconfig dependency only warns, so an image could build without the capability.
for option in $REQUIRE; do
  grep -qxF "$option" "crux/build/$CONFIG/zephyr/.config" || {
    echo "missing $option: the capability was not built" >&2
    exit 1
  }
done

# Collect, check and summarise.
python crux/scripts/framework/budgets/collect.py --build-dir "$build" \
  --config "$CONFIG" --out measurement.json
{
  echo "### $CONFIG"
  python - <<'PY'
import json, sys
sys.path.insert(0, "crux/scripts/framework/budgets")
import check
print(check.table(json.load(open("measurement.json"))))
PY
  echo '```json'
  cat measurement.json
  echo '```'
  echo "Run-time values (stack use, heap peaks, timing) are not measured."
} | tee -a "${GITHUB_STEP_SUMMARY:-/dev/null}"
# The size delta against the committed baseline is advisory: it warns and never fails the job.
python crux/scripts/framework/budgets/delta.py --measurement measurement.json \
  --baseline crux/tests/framework/fixture/image/budgets/baseline.json \
  | tee -a "${GITHUB_STEP_SUMMARY:-/dev/null}" || echo "warning: the size delta was not compared"
# The ROM and RAM table per area is advisory too: it never fails the job.
python crux/scripts/framework/budgets/components.py --build-dir "$build" \
  | tee -a "${GITHUB_STEP_SUMMARY:-/dev/null}" || echo "warning: the footprint per area was not printed"
python crux/scripts/framework/budgets/check.py --measurement measurement.json \
  --limits crux/tests/framework/fixture/image/budgets/limits.json
