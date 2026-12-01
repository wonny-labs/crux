#!/usr/bin/env bash
# Jenkins only: the CI image of the root Jenkinsfile, pulled from a registry when one is set and
# built only when its inputs change (docs/ci.md#ci-image).
#
#   scripts/ci/jenkins/ci-image.sh tag       print the image reference of this commit
#   scripts/ci/jenkins/ci-image.sh ensure    make the image present on this agent; print its reference
#   scripts/ci/jenkins/ci-image.sh prepare   as ensure, push a new image when allowed, check its tools,
#                                            record it
#
# The image is the ci stage of .devcontainer/Dockerfile (--target ci), built with CRUX_JLINK=0.
# The tag is ci-<20 hex digits of a SHA-256> over the image inputs: the Git blob ids of the tracked
# files under .devcontainer/ except devcontainer.json and *.md, the build argument CRUX_JLINK=0, the
# target and the SHA-256 of the organisation CA when one is given. Only stdout carries the
# reference; Docker's output goes to stderr.
#
# Settings (environment variables):
#   CRUX_CI_REGISTRY          registry host and path, such as registry.example.com/team; empty: no
#                             registry, each agent builds the image once and reuses it
#   CRUX_CI_IMAGE_REPOSITORY  image name in the registry, default crux-ci
#   CRUX_CI_IMAGE             ensure only: the reference to pull, such as the digest that prepare printed
#   CRUX_CI_IMAGE_PUSH        1: prepare may push to the registry; anything else: it never pushes
#   CRUX_CI_IMAGE_REBUILD     1: prepare builds with --pull --no-cache (no layer cache; the base
#                             stays the one the Dockerfile pins by digest), then pushes when allowed
#   CRUX_CI_ORG_CA_FILE       your root CA file (a Jenkins secret file). It is copied into
#                             .devcontainer/certs/ for the build only and removed afterwards
#   CRUX_CI_IMAGE_RECORD      where prepare writes its record, default build/ci/ci-image.txt
set -euo pipefail
doc=docs/ci.md#ci-image
usage() {
    printf 'Usage: %s tag|ensure|prepare. See %s.\n' "$0" "$doc" >&2
    exit 2
}
[[ $# -eq 1 ]] || usage
mode=$1
case "$mode" in tag | ensure | prepare) ;; *) usage ;; esac

repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
cd "$repo"
registry=${CRUX_CI_REGISTRY:-}
repository=${CRUX_CI_IMAGE_REPOSITORY:-crux-ci}
ca_file=${CRUX_CI_ORG_CA_FILE:-}
push=${CRUX_CI_IMAGE_PUSH:-0}
record=${CRUX_CI_IMAGE_RECORD:-build/ci/ci-image.txt}
ca_copy=.devcontainer/certs/ci-org-ca.crt
build_args=(--build-arg CRUX_JLINK=0 --target ci -f .devcontainer/Dockerfile)

if [[ "$registry" == *://* || "$registry" == */ ]]; then
    printf 'error: CRUX_CI_REGISTRY is %s; give the host and path without a scheme or trailing slash, such as registry.example.com/team. See %s.\n' "$registry" "$doc" >&2
    exit 2
fi
if [[ -n "$ca_file" && ! -r "$ca_file" ]]; then
    printf 'error: CRUX_CI_ORG_CA_FILE names no readable file. Check the secret file credential of the organisation CA. See %s.\n' "$doc" >&2
    exit 2
fi

sha256() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum | cut -d' ' -f1
    else
        shasum -a 256 | cut -d' ' -f1
    fi
}

inputs_hash() {
    local files
    files=$(git ls-files -s -- .devcontainer | awk '$4 != ".devcontainer/devcontainer.json" && $4 !~ /\.md$/')
    if [[ -z "$files" ]]; then
        printf 'error: Git lists no files under .devcontainer/. Run this from a checkout of the repository. See %s.\n' "$doc" >&2
        exit 2
    fi
    {
        printf 'crux-ci-image 1\n%s\n' "$files"
        printf 'build-arg CRUX_JLINK=0\n'
        printf 'target ci\n'
        if [[ -n "$ca_file" ]]; then
            printf 'organisation-ca %s\n' "$(sha256 <"$ca_file")"
        fi
    } | sha256 | cut -c1-20
}

inputs=$(inputs_hash)
tag="${registry:+$registry/}$repository:ci-$inputs"
if [[ "$mode" == tag ]]; then
    printf '%s\n' "$tag"
    exit 0
fi

present() { docker image inspect "$1" >/dev/null 2>&1; }

# Builds the tag. The CA copy exists only while docker build runs, and the trap removes it on any exit.
build() {
    if [[ -n "$ca_file" ]]; then
        if [[ -e "$ca_copy" ]]; then
            printf 'error: %s already exists, so the organisation CA cannot be copied there. Remove that file from the agent workspace. See %s.\n' "$ca_copy" "$doc" >&2
            exit 1
        fi
        trap 'rm -f "$repo/$ca_copy"' EXIT
        trap 'exit 130' INT
        trap 'exit 143' TERM
        cp "$ca_file" "$ca_copy"
        printf 'Building the CI image with the organisation CA from the credential.\n' >&2
    fi
    if ! docker build "$@" "${build_args[@]}" -t "$tag" . >&2; then
        printf 'error: the CI image did not build. Read the docker build output above; scripts/ci/jenkins/pre-check.sh checks the base image registry, PyPI, GitHub, binaries.sonarsource.com and the CA. See docs/ci.md#common-errors.\n' >&2
        exit 1
    fi
    if [[ -n "$ca_file" ]]; then
        rm -f "$ca_copy"
        trap - EXIT INT TERM
    fi
}

if [[ "$mode" == ensure ]]; then
    want=${CRUX_CI_IMAGE:-$tag}
    if [[ -n "$registry" ]]; then
        # Pull every time: a rebuilt image keeps its tag, and the pull is quick when nothing changed.
        if docker pull "$want" >&2; then
            printf '%s\n' "$want"
            exit 0
        fi
        printf 'warning: could not pull %s; building the CI image on this agent. Check CRUX_CI_REGISTRY and the credential in CRUX_CI_REGISTRY_CREDENTIALS. See %s.\n' "$want" "$doc" >&2
    elif present "$want"; then
        printf '%s\n' "$want"
        exit 0
    fi
    present "$tag" || build
    printf '%s\n' "$tag"
    exit 0
fi

# prepare
if [[ "${CRUX_CI_IMAGE_REBUILD:-0}" == 1 ]]; then
    build --pull --no-cache
    source=rebuilt
elif [[ -n "$registry" ]] && docker pull "$tag" >&2; then
    source=pulled
elif [[ -z "$registry" ]] && present "$tag"; then
    source=reused
else
    build
    source=built
fi
pushed=no
if [[ -n "$registry" && "$source" != pulled && "$push" == 1 ]]; then
    if ! docker push "$tag" >&2; then
        printf 'error: the CI image could not be pushed to %s. Check the registry credential and its push permission. See %s.\n' "$registry" "$doc" >&2
        exit 1
    fi
    pushed=yes
fi

# The tools the jobs call from the image. llvm-cov-18 reads the Host coverage data; sonar.sh runs
# sonar-scanner.
missing=()
for tool in clang-18 clang-tidy-18 llvm-cov-18 python3 git sonar-scanner; do
    if ! docker run --rm "$tag" sh -c "command -v $tool" >/dev/null 2>&1; then
        missing+=("$tool")
    fi
done
if ((${#missing[@]})); then
    printf 'error: the CI image lacks %s. Add it to .devcontainer/Dockerfile. See docs/ci.md#jenkins.\n' "${missing[*]}" >&2
    exit 1
fi

digest=
if [[ -n "$registry" && ( "$source" == pulled || "$pushed" == yes ) ]]; then
    # The registry digest of this repository; an image can carry digests of other repositories too.
    digest=$(docker image inspect --format '{{range .RepoDigests}}{{println .}}{{end}}' "$tag" |
        grep -F "$registry/$repository@" | head -n 1 || true)
fi
mkdir -p "$(dirname "$record")"
{
    printf 'reference=%s\n' "$tag"
    printf 'inputs=%s\n' "$inputs"
    printf 'source=%s\n' "$source"
    printf 'pushed=%s\n' "$pushed"
    printf 'digest=%s\n' "$digest"
    printf 'image-id=%s\n' "$(docker image inspect --format '{{.Id}}' "$tag")"
    printf 'organisation-ca=%s\n' "$([[ -n "$ca_file" ]] && echo given || echo none)"
} >"$record"
printf 'CI image ready (%s): %s. clang-18, clang-tidy-18, llvm-cov-18, python3, git and sonar-scanner are present.\n' "$source" "${digest:-$tag}" >&2
printf '%s\n' "${digest:-$tag}"
