#!/usr/bin/env bash
# Check the patch style of the C lines that this CI run's change touches:
#
#   scripts/ci/check-patch-range.sh [CHECKER]
#
# CHECKER is the patch-style script to run, scripts/check-patch.sh by default; the framework job
# framework-patch-style passes scripts/framework/check-patch.sh. scripts/ci/run-tier.sh sets
# CRUX_CI_DIFF_BASE to the commit it compared the change with. A post-merge run must have that base;
# a run without one, such as a manual or nightly run, checks the latest commit only. See docs/ci.md.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."
checker=${1:-scripts/check-patch.sh}
base=${CRUX_CI_DIFF_BASE:-}
if [[ -z "$base" ]]; then
    if [[ "${CRUX_CI_EVENT:-}" == post-merge ]]; then
        printf 'Missing previous push SHA for complete patch-style comparison. Rerun with CRUX_CI_BASE set to the previous commit of the branch. See docs/ci.md#comparison-base.\n' >&2
        exit 2
    fi
    base=HEAD^
fi
exec "$checker" "$base" HEAD
