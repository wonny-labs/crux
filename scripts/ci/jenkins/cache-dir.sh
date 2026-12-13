#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Jenkins only: create the agent's cache folder for the job containers and print its absolute path.
# The root Jenkinsfile mounts it at /opt/crux-cache (CRUX_CACHE_DIR), where the jobs keep the Zephyr
# SDK between builds. It runs on the agent as the agent's user, so the folder belongs to that user,
# and the job container runs as the same user (Docker Pipeline passes -u uid:gid), whatever users the
# image has. A Docker named volume would instead take the owner of the image's folder.
#
#   scripts/ci/jenkins/cache-dir.sh
#
# Setting: CRUX_CI_AGENT_CACHE, an absolute path; default $HOME/.cache/crux-ci (docs/ci.md#jenkins).
set -euo pipefail
doc=docs/ci.md#jenkins
if [[ $# -ne 0 ]]; then
    printf 'Usage: %s (the folder comes from CRUX_CI_AGENT_CACHE). See %s.\n' "$0" "$doc" >&2
    exit 2
fi
folder=${CRUX_CI_AGENT_CACHE:-${HOME:-}/.cache/crux-ci}
if [[ "$folder" != /* ]]; then
    printf 'error: CRUX_CI_AGENT_CACHE is %s; give an absolute path. See %s.\n' "$folder" "$doc" >&2
    exit 2
fi
if ! mkdir -p "$folder" 2>/dev/null || [[ ! -w "$folder" ]]; then
    printf "error: the agent's user cannot create or write %s. Give that user the folder, or set CRUX_CI_AGENT_CACHE to a folder it owns. See %s.\n" "$folder" "$doc" >&2
    exit 1
fi
cd "$folder"
pwd -P
