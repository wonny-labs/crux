#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Set up the west workspace in the parent folder of this repository, then Zephyr's Python
# requirements, and with --install-sdk the Zephyr SDK with arm-zephyr-eabi. scripts/bootstrap.sh
# runs it as its zephyr step; CI runs it directly.
#
#   scripts/bootstrap-zephyr.sh [--install-sdk]
#
# Each phase prints a numbered header that says what it fetches and from where, then ok or FAILED
# with its time; while a phase runs, a line every CRUX_BOOTSTRAP_HEARTBEAT seconds (default 30)
# gives the time so far and the size of the folder it fills, because the SDK toolchain download
# prints nothing.
#
# The first fetch takes only the pinned commit of each project (git fetch --depth=1), as long as
# no project that west fetched has its full history: a depth-limited fetch into a complete clone
# would make it shallow. Zephyr's release tag of the pin is then fetched as well, so that
# git describe, which Zephyr's build version and SBOM read, gives the version and not a commit.
# CRUX_WEST_FULL_HISTORY=1 asks for full history instead: no depth limit, and every shallow
# project of the workspace is completed (git fetch --unshallow).
#
# CRUX_WEST_CACHE, which the Dev Container sets to a folder in its cache volume, names a shared
# cache of the west projects. west update clones a project that the workspace lacks from it
# (--path-cache), and after the update the cache keeps the pin of each project, its tags and depth
# 1, laid out like a workspace. So a second workspace on the same computer copies the projects
# locally, and only a pin that the cache lacks is fetched. A failure to fill the cache only warns.
set -euo pipefail

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
cache_dir="${CRUX_CACHE_DIR:-${repo}/../.crux-cache}"
west_cache="${CRUX_WEST_CACHE:-}"
if [[ -n "$west_cache" && "$west_cache" != /* ]]; then
    printf 'warning: CRUX_WEST_CACHE must be an absolute path, not %s, so the west cache is not used. See docs/getting-started.md#seed-a-new-workspace\n' \
        "$west_cache" >&2
    west_cache=
fi
python_bin="${CRUX_PYTHON:-python3}"
heartbeat_seconds="${CRUX_BOOTSTRAP_HEARTBEAT:-30}"
if [[ ! "$heartbeat_seconds" =~ ^[1-9][0-9]*$ ]]; then
    printf 'CRUX_BOOTSTRAP_HEARTBEAT must be a whole number of seconds, 1 or more, not %s\n' "$heartbeat_seconds" >&2
    exit 2
fi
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

phases=2
[[ "${1:-}" != "--install-sdk" ]] || phases=3

duration() {
    local seconds=$1
    if ((seconds >= 3600)); then
        printf '%dh%02dm' $((seconds / 3600)) $((seconds % 3600 / 60))
    elif ((seconds >= 60)); then
        printf '%dm%02ds' $((seconds / 60)) $((seconds % 60))
    else
        printf '%ds' "$seconds"
    fi
}

# folder_size <folder>...: the total size of the folders that exist, for example "812 MB".
folder_size() {
    local kilobytes=0 folder size
    for folder in "$@"; do
        [[ -e "$folder" ]] || continue
        size=$(du -sk "$folder" 2>/dev/null | cut -f1) || true
        kilobytes=$((kilobytes + ${size:-0}))
    done
    if ((kilobytes >= 1048576)); then
        printf '%d.%d GB' $((kilobytes / 1048576)) $((kilobytes % 1048576 * 10 / 1048576))
    elif ((kilobytes >= 1024)); then
        printf '%d MB' $((kilobytes / 1024))
    else
        printf '%d KB' "$kilobytes"
    fi
}

# heartbeat <label> <name> <folder>...: until killed, print the time and the size of the folders
# every $heartbeat_seconds; <name> names them. sleep gets no inherited output, so a killed
# heartbeat holds no pipe open.
heartbeat() {
    local label=$1 name=$2 started=$SECONDS
    shift 2
    while sleep "$heartbeat_seconds" </dev/null >/dev/null 2>&1; do
        printf '%s still running: %s, %s %s\n' "$label" "$(duration $((SECONDS - started)))" \
            "$name" "$(folder_size ${1+"$@"})"
    done
}

# run_phase <number> <what, from where> <name> <folder>... -- <command>...: run one numbered phase.
run_phase() {
    local label="zephyr [$1/$phases]" what=$2 name=$3 folders=() started=$SECONDS beat status
    shift 3
    while [[ "$1" != "--" ]]; do
        folders+=("$1")
        shift
    done
    shift
    printf '\n== %s %s\n' "$label" "$what"
    # ${a[@]+...}: an empty array is an unbound variable under set -u in bash before 4.4.
    heartbeat "$label" "$name" ${folders[@]+"${folders[@]}"} &
    beat=$!
    set +e
    "$@"
    status=$?
    set -e
    kill "$beat" 2>/dev/null || true
    wait "$beat" 2>/dev/null || true
    if [[ "$status" -ne 0 ]]; then
        printf '%s FAILED (exit %s, %s)\n' "$label" "$status" "$(duration $((SECONDS - started)))" >&2
        exit "$status"
    fi
    printf '%s ok (%s)\n' "$label" "$(duration $((SECONDS - started)))"
}

# projects: "name path url revision" for each project of the workspace, the manifest repository
# left out. Before the first update west cannot resolve Zephyr's import yet; then only a Zephyr
# checkout can already exist, and its URL is that of the remote west added to it.
projects() {
    local listing remote url=-
    if listing=$(cd "$workspace" && west list --all -f '{name} {abspath} {url} {revision}' 2>/dev/null); then
        printf '%s\n' "$listing" | grep -v '^manifest ' || true
        return 0
    fi
    if remote=$(git -C "$workspace/zephyr" remote 2>/dev/null | head -n 1) && [[ -n "$remote" ]]; then
        url=$(git -C "$workspace/zephyr" remote get-url "$remote") || url=-
    fi
    printf 'zephyr %s %s HEAD\n' "$workspace/zephyr" "$url"
}

# has_complete_clone: a project that west fetched has its full history.
has_complete_clone() {
    local name path rest
    while read -r name path rest; do
        [[ -n "$name" && -e "$path/.git" ]] || continue
        [[ "$(git -C "$path" rev-parse --is-shallow-repository 2>/dev/null)" == true ]] || return 0
    done <<<"$(projects)"
    return 1
}

# complete_history: fetch the full history of every shallow project.
complete_history() {
    local name path url revision
    while read -r name path url revision; do
        [[ -n "$name" && -e "$path/.git" ]] || continue
        [[ "$(git -C "$path" rev-parse --is-shallow-repository)" == true ]] || continue
        printf '%s: fetching the full history from %s\n' "$name" "$url"
        git -C "$path" fetch -q --unshallow --no-tags -- "$url" "$revision" || return
    done <<<"$(projects)"
}

# release_tag: fetch the tags of Zephyr's remote that point at the checked-out pin, so that
# git describe gives the release. A pin without a tag keeps the commit, with a note. The workspace
# works without the tag, so a remote that cannot be read only gives a warning.
release_tag() {
    local name path url revision pin remote_tags tags tag
    while read -r name path url revision; do
        [[ "$name" == zephyr && -e "$path/.git" ]] || continue
        if [[ -n "$(git -C "$path" tag --points-at HEAD)" ]]; then
            return 0
        fi
        if [[ "$url" == - ]]; then
            printf 'note: the remote of %s is unknown, so its release tag was not fetched.\n' "$path"
            return 0
        fi
        pin=$(git -C "$path" rev-parse HEAD) || return
        if ! remote_tags=$(git ls-remote --tags -- "$url"); then
            printf 'warning: could not read the tags of %s, so git describe gives the commit. Rerun: scripts/bootstrap-zephyr.sh\n' "$url" >&2
            return 0
        fi
        tags=$(printf '%s\n' "$remote_tags" | awk -v pin="$pin" \
            '$1 == pin { sub(/^refs\/tags\//, "", $2); sub(/\^\{\}$/, "", $2); print $2 }' | sort -u)
        if [[ -z "$tags" ]]; then
            printf 'note: no tag of %s points at the pin %s, so git describe gives the commit.\n' "$url" "$pin"
            return 0
        fi
        for tag in $tags; do
            if ! git -C "$path" fetch -q --no-tags -- "$url" "refs/tags/$tag:refs/tags/$tag"; then
                printf 'warning: could not fetch the tag %s of %s, so git describe gives the commit. Rerun: scripts/bootstrap-zephyr.sh\n' "$tag" "$url" >&2
                return 0
            fi
        done
        printf 'zephyr: fetched the release tag of the pin; git describe gives %s\n' \
            "$(git -C "$path" describe --abbrev=12 --always)"
    done <<<"$(projects)"
}

west_update() {
    if [[ ! -f "$workspace/.west/config" ]]; then
        (cd "$workspace" && west init -l "$repo") || return
    fi
    # --narrow fetches only the pinned revisions, not every branch and tag of each project. Git
    # prints no progress when its output is not a terminal, so the fetch looks stuck; -o=--progress
    # forces it, except in CI, where it would fill the log.
    local update_args=(--narrow)
    if [[ -z "${CI:-}" ]]; then
        update_args+=(-o=--progress)
    fi
    if [[ "${CRUX_WEST_FULL_HISTORY:-}" == 1 ]]; then
        printf 'CRUX_WEST_FULL_HISTORY=1: fetching the full history of every project\n'
    elif has_complete_clone; then
        printf 'A project already has its full history, so this update keeps full history.\n'
    else
        update_args+=(-o=--depth=1)
    fi
    # West uses the cache only for a project that is not cloned yet.
    if [[ -n "$west_cache" ]]; then
        update_args+=(--path-cache "$west_cache")
    fi
    (cd "$workspace" && west update "${update_args[@]}") || return
    if [[ "${CRUX_WEST_FULL_HISTORY:-}" == 1 ]]; then
        complete_history || return
    fi
    release_tag || return
    if [[ -n "$west_cache" ]]; then
        fill_cache
    fi
}

# cache_project <checkout> <cache entry>: make the cache entry a bare repository, marked with
# crux.westCache=true, that holds the checkout's HEAD as manifest-rev, depth 1, with the tags on it.
# An entry that already holds that commit and those tags stays; another one is built beside it and
# then replaces it, so the cache keeps one pin per project and never a half-written entry. Anything
# else at the entry path, such as a checkout or a repository this script did not make, is never
# replaced: the function prints why and fails.
cache_project() {
    local path=$1 entry=$2 pin tags new old tag
    pin=$(git -C "$path" rev-parse HEAD) || return
    tags=$(git -C "$path" tag --points-at HEAD) || return
    if [[ -e "$entry" ]]; then
        # --git-dir, not -C: -C would also find a repository in a parent folder.
        if [[ "$(git --git-dir="$entry" config --get crux.westCache 2>/dev/null)" != true ]]; then
            printf '%s is not a west cache entry that this script made' "$entry"
            return 1
        fi
        if [[ "$(git --git-dir="$entry" rev-parse -q --verify refs/heads/manifest-rev 2>/dev/null)" == "$pin" &&
            "$(git --git-dir="$entry" tag --points-at "$pin" 2>/dev/null)" == "$tags" ]]; then
            return 0
        fi
    fi
    # Containers that share the cache volume have their own process IDs, so mktemp names the folder.
    # mktemp makes the folder private; the entry gets the usual folder permissions.
    mkdir -p "$(dirname "$entry")" && new=$(mktemp -d "$entry.new.XXXXXX") || return
    if ! { chmod 755 "$new" && git init -q --bare "$new" &&
        git --git-dir="$new" fetch -q --depth=1 --no-tags -- "$path" "HEAD:refs/heads/manifest-rev" &&
        git --git-dir="$new" symbolic-ref HEAD refs/heads/manifest-rev; } >/dev/null 2>&1; then
        rm -rf "$new"
        printf 'git could not copy %s' "$path"
        return 1
    fi
    for tag in $tags; do
        if ! git --git-dir="$new" fetch -q --depth=1 --no-tags -- "$path" "refs/tags/$tag:refs/tags/$tag" >/dev/null 2>&1; then
            rm -rf "$new"
            printf 'git could not copy the tag %s of %s' "$tag" "$path"
            return 1
        fi
    done
    git --git-dir="$new" config crux.westCache true || { rm -rf "$new"; return 1; }
    # Move the old entry aside first, so mv never moves the new one into an entry that exists.
    if [[ -e "$entry" ]]; then
        old=$(mktemp -d "$entry.old.XXXXXX") && mv "$entry" "$old/entry" || { rm -rf "$new"; return 1; }
    fi
    mv "$new" "$entry" || { rm -rf "$new"; return 1; }
    [[ -z "${old:-}" ]] || rm -rf "$old"
}

# fill_cache: store the pin of every project of the workspace in $west_cache.
fill_cache() {
    local name path rest stored=0 why
    while read -r name path rest; do
        [[ -n "$name" && -e "$path/.git" && "$path" == "$workspace"/* ]] || continue
        if ! why=$(cache_project "$path" "$west_cache/${path#"$workspace"/}"); then
            printf 'warning: could not store %s in the west cache: %s. A new workspace fetches it from its remote. See docs/getting-started.md#seed-a-new-workspace\n' \
                "$name" "${why:-$west_cache cannot be written}" >&2
            continue
        fi
        stored=$((stored + 1))
    done <<<"$(projects)"
    printf 'west cache: %s holds the pins of %s projects for new workspaces.\n' "$west_cache" "$stored"
}

run_phase 1 "west update: the projects of west.yml from github.com into $workspace" \
    "$workspace/{zephyr,modules,bootloader}" \
    "$workspace/zephyr" "$workspace/modules" "$workspace/bootloader" -- west_update
python_prefix=$("$python_bin" -c 'import sys; print(sys.prefix)' 2>/dev/null) || python_prefix=
run_phase 2 "pip: Zephyr's Python requirements from PyPI into ${python_prefix:-$python_bin}" \
    "${python_prefix:-$python_bin}" ${python_prefix:+"$python_prefix"} -- \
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
    sdk_install() {
        (cd "$workspace/zephyr" && "$python_bin" "$repo/scripts/retry_transient.py" --deadline 600 -- \
            west sdk install "${sdk_args[@]}")
    }
    run_phase 3 "Zephyr SDK 1.0.1 with arm-zephyr-eabi from GitHub Releases (sdk-ng) into $cache_dir/sdk" \
        "$cache_dir/sdk" "$cache_dir/sdk" -- sdk_install
elif [[ $# -eq 0 ]]; then
    printf 'Next, with enough free disk, install the Zephyr SDK 1.0.1: scripts/bootstrap-zephyr.sh --install-sdk\n'
else
    exit 0
fi
