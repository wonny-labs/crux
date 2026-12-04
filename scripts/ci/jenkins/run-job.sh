#!/usr/bin/env bash
# Jenkins only: prepare the Dev Container image for one job of scripts/ci/checks.toml, then run
# that job's checks of the tier with scripts/ci/run-tier.sh. The root Jenkinsfile calls it once
# per stage; the GitHub workflows prepare their runners in their own steps with the same pins.
#
#   scripts/ci/jenkins/run-job.sh JOB      (the tier comes from $TIER, default auto)
#
# The repository must be checked out as <workspace>/crux. A framework job (framework-*) also gets its
# west workspace from scripts/ci/prepare-job.sh. See docs/ci.md#jenkins.
set -euo pipefail
job=${1:-}
if [[ -z "$job" || $# -ne 1 ]]; then
    printf 'Usage: %s JOB (see scripts/ci/run-tier.sh --list-jobs)\n' "$0" >&2
    exit 2
fi
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
cd "$repo"
tier=${TIER:-auto}
export CRUX_WORKSPACE=${CRUX_WORKSPACE:-$(dirname "$repo")}

scripts/ci/run-tier.sh "$tier" --job "$job" --plan
if [[ "$(scripts/ci/run-tier.sh "$tier" --job "$job" --count)" == 0 ]]; then
    exit 0
fi

# The Python tools of each job, as pinned in the GitHub workflows. The framework jobs take theirs
# from scripts/ci/requirements-tools.txt; framework-devcontainer runs on the agent and builds its
# own image with scripts/ci/devcontainer-exec.sh.
case "$job" in
    framework-devcontainer) tools="" ;;
    framework-*) tools="-r scripts/ci/requirements-tools.txt" ;;
    host | host-*) tools="cmake==3.28.4 ninja==1.11.1 clang-format==18.1.8 west==1.5.0 pyyaml==6.0.3" ;;
    zephyr-*) tools="cmake==3.28.4 ninja==1.11.1 west==1.5.0 clang-format==18.1.8" ;;
    psa-*) tools="cmake==3.28.4 ninja==1.11.1 west==1.5.0" ;;
    coverage-host) tools="cmake==3.28.4 ninja==1.11.1 gcovr==8.3" ;;
    coverage-native-sim) tools="cmake==3.28.4 ninja==1.11.1 west==1.5.0 gcovr==8.3" ;;
    docs | hab-signing | web-*) tools="" ;;
    *)
        printf 'error: scripts/ci/jenkins/run-job.sh does not know job %s. Add its set-up here. See docs/ci.md#jenkins.\n' "$job" >&2
        exit 2
        ;;
esac

need() {
    if ! command -v "$1" >/dev/null 2>&1; then
        printf 'error: job %s needs %s on the agent, and it is missing. See docs/ci.md#jenkins.\n' "$job" "$1" >&2
        exit 2
    fi
}

if [[ -n "$tools" ]]; then
    python3 -m venv "$CRUX_WORKSPACE/.crux-tools"
    # shellcheck disable=SC2086 # the pins and options are separate words
    "$CRUX_WORKSPACE/.crux-tools/bin/pip" install --disable-pip-version-check $tools
    export PATH="$CRUX_WORKSPACE/.crux-tools/bin:$PATH"
    export CRUX_PYTHON="$CRUX_WORKSPACE/.crux-tools/bin/python"
fi

case "$job" in
    framework-devcontainer)
        need docker
        ;;
    framework-*)
        # The framework jobs build with the compiler of their GitHub runner, not the clang-18 that
        # the Jenkinsfile sets for the Crux jobs, and find Zephyr in their own west workspace.
        unset CC CXX
        export ZEPHYR_BASE="$CRUX_WORKSPACE/zephyr"
        if [[ "$job" == framework-boundary ]]; then
            # The pins of the Crux product include check, from the data file that a test keeps equal
            # to the job env of .github/workflows/framework.yml.
            eval "$(python3 - <<'PY'
import json, shlex
pins = json.load(open("scripts/framework/include-check-pins.json"))
checker = pins["files"]["templates/product/check_domain_includes.py"]
wrapper = pins["files"]["templates/product/style/check-includes.sh"]
for key, value in (("CHECK_COMMIT", pins["commit"]), ("CHECK_SHA256", checker),
                   ("KIT_COMMIT", pins["commit"]), ("CHECKER_SHA256", checker),
                   ("WRAPPER_SHA256", wrapper)):
    print(f"export {key}={shlex.quote(value)}")
PY
)"
        fi
        scripts/ci/prepare-job.sh "$job"
        ;;
    zephyr-* | coverage-native-sim)
        scripts/bootstrap-zephyr.sh --install-sdk
        ;;
    psa-*)
        (cd "$CRUX_WORKSPACE" && west init -l "$repo" && west config manifest.project-filter -- +mbedtls,+tf-psa-crypto)
        scripts/bootstrap-zephyr.sh --install-sdk
        ;;
    coverage-host)
        need llvm-cov-18
        ;;
    web-browser)
        need npm
        need google-chrome
        ;;
    web-*)
        need npm
        ;;
esac

if [[ "$job" == framework-devcontainer ]]; then
    # Its checks run as root in containers of the Dev Container image (scripts/ci/devcontainer-exec.sh),
    # so the files they write in the stage folder belong to root, and the stage deletes the folder as
    # the agent user. They go back to that user once, after the last check: between checks they stay
    # root's, because git in the next root container refuses repositories that another user owns.
    status=0
    scripts/ci/run-tier.sh "$tier" --job "$job" || status=$?
    docker run --rm -v "$CRUX_WORKSPACE:/workspace" --entrypoint chown crux-dev -R "$(id -u):$(id -g)" /workspace \
        || printf 'error: the files of %s could not be given back to the agent user; the stage cannot delete them. See docs/ci.md#jenkins.\n' "$CRUX_WORKSPACE" >&2
    exit "$status"
fi
exec scripts/ci/run-tier.sh "$tier" --job "$job"
