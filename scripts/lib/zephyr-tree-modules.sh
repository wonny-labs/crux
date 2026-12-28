# shellcheck shell=bash
# SPDX-License-Identifier: Apache-2.0
# HAL modules for a separate Zephyr tree. Source it; it defines functions only.
#
# The wolfSSL TLS socket runs build a patched copy of Zephyr v4.4.2 beside the workspace (see
# patches/zephyr/README.md). The workspace's HAL modules follow the Zephyr that west.yml of Crux pins,
# and their devicetree and headers do not fit v4.4.2. A build on the copy takes the HAL modules that
# the copy's own west.yml pins: the workspace checkout when it is clean at that revision, otherwise a
# checkout of its own, verified by full SHA. The workspace is never edited. Each function prints its
# result on standard output and its messages on standard error, and returns non-zero on a failure.

# Print "repository revision path" of project $2 in the west manifest $1: the URL from its remote's
# url-base (the default remote unless it names one) and its repo-path (its name unless it has one).
# Fails unless the project exists and its revision is a full 40-character SHA.
crux_west_project() { # west.yml, project name
    awk -v want="$2" '
        /^  [A-Za-z-]+:/ { section = $1; item = "" }
        section == "defaults:" && $1 == "remote:" { default_remote = $2 }
        $1 == "-" && $2 == "name:" { item = $3; if (section == "projects:" && item == want) found = 1; next }
        section == "remotes:" && $1 == "url-base:" { base[item] = $2 }
        section == "projects:" && item == want && $1 == "revision:" { revision = $2 }
        section == "projects:" && item == want && $1 == "repo-path:" { repo = $2 }
        section == "projects:" && item == want && $1 == "remote:" { remote = $2 }
        section == "projects:" && item == want && $1 == "path:" { path = $2 }
        END {
            if (!found || length(revision) != 40 || revision ~ /[^0-9a-f]/ || path == "") exit 1
            if (remote == "") remote = default_remote
            if (repo == "") repo = want
            if (!(remote in base)) exit 1
            print base[remote] "/" repo, revision, path
        }' "$1"
}

# Make sure that the Git repository $1 holds commit $3, fetching that commit alone (depth 1) from
# $2 when it does not. A depth-1 workspace lacks older revisions; the fetch goes into $1 only.
crux_git_fetch_missing() { # repository, URL, revision
    if ! git -C "$1" cat-file -e "$3^{commit}" 2>/dev/null; then
        git -C "$1" fetch -q --depth 1 --no-tags "$2" "$3" >&2 || {
            printf 'Could not fetch %s from %s into %s.\n' "$3" "$2" "$1" >&2
            return 1
        }
    fi
    git -C "$1" cat-file -e "$3^{commit}" 2>/dev/null || {
        printf '%s does not hold commit %s after the fetch from %s.\n' "$1" "$3" "$2" >&2
        return 1
    }
}

# Succeed only if checkout $1 is at revision $2 and git status runs and reports no change. A git
# status that fails, for example on a corrupt index, does not count as clean.
crux_clean_at() { # checkout, revision
    local head status
    head="$(git -C "$1" rev-parse HEAD 2>/dev/null)" || return 1
    [[ "$head" == "$2" ]] || return 1
    status="$(git -C "$1" status --porcelain 2>/dev/null)" || return 1
    [[ -z "$status" ]]
}

# Print the path of a clean checkout of repository $3 at revision $4: the workspace checkout $1 when
# it is one, otherwise $2, which this makes once (sharing the workspace's objects when it has the
# commit) and checks on every later call.
crux_pinned_checkout() { # workspace checkout, own checkout, repository URL, revision
    local workspace_checkout="$1" own="$2" repository="$3" revision="$4"
    if [[ -e "$workspace_checkout/.git" ]] && crux_clean_at "$workspace_checkout" "$revision"; then
        printf '%s\n' "$workspace_checkout"
        return 0
    fi
    if [[ ! -e "$own/.git" ]]; then
        mkdir -p "$(dirname "$own")" || return 1
        if [[ -e "$workspace_checkout/.git" ]] &&
            git -C "$workspace_checkout" cat-file -e "$revision^{commit}" 2>/dev/null; then
            git clone -q --shared --no-checkout "$workspace_checkout" "$own" >&2 || return 1
        else
            git init -q "$own" >&2 || return 1
        fi
        crux_git_fetch_missing "$own" "$repository" "$revision" || return 1
        git -C "$own" checkout -q --detach "$revision" >&2 || return 1
    fi
    if ! crux_clean_at "$own" "$revision"; then
        printf '%s must be a clean checkout of %s at %s. Delete it to fetch it again.\n' \
            "$own" "$repository" "$revision" >&2
        return 1
    fi
    printf '%s\n' "$own"
}

# Print the ZEPHYR_MODULES entries for cmsis, cmsis_6 and hal_nxp, in that order and joined by ";",
# at the revisions that the west.yml of Zephyr tree $2 pins. Checkouts that the workspace $1 cannot
# give go in folder $3.
crux_tree_hal_modules() { # workspace, Zephyr tree, folder for own checkouts
    local workspace="$1" tree="$2" folder="$3" name fields repository revision path checkout list=""
    for name in cmsis cmsis_6 hal_nxp; do
        fields="$(crux_west_project "$tree/west.yml" "$name")" || {
            printf '%s names no full revision of %s.\n' "$tree/west.yml" "$name" >&2
            return 1
        }
        read -r repository revision path <<<"$fields"
        checkout="$(crux_pinned_checkout "$workspace/$path" "$folder/$name" "$repository" "$revision")" ||
            return 1
        list="${list:+$list;}$checkout"
    done
    printf '%s\n' "$list"
}
