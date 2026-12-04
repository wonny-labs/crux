#!/usr/bin/env bash
# Test-only embedded libc at the revision that west.yml pins for picolibc (no upgrade here).
#   bootstrap-networking-tests.sh              fetch or check the checkout and print its path
#   bootstrap-networking-tests.sh --revision   print the pinned revision only
set -euo pipefail
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
revision="$(awk '/^ *- name: /{p = ($3 == "picolibc")} p && $1 == "revision:" {print $2; exit}' "$repo/west.yml")"
if [[ ! "$revision" =~ ^[0-9a-f]{40}$ ]]; then
    printf 'west.yml names no full picolibc revision: %s\n' "$repo/west.yml" >&2
    exit 1
fi
if [[ "${1:-}" == --revision ]]; then
    printf '%s\n' "$revision"
    exit 0
fi
: "${CRUX_CACHE_DIR:?Set CRUX_CACHE_DIR to the external dependency cache}"
module="${CRUX_PICOLIBC_MODULE:-$CRUX_CACHE_DIR/networking/picolibc}"
if [[ ! -d "$module/.git" ]]; then
    mkdir -p "$module"
    git init -q "$module"
    git -C "$module" fetch --depth 1 https://github.com/zephyrproject-rtos/picolibc.git "$revision"
    git -C "$module" checkout --detach FETCH_HEAD
fi
if [[ "$(git -C "$module" rev-parse HEAD)" != "$revision" ]] ||
    [[ -n "$(git -C "$module" status --porcelain)" ]]; then
    printf 'Networking test Picolibc must be clean at %s: %s\n' "$revision" "$module" >&2
    exit 1
fi
printf '%s\n' "$module"
