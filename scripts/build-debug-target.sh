#!/usr/bin/env bash
set -euo pipefail

# The board is the argument, else CRUX_BOARD_TARGET, else west's build.board (`west config
# build.board <board>`), else the default board below: the order of scripts/framework/build-board.sh.
default_board='mimxrt1060_evk@B//qspi'
# The link to the last successful build, whatever its board; the VS Code tasks and profiles use it.
link_name='current'

usage() {
    printf 'Usage: %s [<board-target>] [--app <application-dir>] [--debug-optimizations]\n' "$0" >&2
    printf '       %s [<board-target>] --clean\n' "$0" >&2
    exit 2
}

board=""
if [[ $# -ge 1 && "$1" != -* ]]; then
    [[ -n "$1" ]] || usage
    board="$1"
    shift
fi
clean=0
if [[ $# -ge 1 && "$1" == --clean ]]; then
    [[ $# -eq 1 ]] || usage
    clean=1
    shift
fi

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
# shellcheck source=lib/board.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib/board.sh"
board="${board:-$(crux_board_target "")}"
if [[ -z "$board" ]]; then
    board="$( (cd "$workspace" && west config build.board) 2>/dev/null || true)"
    board="${board:-$default_board}"
fi
# board[@revision][/qualifiers]: the name becomes a folder below build/zephyr.
board_key="$(crux_board_key "$board")"
if [[ ! "$board" =~ ^[A-Za-z0-9_]+(@[A-Za-z0-9_.]+)?(/[A-Za-z0-9_]*)*$ || "$board_key" == "$link_name" ]]; then
    printf '%s: %s is not a board target (board[@revision][/soc[/variant]])\n' "${0##*/}" "$board" >&2
    exit 2
fi
current_link="$repo/build/zephyr/$link_name"

# Clean needs neither Linux nor west: delete the board's debug builds, and the link if it points into them.
if [[ "$clean" -eq 1 ]]; then
    target="$(readlink "$current_link" 2>/dev/null || true)"
    if [[ -n "$target" && ( "$target" == "$board_key" || "$target" == "$board_key"--* ) ]]; then
        rm -f -- "$current_link"
    fi
    rm -rf -- "$repo/build/zephyr/$board_key" "$repo/build/zephyr/$board_key"--*
    exit 0
fi

if [[ "$(uname -s)" != Linux ]]; then
    printf 'Zephyr firmware builds are configured for Linux only; reopen this repository in the Dev Container.\n' >&2
    exit 2
fi

app="$repo/samples/time/shell/zephyr"
custom_app=0
debug_optimizations=0
while [[ $# -gt 0 ]]; do
    case "$1" in
        --app)
            [[ $# -ge 2 && -n "$2" ]] || usage
            app="$2"
            custom_app=1
            shift 2
            ;;
        --debug-optimizations)
            debug_optimizations=1
            shift
            ;;
        *)
            usage
            ;;
    esac
done

if [[ "$custom_app" -eq 1 ]]; then
    if [[ ! -f "$app/CMakeLists.txt" ]]; then
        printf 'No CMakeLists.txt in the application directory: %s\n' "$app" >&2
        exit 2
    fi
    app="$(cd "$app" && pwd -P)"
fi

zephyr="$workspace/zephyr"
# With neither option the build directory is build/zephyr/<board>. --app and
# --debug-optimizations each add a part to the name, so a reused directory never carries a
# stale choice. The VS Code profiles do not name this directory: they debug the
# current link that is updated after every successful build (see below).
build_key="$board_key"
# The application part of the name follows the rule of the board key.
if [[ "$custom_app" -eq 1 ]]; then
    repo_real="$(cd "$repo" && pwd -P)"
    case "$app" in
        "$repo_real"/*) app_key="$(crux_board_key "${app#"$repo_real"/}")" ;;
        *) app_key="$(crux_board_key "$app")" ;;
    esac
    build_key="$build_key--$app_key"
fi
if [[ "$debug_optimizations" -eq 1 ]]; then
    build_key="$build_key--og"
fi
build_dir="$repo/build/zephyr/$build_key"

if [[ ! -f "$workspace/.west/config" || ! -f "$zephyr/zephyr-env.sh" ]]; then
    printf 'Run scripts/bootstrap-zephyr.sh before building firmware.\n' >&2
    exit 2
fi

printf 'Incremental board build: %s\n' "$board"
printf 'Application:          %s\n' "$app"
if [[ "$debug_optimizations" -eq 1 ]]; then
    printf 'Optimisation:         -Og (CONFIG_DEBUG_OPTIMIZATIONS); not verification evidence\n'
fi
printf 'Build directory:      %s\n' "$build_dir"

# A development build invalidates the previous verification bundle, even on failure.
rm -f "$build_dir/provenance.json"

# Extra CMake arguments force west to reconfigure. Supply them only when creating
# the build system; Ninja tracks source/configuration changes on later launches.
cmake_args=()
if [[ ! -f "$build_dir/build.ninja" ]]; then
    cmake_args=(-- -DZEPHYR_EXTRA_MODULES="$repo" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
    if [[ "$debug_optimizations" -eq 1 ]]; then
        cmake_args+=(-DEXTRA_CONF_FILE="$repo/scripts/debug-optimizations.conf")
    fi
fi

# Disable pristine builds so repeated F5 launches reuse CMake/Ninja outputs.
(cd "$workspace" && west build --pristine=never -b "$board" -d "$build_dir" \
    "$app" "${cmake_args[@]}")

"$repo/scripts/select-clangd-database.sh" "$build_dir"

elf="$build_dir/zephyr/zephyr.elf"
if [[ ! -f "$elf" ]]; then
    printf 'Expected firmware ELF was not produced: %s\n' "$elf" >&2
    exit 1
fi

# The VS Code profiles debug the ELF behind this link, so they follow the last successful
# build, whichever board and application it was. Replace it atomically: a failed build
# never gets here and leaves the previous link.
current_tmp="$current_link.tmp.$$"
ln -sfn "$build_key" "$current_tmp"
mv -Tf "$current_tmp" "$current_link"

printf '\nFirmware ELF ready for a debug profile:\n%s\n' "$elf"
sha256sum "$elf"
printf 'Current build link:   %s\n' "$current_link"
