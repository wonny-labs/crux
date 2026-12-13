#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Check, on the host, the folder that the Dev Container mounts. .devcontainer/devcontainer.json runs it as
# its initializeCommand, before the container is created and on every start:
#
#   bash scripts/check-devcontainer-parent.sh [<clone folder>]
#
# The container mounts the parent folder of the clone (${localWorkspaceFolder}/..) at /workspace, and
# scripts/bootstrap-zephyr.sh writes .west, zephyr/ and modules/ into it. So the parent folder must not
# be the root directory, the home directory or a folder that holds the home directory. Neither it nor a
# folder in it may hold home-directory files such as .ssh, .bashrc or NTUSER.DAT, as /home holds the
# home directories of other users and /mnt/c/Users the Windows ones, and a folder in it that cannot be
# searched may hide them. It must not hold Users/<name>/NTUSER.DAT, as the root of a Windows drive in
# WSL2 (/mnt/c) does. Without an argument it checks the clone it is in.
#
# A mount of <folder>/.. may resolve to the folder that a clone link is in or to the parent of the
# link's target, so both parents are checked. Folders are compared with -ef (same device and inode),
# which sees through symbolic links and letter case. It needs only bash 3.2 or later and the coreutils,
# so it runs on macOS, Linux and in a bare WSL2 distribution.
#
# Exit status: 0 for a safe parent folder, 1 for a refused one, 2 for a usage error.
set -euo pipefail

me=check-devcontainer-parent
markers=(.ssh .gnupg .aws .kube .docker .netrc .git-credentials .gitconfig
    .bashrc .bash_profile .profile .zshrc .zprofile AppData NTUSER.DAT)

# refuse <parent folder> <problem>: what failed, one action, one link.
refuse() {
    printf '%s: the parent folder %s %s, and the Dev Container would mount all of it.\n' "$me" "$1" "$2" >&2
    printf '%s: move the clone into a folder that holds only Crux, for example ~/crux-workspace/crux.\n' "$me" >&2
    printf '%s: see docs/getting-started.md#2-folder-layout\n' "$me" >&2
    exit 1
}

# is_or_holds <folder> <path>: true when <folder> is <path> or a folder above it.
is_or_holds() {
    local folder="$1" path="$2"
    while :; do
        if [[ "$folder" -ef "$path" ]]; then
            return 0
        fi
        if [[ "$path" == "/" || "$path" == "//" || "$path" == "." ]]; then
            return 1
        fi
        path="$(dirname "$path")"
    done
}

present() {
    [[ -e "$1" || -L "$1" ]]
}

if (($# > 1)); then
    printf 'Usage: %s [<clone folder>]\n' "$0" >&2
    exit 2
fi
folder="${1:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -L)}"
while [[ "$folder" == */ && "$folder" != "/" ]]; do
    folder="${folder%/}"
done
if [[ "$folder" != /* ]]; then
    folder="$PWD/$folder"
fi
if [[ ! -d "$folder" ]]; then
    printf '%s: %s is not a folder.\n' "$me" "$folder" >&2
    exit 2
fi

parents=("$(dirname "$folder")" "$(dirname "$(cd "$folder" && pwd -P)")")

for parent in "${parents[@]}"; do
    if [[ "$parent" -ef / ]]; then
        refuse "$parent" "is the root directory"
    fi
done

if [[ -n "${HOME:-}" && -d "$HOME" ]]; then
    home_physical="$(cd "$HOME" && pwd -P)"
    for parent in "${parents[@]}"; do
        if [[ "$parent" -ef "$HOME" ]]; then
            refuse "$parent" "is your home directory"
        fi
        if is_or_holds "$parent" "$HOME" || is_or_holds "$parent" "$home_physical"; then
            refuse "$parent" "holds your home directory"
        fi
    done
fi

shopt -s nullglob dotglob
for parent in "${parents[@]}"; do
    for marker in "${markers[@]}"; do
        if present "$parent/$marker"; then
            refuse "$parent" "holds home-directory files ($marker)"
        fi
    done
    for sub in "$parent"/*/; do
        sub="${sub%/}"
        if [[ ! -x "$sub" ]]; then
            refuse "$parent" "holds a folder that cannot be searched (${sub##*/})"
        fi
        for marker in "${markers[@]}"; do
            if present "$sub/$marker"; then
                refuse "$parent" "holds home-directory files (${sub##*/}/$marker)"
            fi
        done
    done
    for profile in "$parent"/Users/*/NTUSER.DAT; do
        refuse "$parent" "holds home-directory files (${profile#"$parent"/})"
    done
done
