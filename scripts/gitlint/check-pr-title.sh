#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Check a pull request title against .gitlint, the rules that a commit title follows
# (CONTRIBUTING.md, section "Commit messages"):
#
#   scripts/gitlint/check-pr-title.sh "<title>"
#
# gitlint checks commit messages only, so the title is checked as a commit message of one line.
# The skips for titles that start with Merge, Revert, fixup!, amend! or squash! are switched off:
# a pull request title follows the convention like every commit. GITLINT names the executable
# (lib.sh).
#
# Exit status: 0 when the title passes. From this script: 1 when the title is empty or not one
# line; 2 for a usage error or when gitlint cannot run at the pinned version. From gitlint: 1 to
# 252, the number of violations (at most 252); 253 usage error; 254 Git error; 255 configuration
# error. Statuses 1 and 2 are also gitlint's counts for one and two violations, so read the output.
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
