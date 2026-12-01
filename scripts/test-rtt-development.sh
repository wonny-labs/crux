#!/usr/bin/env bash
# Cross-build the RTT development images of docs/rtt-development-console.md and check the release rule.
# Build only: nothing is flashed, attached, reset or run on a board.
#
# It builds the Time sample for the board with -S crux-rtt-log, with -S crux-rtt-shell, with both, and
# without either. The three development images must set CONFIG_CRUX_DEVELOPMENT_IMAGE and RTT, and use
# separate channels. scripts/check-release-rtt.py must refuse them by default and pass them only with
# --allow-development. The plain image must pass the check with --config and --elf.
# A build that sets CONFIG_USE_SEGGER_RTT without the mark must stop at configuration.
#
# Run outside CI it changes the local workspace: it adds +crux-rtt to manifest.group-filter and fetches
# the segger project.
set -euo pipefail
if [[ "$(uname -s)" != Linux ]]; then
    printf 'The RTT development image check needs the Linux development environment.\n' >&2
    exit 2
fi
repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
# shellcheck source=lib/board.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib/board.sh"
board="$(crux_board_target 'mimxrt1060_evk@B//qspi')"
crux_board_require "$board" 'mimxrt1060_evk@B//qspi'
app="$repo/samples/time/shell/zephyr"
build="$repo/build/zephyr/rtt-development-$(crux_board_tag "$board")"
fail() {
    printf 'RTT development image check failed: %s\n' "$1" >&2
    exit 1
}
# CMake word-wraps message(FATAL_ERROR) text, so collapse whitespace before matching the refusal.
refusal_names_the_mark() {
    tr -s '[:space:]' ' ' < "$1" | grep -q 'only an image with CONFIG_CRUX_DEVELOPMENT_IMAGE=y'
}
if [[ ! -f "$workspace/.west/config" || ! -d "$workspace/zephyr" ]]; then
    printf 'Run scripts/bootstrap-zephyr.sh before the RTT development image check.\n' >&2
    exit 2
fi
# segger is the plain project in the optional group crux-rtt. This enables the group the way a
# workspace owner would, keeping a filter that is already set, and fetches only that project.
filter="$(cd "$workspace" && west config manifest.group-filter 2>/dev/null || true)"
if [[ ",$filter," != *",+crux-rtt,"* ]]; then
    (cd "$workspace" && west config manifest.group-filter -- "${filter:+$filter,}+crux-rtt")
fi
(cd "$workspace" && west update segger)
export ZEPHYR_BASE="$workspace/zephyr"

build_image() {
    local name="$1"
    shift
    printf '\nBuilding %s for %s.\n' "$name" "$board"
    (cd "$workspace" && west build -p always -b "$board" -d "$build/$name" "$app" "$@" \
        -- -DZEPHYR_EXTRA_MODULES="$repo")
}
config_has() {
    grep -qx "$2" "$build/$1/zephyr/.config" || fail "$1: $2 is not in its .config"
}
config_lacks() {
    if grep -q "$2" "$build/$1/zephyr/.config"; then
        fail "$1: its .config sets $2"
    fi
}

build_image log -S crux-rtt-log
build_image shell -S crux-rtt-shell
build_image both -S crux-rtt-log -S crux-rtt-shell
build_image plain

for name in log shell both; do
    config_has "$name" CONFIG_CRUX_DEVELOPMENT_IMAGE=y
    config_has "$name" CONFIG_USE_SEGGER_RTT=y
    if python3 "$repo/scripts/check-release-rtt.py" --config "$build/$name/zephyr/.config" >/dev/null 2>&1; then
        fail "$name: the release check passes a development image"
    fi
    python3 "$repo/scripts/check-release-rtt.py" --config "$build/$name/zephyr/.config" --allow-development \
        | grep -qx 'OK: development image, allowed by --allow-development' \
        || fail "$name: the check with --allow-development does not report a development image"
done
config_has log CONFIG_LOG_BACKEND_RTT=y
config_has log CONFIG_LOG_BACKEND_RTT_BUFFER=0
config_lacks log '^CONFIG_SHELL_BACKEND_RTT=y'
config_has shell CONFIG_SHELL_BACKEND_RTT=y
config_has shell CONFIG_SHELL_BACKEND_RTT_BUFFER=1
config_has both CONFIG_LOG_BACKEND_RTT_BUFFER=0
config_has both CONFIG_SHELL_BACKEND_RTT_BUFFER=1

# The release image: no RTT in its configuration and no RTT control block in its ELF.
config_lacks plain '^CONFIG_CRUX_DEVELOPMENT_IMAGE=y'
nm="$(sed -n 's/^CMAKE_NM:[A-Z]*=//p' "$build/plain/CMakeCache.txt")"
[[ -x "$nm" ]] || fail "the build names no nm: $nm"
NM="$nm" python3 "$repo/scripts/check-release-rtt.py" --config "$build/plain/zephyr/.config" \
    --elf "$build/plain/zephyr/zephyr.elf" || fail "the plain image does not pass check-release-rtt.py"
# The development image's ELF does hold the control block, so the inspection would see it.
# Save the listing first: under pipefail, `nm | grep -q` fails when grep stops early and nm gets SIGPIPE.
symbols="$build/both/zephyr/zephyr.nm.txt"
"$nm" "$build/both/zephyr/zephyr.elf" > "$symbols" || fail "both: nm cannot list the development image"
grep -q ' _SEGGER_RTT$' "$symbols" \
    || fail "both: the development image has no _SEGGER_RTT, so the release inspection proves nothing"

# The rule: RTT without the mark stops at configuration.
printf '\nConfiguring an unmarked image with RTT, which must be refused.\n'
log="$build/refused.log"
if (cd "$workspace" && west build -p always -b "$board" -d "$build/refused" "$app" --cmake-only \
        -- -DZEPHYR_EXTRA_MODULES="$repo" -DCONFIG_USE_SEGGER_RTT=y) >"$log" 2>&1; then
    fail "an unmarked image with CONFIG_USE_SEGGER_RTT=y configured"
fi
refusal_names_the_mark "$log" \
    || fail "the refusal does not name the mark; see $log"
printf '\nRTT development image check passed for %s.\n' "$board"
