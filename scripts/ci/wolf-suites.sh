#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The native_sim suites that need wolfSSL and wolfSSH, which default CI must not select: syslog over TLS
# (scripts/test-syslog-tls.sh) and SSH beside Mbed TLS (scripts/test-ssh-mbedtls.sh). It operates no hardware.
#
#   scripts/ci/wolf-suites.sh
#
# Only a person starts it: by hand, with the GitHub workflow wolf-suites.yml, or with the Jenkins parameter
# WOLF_SUITES (docs/ci.md#wolf-suites). The repository must be the folder crux of a folder without a west
# workspace, because the script makes one there with the optional wolf projects. It uploads nothing and puts
# nothing in a shared cache.
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
export CRUX_WORKSPACE=${CRUX_WORKSPACE:-$(dirname "$repo")}
if [[ -e "$CRUX_WORKSPACE/.west" ]]; then
    printf 'error: %s already is a west workspace, and this script changes the optional groups of its own. See docs/ci.md#wolf-suites.\n' "$CRUX_WORKSPACE" >&2
    exit 2
fi
unset CRUX_WEST_CACHE # scripts/bootstrap-zephyr.sh would copy the wolf sources there
export ZEPHYR_TOOLCHAIN_VARIANT=host # native_sim needs no Zephyr SDK, so none is installed

python3 -m venv "$CRUX_WORKSPACE/.crux-tools"
"$CRUX_WORKSPACE/.crux-tools/bin/pip" install --disable-pip-version-check cmake==3.28.4 ninja==1.11.1 west==1.5.0
export PATH="$CRUX_WORKSPACE/.crux-tools/bin:$PATH"
export CRUX_PYTHON="$CRUX_WORKSPACE/.crux-tools/bin/python"

cd "$CRUX_WORKSPACE"
west init -l "$repo"
west config manifest.group-filter -- +crux-secure-management,+crux-framework-test
# native_sim needs no board support.
west config manifest.project-filter -- -hal_nxp,-cmsis,-cmsis_6,-littlefs
cd "$repo"
scripts/bootstrap-zephyr.sh
# The syslog suite makes its certificates with it.
"$CRUX_PYTHON" -m pip install --disable-pip-version-check cryptography -c scripts/requirements-constraints.txt

scripts/test-syslog-tls.sh
scripts/test-ssh-mbedtls.sh
