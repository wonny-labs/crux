#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Jenkins only: builds the development images that the Publish stage of the root Jenkinsfile sends to
# an internal Azure Artifacts feed (docs/ci.md#azure-artifacts), in the CI image.
#
#   scripts/ci/jenkins/build-dev-image.sh OUT
#
# It builds the starter image of templates/product/ with MCUboot for the reference board through
# tests/framework/template/run.sh, which signs it with MCUboot's published development key and verifies
# the signature. OUT, which this script replaces, then holds app.signed.bin, mcuboot.bin and README.txt.
# That key is public, so nobody may program these images. No product key is used and nothing is flashed.
# CRUX_TEMPLATE_BOARD names another board, as in run.sh. The repository must be checked out as
# <workspace>/crux; the build writes to that workspace folder.
set -euo pipefail
if [[ $# -ne 1 ]]; then
    printf 'Usage: %s OUT. See docs/ci.md#azure-artifacts.\n' "$0" >&2
    exit 2
fi
out=$1
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
cd "$repo"
workspace=$(dirname "$repo")
folder=$workspace/dev-image
export CRUX_TEMPLATE_BOARD=${CRUX_TEMPLATE_BOARD:-mimxrt1060_evk@B/mimxrt1062/qspi}
rm -rf "$out"

# The tools and the compiler choice of the framework jobs (scripts/ci/jenkins/run-job.sh).
python3 -m venv "$workspace/.crux-tools"
"$workspace/.crux-tools/bin/pip" install --disable-pip-version-check -r scripts/ci/requirements-tools.txt
export PATH="$workspace/.crux-tools/bin:$PATH"
unset CC CXX

tests/framework/template/run.sh workspace "$folder"
scripts/ci/install-sdk.sh "$folder/zephyr"
tests/framework/template/run.sh board "$folder"

mkdir -p "$out"
cp "$folder/build/signed/app/zephyr/zephyr.signed.bin" "$out/app.signed.bin"
cp "$folder/build/signed/mcuboot/zephyr/zephyr.bin" "$out/mcuboot.bin"
cat > "$out/README.txt" <<TEXT
Development images of the Crux starter image (templates/product).
Commit: $(git rev-parse HEAD)
Board: $CRUX_TEMPLATE_BOARD

Never program these images on a board and never ship them. They are signed with
the published development key of MCUboot, so anyone can sign an image that this
bootloader accepts. They show that the build and the feed work.

app.signed.bin  the signed application
mcuboot.bin     the bootloader
TEXT
