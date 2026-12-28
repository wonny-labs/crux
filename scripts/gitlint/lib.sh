# SPDX-License-Identifier: Apache-2.0
# Shared by check-commits.sh and check-pr-title.sh, which source it: the repository, its .gitlint,
# and the gitlint executable at the pinned version.
#
# GITLINT names the executable (default: gitlint). Its version is pinned, because the rules of
# another version may differ. scripts/bootstrap.sh installs the pin (tool_pins).

required_version="0.19.1"
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
config="$repo/.gitlint"
gitlint="${GITLINT:-gitlint}"

# require_gitlint <script name>: stop with status 2 unless gitlint runs at the pinned version.
require_gitlint() {
    local version_line
    if ! version_line="$("$gitlint" --version 2>/dev/null)"; then
        printf '%s: cannot run %s. Install it: python3 -m pip install gitlint-core==%s. See CONTRIBUTING.md#commit-messages.\n' \
            "$1" "$gitlint" "$required_version" >&2
        exit 2
    fi
    case "$version_line" in
        *"version $required_version") ;;
        *)
            printf '%s: %s is "%s", but gitlint %s is required: python3 -m pip install gitlint-core==%s.\n' \
                "$1" "$gitlint" "$version_line" "$required_version" "$required_version" >&2
            exit 2
            ;;
    esac
}
