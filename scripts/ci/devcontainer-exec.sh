#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# CI only: run one command in the image of Crux's Dev Container (.devcontainer/), for the checks of the job
# devcontainer of scripts/ci/checks.toml. People use the Dev Container itself (docs/getting-started.md).
#
#   scripts/ci/devcontainer-exec.sh <command> [args...]
#
# It builds the image as docs/board-jlink-usbipd.md says for automated builds (CRUX_JLINK=0, so nothing is
# downloaded from SEGGER), then runs the command in it with the layout of devcontainer.json: the parent folder
# of the clone at /workspace, the cache volume crux-host-cache at /opt/crux-cache, the fixed variables of
# containerEnv, and the clone as the working directory. A test compares these values with devcontainer.json.
# Before the command it runs scripts/bootstrap.sh zephyr, which skips what is done, and then the switch to the
# framework's west manifest that docs/framework/tutorial.md gives (step 3), as two commands so that set -e stops
# on either. Each check is a new container, so west update runs every time: an update that failed is repeated,
# and west skips the projects already at their pinned commit. Nothing in the setup reads standard input, which
# belongs to the command (a check can pipe a script into bash -s). ZEPHYR_BASE is set last, for the command
# only: the framework's real-checkpatch tests and Zephyr's tools read it, and west init and west update in the
# setup must not see it.
#
# The container runs as root, so that it can write to a checkout that belongs to the runner's user. Git refuses
# a repository that another user owns unless the protected setting safe.directory names it (git-config), and
# the global setting of an earlier container is gone, so the setup adds it first. Afterwards a second container
# gives the files under the workspace back to the calling user, so that the caller can delete them (a Jenkins
# stage removes its folder as the agent user); the command's exit status is kept. The container gets no USB bus:
# CI starts no board operation. CI and GH_TOKEN reach it by name only, GH_TOKEN as CRUX_GITHUB_TOKEN for the
# Zephyr SDK download of scripts/bootstrap-zephyr.sh.
set -euo pipefail

if (($# == 0)); then
    printf 'Usage: %s <command> [args...]\n' "$0" >&2
    exit 2
fi
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
workspace=$(dirname "$repo")
name=$(basename "$repo")
image=crux-dev

docker build --platform linux/amd64 --build-arg CRUX_JLINK=0 -f "$repo/.devcontainer/Dockerfile" -t "$image" "$repo" >&2

# The setup inside the container. Its output goes to the standard error stream, so that the command keeps a
# clean standard output.
setup='set -euo pipefail
export PATH="$CRUX_CACHE_DIR/venv/bin:$PATH"
git config --global --add safe.directory "$CRUX_REPO"
bash scripts/bootstrap.sh zephyr </dev/null >&2
cd "$CRUX_WORKSPACE"
west config manifest.file scripts/ci/west-framework.yml </dev/null >&2
west update </dev/null >&2
export ZEPHYR_BASE="$CRUX_WORKSPACE/zephyr"
cd "$CRUX_REPO"
exec "$@"'

flags=(--rm --platform linux/amd64
    -v "$workspace:/workspace" -v "crux-host-cache:/opt/crux-cache" -w "/workspace/$name"
    -e CRUX_WORKSPACE=/workspace -e "CRUX_REPO=/workspace/$name" -e CRUX_CACHE_DIR=/opt/crux-cache
    -e ZEPHYR_SDK_INSTALL_DIR=/opt/crux-cache/sdk/zephyr-sdk-1.0.1 -e CLANG_FORMAT=clang-format)
if [[ ! -t 0 ]]; then
    # A piped script, for example: scripts/ci/devcontainer-exec.sh bash -s < script.sh
    flags+=(-i)
fi
if [[ -n "${CI:-}" ]]; then
    flags+=(-e CI)
fi
if [[ -n "${GH_TOKEN:-}" ]]; then
    export CRUX_GITHUB_TOKEN="$GH_TOKEN"
    flags+=(-e CRUX_GITHUB_TOKEN)
fi

status=0
docker run "${flags[@]}" "$image" bash -c "$setup" devcontainer-exec "$@" || status=$?
docker run --rm --platform linux/amd64 -v "$workspace:/workspace" \
    --entrypoint chown "$image" -R "$(id -u):$(id -g)" /workspace >&2
exit "$status"
