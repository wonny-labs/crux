#!/usr/bin/env bash
set -euo pipefail

# Check approved patch-style rules on the changed C source and header lines of a Git range, for
# Crux and the framework alike: the one patch-style check of the repository (docs/ci.md).
# Reuse the pinned Zephyr checkpatch.pl; do not duplicate its analysis rules. This repository does
# not copy that tool: it is GPL-2.0 code that stays in Zephyr.

usage() {
    cat <<'USAGE'
Usage: check-patch.sh [BASE [HEAD]]

Check the changed .c and .h lines of the Git range BASE..HEAD (default HEAD^..HEAD) of the
repository that contains the current directory, with Zephyr's checkpatch.pl and --no-tree.

Environment:
  ZEPHYR_BASE       the prepared pinned Zephyr checkout (scripts/checkpatch.pl required)
  CHECKPATCH_TYPES  the checkpatch message types to check, comma separated (default BRACES)

BRACES alone is the approved rule set. Zephyr's checkpatch expects tab indentation by default, so
it reports every line of 4-space code (see docs/coding-guidelines.md).
USAGE
}

case "${1:-}" in
-h | --help)
    usage
    exit 0
    ;;
esac
if (($# > 2)); then
    usage >&2
    exit 2
fi

repo="$(git rev-parse --show-toplevel)"
base="${1:-HEAD^}"
head="${2:-HEAD}"
types="${CHECKPATCH_TYPES:-BRACES}"

if [[ -z "${ZEPHYR_BASE:-}" || ! -f "$ZEPHYR_BASE/scripts/checkpatch.pl" ]]; then
    printf "Set ZEPHYR_BASE to the prepared pinned Zephyr checkout (scripts/checkpatch.pl required).\n" >&2
    exit 2
fi
for revision in "$base" "$head"; do
    if ! git -C "$repo" rev-parse --verify -q "${revision}^{commit}" >/dev/null; then
        printf "Missing Git commit %s. Fetch the comparison history before running this check.\n" "$revision" >&2
        exit 2
    fi
done

if git -C "$repo" diff --quiet --no-ext-diff "$base" "$head" -- '*.c' '*.h'; then
    printf "No changed C source or header files to check.\n"
    exit 0
fi

# checkpatch uses the first .checkpatch.conf it finds in the current directory, then $HOME, then
# .scripts. Run it from the repository root, so that Zephyr's own file does not apply.
cd "$repo"
# Preserve normal patch context for checkpatch statement analysis.
git diff --no-ext-diff --no-color "$base" "$head" -- '*.c' '*.h' |
    perl "$ZEPHYR_BASE/scripts/checkpatch.pl" --no-tree --no-signoff --types "$types" -
