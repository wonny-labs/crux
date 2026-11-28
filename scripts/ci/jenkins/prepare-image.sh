#!/usr/bin/env bash
# Jenkins only: build the CI image once, in the Prepare CI Image stage of the root Jenkinsfile,
# and check that it holds the tools the jobs need. A Dockerfile, CA or proxy problem then fails
# one stage first, and the job stages on this agent reuse the cached layers. The job stages still
# build the image through their dockerfile agent (docs/ci.md#jenkins).
#
#   scripts/ci/jenkins/prepare-image.sh
#
# It builds with the same file and build argument as the job stages, tags the image
# crux-ci-prepare:<build tag>, and removes only that tag afterwards; the layers stay cached.
set -euo pipefail
if [[ $# -ne 0 ]]; then
    printf 'Usage: %s. See docs/ci.md#jenkins.\n' "$0" >&2
    exit 2
fi
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
cd "$repo"
tag="crux-ci-prepare:$(printf '%s' "${BUILD_TAG:-local}" | tr -c 'A-Za-z0-9_.-' '-' | cut -c1-120)"

trap 'docker image rm "$tag" >/dev/null 2>&1 || true' EXIT
if ! docker build --build-arg CRUX_JLINK=0 -f .devcontainer/Dockerfile -t "$tag" .; then
    printf 'error: the CI image did not build. Read the docker build output above; scripts/ci/jenkins/pre-check.sh reports blocked hosts and CA problems. See docs/ci.md#common-errors.\n' >&2
    exit 1
fi

# The tools the jobs call from the image. llvm-cov-18 reads the Host coverage data.
missing=()
for tool in clang-18 clang-tidy-18 llvm-cov-18 python3 git; do
    if ! docker run --rm "$tag" sh -c "command -v $tool" >/dev/null 2>&1; then
        missing+=("$tool")
    fi
done
if ((${#missing[@]})); then
    printf 'error: the CI image lacks %s. Add it to .devcontainer/Dockerfile. See docs/ci.md#jenkins.\n' "${missing[*]}" >&2
    exit 1
fi
printf 'CI image ready: clang-18, clang-tidy-18, llvm-cov-18, python3 and git are present.\n'
