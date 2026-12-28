#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Check the commit messages of a branch against .gitlint, the rules of CONTRIBUTING.md, section
# "Commit messages". Run it before you open or update a pull request:
#
#   scripts/gitlint/check-commits.sh [RANGE]    # default RANGE: origin/main..HEAD
#
# Merge commits, and commits whose title starts with Revert, fixup!, amend! or squash!, are
# skipped. An empty range passes. GITLINT names the executable (lib.sh).
#
# Exit status: 0 when every commit passes, also for an empty range. From this script: 2 for a
# usage error or when gitlint cannot run at the pinned version; git's status, 128, when the range
# names a missing revision, such as origin/main in a clone without that remote branch. From
# gitlint: 1 to 252, the number of violations (at most 252); 253 usage error; 254 Git error; 255
# configuration error. Status 2 is also gitlint's count for two violations, so read the output.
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
