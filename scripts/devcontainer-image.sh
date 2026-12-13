#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The optional prebuilt Dev Container image (docs/getting-started.md#prebuilt-dev-container-image).
#
#   scripts/devcontainer-image.sh build     build the image on this computer
#   scripts/devcontainer-image.sh publish   build it without the layer cache, then push it
#
# The image is the dev stage of .devcontainer/Dockerfile for linux/amd64, as devcontainer.json
# builds it, with the build cache metadata inside (BUILDKIT_INLINE_CACHE=1). Developers who set
# CRUX_DEVCONTAINER_IMAGE get it as build.cacheFrom, so their own build reuses its layers and
# builds only the steps whose inputs differ. It is built with CRUX_JLINK=0, so it never holds
# SEGGER software; each developer's build installs J-Link as before.
#
# Settings (environment variables):
#   CRUX_DEVCONTAINER_IMAGE   the image reference, such as registry.example.com/team/crux-dev:main.
#                             Run docker login for its registry first.
set -euo pipefail
doc=docs/getting-started.md#prebuilt-dev-container-image
usage() {
    printf 'Usage: %s build|publish. See %s.\n' "$0" "$doc" >&2
    exit 2
}
[[ $# -eq 1 ]] || usage
mode=$1
case "$mode" in build | publish) ;; *) usage ;; esac

repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$repo"
image=${CRUX_DEVCONTAINER_IMAGE:-}
if [[ -z "$image" ]]; then
    printf 'error: CRUX_DEVCONTAINER_IMAGE is not set. Set it to the image reference in your registry, such as registry.example.com/team/crux-dev:main. See %s.\n' "$doc" >&2
    exit 2
fi
if [[ "$image" == *://* ]]; then
    printf 'error: CRUX_DEVCONTAINER_IMAGE is %s; give the reference without a scheme, such as registry.example.com/team/crux-dev:main. See %s.\n' "$image" "$doc" >&2
    exit 2
fi

# The Dockerfile copies all of .devcontainer/jlink/ into an image layer, so any file there that Git
# does not track, such as a J-Link package, would be published even though CRUX_JLINK=0 does not
# install it. --others lists ignored files too.
if ! extra=$(git ls-files --others -- .devcontainer/jlink); then
    printf 'error: Git cannot list .devcontainer/jlink/. Run this from a clone of the repository. See %s.\n' "$doc" >&2
    exit 2
fi
if [[ -n "$extra" ]]; then
    printf 'error: %s would be copied into the image. Move it out of .devcontainer/jlink/ before you build the image to publish. See %s.\n' \
        "$(printf '%s' "$extra" | tr '\n' ' ')" "$doc" >&2
    exit 1
fi

build_args=(--platform=linux/amd64 --target dev --build-arg CRUX_JLINK=0 --build-arg BUILDKIT_INLINE_CACHE=1
    -f .devcontainer/Dockerfile -t "$image" .)
if [[ "$mode" == publish ]]; then
    # Without the layer cache every step runs again, so the image gets the current Ubuntu packages.
    build_args=(--no-cache "${build_args[@]}")
fi
if ! docker build "${build_args[@]}" >&2; then
    printf 'error: the Dev Container image did not build. Read the docker build output above; the hosts it needs are in docs/getting-started.md#4-network-and-proxy-prerequisites.\n' >&2
    exit 1
fi
if [[ "$mode" == publish ]]; then
    if ! docker push "$image" >&2; then
        printf 'error: could not push %s. Run docker login for its registry with an account that may push. See %s.\n' "$image" "$doc" >&2
        exit 1
    fi
    printf 'Published %s. Developers set CRUX_DEVCONTAINER_IMAGE to it.\n' "$image"
else
    printf 'Built %s.\n' "$image"
fi
