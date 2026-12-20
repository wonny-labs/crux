#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Check a pull request title against .gitlint, the rules that a commit title follows
# (CONTRIBUTING.md, section "Commit messages"):
#
#   scripts/gitlint/check-pr-title.sh "<title>"
#
# gitlint checks commit messages only, so the title is checked as a commit message of one line.
# The skips for Git's own titles (Merge, Revert, fixup!, amend!, squash!) are switched off: a
# pull request title follows the convention like every commit. The exit status is 0 when the
# title passes, 1 when it is not one line, 2 on a usage error or when gitlint cannot run, and
# otherwise gitlint's. GITLINT names the executable (lib.sh).
set -euo pipefail

# shellcheck source=scripts/gitlint/lib.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

if (($# != 1)); then
    printf 'Usage: %s "<title>"\n' "$0" >&2
    exit 2
fi
title=$1
case "$title" in
    '' | *$'\n'* | *$'\r'*)
        printf 'check-pr-title: the title must be one line, not empty.\n' >&2
        exit 1
        ;;
esac

require_gitlint check-pr-title
message="$(mktemp)"
trap 'rm -f "$message"' EXIT
printf '%s\n' "$title" >"$message"
"$gitlint" --config "$config" --target "$repo" \
    -c general.ignore-merge-commits=false \
    -c general.ignore-revert-commits=false \
    -c general.ignore-fixup-commits=false \
    -c general.ignore-fixup-amend-commits=false \
    -c general.ignore-squash-commits=false \
    --msg-filename "$message"
