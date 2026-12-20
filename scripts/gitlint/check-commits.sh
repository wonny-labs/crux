#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Check the commit messages of a branch against .gitlint, the rules of CONTRIBUTING.md, section
# "Commit messages". Run it before you open or update a pull request:
#
#   scripts/gitlint/check-commits.sh [RANGE]    # default RANGE: origin/main..HEAD
#
# Merge, revert ("Revert ..."), fixup!, amend! and squash! commits are skipped. The exit status is
# 0 when every commit passes, 2 when gitlint cannot run, and otherwise gitlint's: the number of
# violations, at most 252. GITLINT names the executable (lib.sh).
set -euo pipefail

# shellcheck source=scripts/gitlint/lib.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

if (($# > 1)); then
    printf 'Usage: %s [RANGE]\n' "$0" >&2
    exit 2
fi
range="${1:-origin/main..HEAD}"

require_gitlint check-commits
count="$(git -C "$repo" rev-list --count "$range")"
printf 'check-commits: %s commits in %s\n' "$count" "$range"
# --ignore-stdin: otherwise gitlint lints a message piped to it instead of the commits.
exec "$gitlint" --config "$config" --target "$repo" --ignore-stdin --commits "$range"
