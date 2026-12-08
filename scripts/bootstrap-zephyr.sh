#!/usr/bin/env bash
set -euo pipefail

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
cache_dir="${CRUX_CACHE_DIR:-${repo}/../.crux-cache}"
python_bin="${CRUX_PYTHON:-python3}"
if [[ $# -gt 1 || ( $# -eq 1 && "${1:-}" != "--install-sdk" ) ]]; then
    printf 'Usage: %s [--install-sdk]\n' "$0" >&2
    exit 2
fi
# crux-pilot is the deprecated folder name of clones made before the rename, accepted with a note.
if [[ "$repo" == "$workspace/crux-pilot" ]]; then
    printf 'note: the folder name crux-pilot is deprecated; rename the folder to crux. See %s\n' \
        'docs/getting-started.md#2-folder-layout' >&2
elif [[ "$repo" != "$workspace/crux" ]]; then
    printf 'Expected repo at %s/crux; got %s\n' "$workspace" "$repo" >&2
    exit 2
fi
if ! command -v west >/dev/null 2>&1; then
    printf 'west is required. Install the pinned version with: python3 -m pip install west==1.5.0\n' >&2
    exit 2
fi

if [[ ! -f "$workspace/.west/config" ]]; then
    (cd "$workspace" && west init -l "$repo")
fi
# --narrow fetches only the pinned revisions, not every branch and tag of each project. Git
# prints no progress when its output is not a terminal, so the fetch looks stuck; -o=--progress
# forces it, except in CI, where it would fill the log.
update_args=(--narrow)
if [[ -z "${CI:-}" ]]; then
    update_args+=(-o=--progress)
fi
(cd "$workspace" && west update "${update_args[@]}")
"$python_bin" -m pip install --disable-pip-version-check --no-cache-dir \
    -r "$workspace/zephyr/scripts/requirements-base.txt" \
    -r "$workspace/zephyr/scripts/requirements-build-test.txt" \
    -r "$workspace/zephyr/scripts/requirements-run-test.txt" \
    -c "$repo/scripts/requirements-constraints.txt" \
    west==1.5.0
printf '\nWorkspace: %s\n' "$(cd "$workspace" && west topdir)"
printf 'Zephyr:    %s\n' "$workspace/zephyr"
if [[ "${1:-}" == "--install-sdk" ]]; then
    sdk_args=(--version 1.0.1 --install-base "$cache_dir/sdk" --gnu-toolchains arm-zephyr-eabi)
    # West looks up SDK releases through the GitHub REST API. Unauthenticated
    # requests share a low rate limit on CI runners. Use a token when one is given.
    if [[ -n "${CRUX_GITHUB_TOKEN:-}" ]]; then
        sdk_args+=(--personal-access-token "$CRUX_GITHUB_TOKEN")
    fi
    # GitHub Releases sometimes answers 5xx for a while (sha256.sum, the SDK archive, the toolchain).
    # Repeat the install a few times on such a failure only; a checksum mismatch, a 4xx or a TLS
    # failure stops it. Exception: setup.sh hides the cause of a failed toolchain download, so any
    # such failure is repeated, a 4xx or a TLS failure included.
    # A repeat is safe: west downloads into a temporary directory that it removes, and moves the SDK
    # into place only after the checksum matched; the SDK's setup.sh removes a partial toolchain
    # download, creates the toolchain directory only after it, and skips a toolchain already there.
    # No new attempt starts after 600 s. One attempt is not interrupted: on 8 November the toolchain
    # download of one job ran for 2.6 minutes before it failed.
    (cd "$workspace/zephyr" && "$python_bin" "$repo/scripts/retry_transient.py" --deadline 600 -- \
        west sdk install "${sdk_args[@]}")
elif [[ $# -eq 0 ]]; then
    printf 'Next, with enough free disk, install the Zephyr SDK 1.0.1: scripts/bootstrap-zephyr.sh --install-sdk\n'
else
    exit 0
fi
