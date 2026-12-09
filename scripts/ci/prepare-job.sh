#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Prepare the west workspace of one framework job of scripts/ci/checks.toml before its checks run:
#
#   scripts/ci/prepare-job.sh JOB
#
# The GitHub workflows and scripts/ci/jenkins/run-job.sh call it after they installed the job's
# tools, and only when the tier selected a check of the job. The clone must be the folder
# crux in the west workspace folder. The workspace comes from scripts/ci/west-framework.yml,
# Crux's manifest without the wolf projects. A job whose checks set up their own workspace, or
# need none, prepares nothing here. See docs/ci.md#framework-jobs.
set -euo pipefail
job=${1:-}
if [[ -z "$job" || $# -ne 1 ]]; then
    printf 'Usage: %s JOB (see scripts/ci/run-tier.sh --list-jobs)\n' "$0" >&2
    exit 2
fi
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
if [[ "$(basename "$repo")" != crux ]]; then
    printf 'error: the clone must be the folder crux in the west workspace folder, and it is %s. See docs/ci.md#framework-jobs.\n' "$(basename "$repo")" >&2
    exit 2
fi
cd "$(dirname "$repo")"

# The workspace of the product: west init, west update, then the Python requirements of Zephyr.
fetch_workspace() {
    west init -l --mf scripts/ci/west-framework.yml crux
    west update
    python -m pip install -r zephyr/scripts/requirements-base.txt \
        -c crux/scripts/requirements-constraints.txt "$@"
}

install_sdk() {
    crux/scripts/ci/install-sdk.sh zephyr
}

case "$job" in
    framework-tooling | framework-host-OFF | framework-host-ON | framework-static | framework-patch-style | framework-devcontainer | framework-rebuild | framework-release | framework-product-integration | framework-template)
        ;;
    framework-pins)
        west init -l --mf scripts/ci/west-framework.yml crux
        west update
        ;;
    framework-boundary)
        # Crux is the manifest repository, so the checks find it at ../crux without a fetch.
        west init -l --mf scripts/ci/west-framework.yml crux
        ;;
    framework-base)
        # The default update only. The checks switch the Mbed TLS group on after they checked the
        # project list, fetch the modules with the Zephyr requirements, then install the SDK.
        west init -l --mf scripts/ci/west-framework.yml crux
        west update
        ;;
    framework-budget-base)
        # The checks switch the Mbed TLS group on and fetch its modules, then install the SDK.
        fetch_workspace
        ;;
    framework-minimal | framework-budget-*)
        fetch_workspace
        install_sdk
        ;;
    *)
        printf 'error: scripts/ci/prepare-job.sh does not know job %s. Add its set-up here. See docs/ci.md#framework-jobs.\n' "$job" >&2
        exit 2
        ;;
esac
