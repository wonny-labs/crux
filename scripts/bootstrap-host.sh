#!/usr/bin/env bash
# Configure, build and test the Linux Host preset online; the configure fetches GoogleTest into the
# cache, so that scripts/check-host.sh can later run offline. CI runs it this way.
#
#   scripts/bootstrap-host.sh [--configure-only]
#
# --configure-only configures and selects the clangd compilation database, and builds and tests
# nothing: scripts/bootstrap.sh uses it when the Dev Container is created, and
# scripts/check-host.sh builds and tests afterwards.
set -euo pipefail

if [[ $# -gt 1 || ( $# -eq 1 && "${1:-}" != "--configure-only" ) ]]; then
    printf 'Usage: %s [--configure-only]\n' "$0" >&2
    exit 2
fi

if [[ "$(uname -s)" != Linux ]]; then
    printf 'Host CMake builds are configured for Linux only; reopen this repository in the Dev Container.\n' >&2
    exit 2
fi

repo="$(git rev-parse --show-toplevel)"
host_preset="${CRUX_HOST_PRESET:-host-debug}"
cache_dir="${CRUX_CACHE_DIR:-${repo}/../.crux-cache}"
export CRUX_CACHE_DIR="$cache_dir"
mkdir -p "$cache_dir/cmake"

cmake --preset "$host_preset" -S "$repo"
if [[ "${1:-}" == "--configure-only" ]]; then
    "$repo/scripts/select-clangd-database.sh" "$repo/build/linux/${host_preset#host-}"
    printf 'Configured %s. Build and test it with scripts/check-host.sh\n' "$host_preset"
    exit 0
fi
cmake --build --preset "$host_preset"
"$repo/scripts/select-clangd-database.sh" "$repo/build/linux/${host_preset#host-}"
ctest --preset "$host_preset" \
    --output-junit "$repo/build/linux/${host_preset#host-}/ctest-junit.xml"
