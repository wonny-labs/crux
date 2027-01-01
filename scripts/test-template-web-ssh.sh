#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The product template with web management and SSH in one image (-DFILE_SUFFIX=web_ssh, ADR-0034, Experimental). It is
# native_sim only, and it never builds, flashes or runs anything for a board.
#
#   scripts/test-template-web-ssh.sh [shipped|clients ...]
#
# The parts, both when none is named:
#   shipped:  templates/product/app as a product builds it: the build, its .config, its symbols, and a start in which
#             web management, SSH and the application run. No client of the host reaches it.
#   clients:  tests/native/framework_web_ssh, the same prj_web_ssh.conf on the sockets of the host: HTTPS, ssh and sftp,
#             also at the same time, and the peaks of the heaps and the key slots against the sizes of the template.
#
# It needs Linux with the OpenSSH client tools, and a workspace with the optional stacks:
#   west config manifest.group-filter -- +crux-secure-management,+crux-framework-test && west update
# No default workflow runs it, because wolfSSH stays out of default CI: scripts/check-ssh-boundaries.py.
# CRUX_WORKSPACE names the workspace, CRUX_TEMPLATE_WEB_SSH_OUTPUT the output folder and CRUX_TEMPLATE_WEB_SSH_JOBS the
# parallelism of a build.
set -euo pipefail

parts=("$@")
[[ ${#parts[@]} -gt 0 ]] || parts=(shipped clients)
for part in "${parts[@]}"; do
    case "$part" in shipped | clients) ;; *)
        printf 'usage: %s [shipped|clients ...]\n' "$0" >&2
        exit 2
        ;;
    esac
done
[[ "$(uname -s)" == Linux ]] || { printf 'Run this script in the Linux Dev Container image.\n' >&2; exit 2; }

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
out="${CRUX_TEMPLATE_WEB_SSH_OUTPUT:-$repo/build/template-web-ssh}"
jobs="${CRUX_TEMPLATE_WEB_SSH_JOBS:-4}"
export ZEPHYR_BASE="$workspace/zephyr" ZEPHYR_TOOLCHAIN_VARIANT=host

fail() {
    printf 'FAIL: %s\n' "$*" >&2
    exit 1
}

# wolfPSA is left out: this profile never uses it.
modules="$repo"
for module in crypto/wolfssl crypto/wolfssh crypto/mbedtls crypto/tf-psa-crypto fs/fatfs lib/picolibc; do
    [[ -e "$workspace/modules/$module/.git" ]] ||
        fail "$module is missing: west config manifest.group-filter -- +crux-secure-management,+crux-framework-test && west update"
    modules="$modules;$workspace/modules/$module"
done
[[ -z "$(git -C "$ZEPHYR_BASE" status --porcelain --untracked-files=no)" ]] ||
    fail 'the Zephyr checkout has changes: this profile is for an unmodified Zephyr'
mkdir -p "$out"

build() { # name, source folder, extra arguments
    local name="$1" source="$2" config setting
    shift 2
    rm -rf "${out:?}/$name"
    cmake -S "$source" -B "$out/$name" -G Ninja -DBOARD=native_sim/native/64 "-DZEPHYR_MODULES=$modules" \
        "-DPython3_EXECUTABLE=$(command -v python3)" "$@" > "$out/$name-configure.log" 2>&1 ||
        { tail -30 "$out/$name-configure.log" >&2; fail "$name: the configuration failed"; }
    ninja -C "$out/$name" -j "$jobs" > "$out/$name-build.log" 2>&1 ||
        { grep -E 'error|FAILED|undefined' "$out/$name-build.log" | head -20 >&2; fail "$name: the build failed"; }
    config="$out/$name/zephyr/.config"
    for setting in CRUX_FRAMEWORK_MANAGEMENT CRUX_FRAMEWORK_SSH CRUX_SSH_CLI CRUX_SSH_SFTP PSA_CRYPTO_PROVIDER_MBEDTLS \
        WOLFSSL_CRYPTO_ONLY WOLFSSL_AES_CONSTANT_TIME CRUX_PSA_THREADING; do
        grep -qx "CONFIG_$setting=y" "$config" || fail "$name: CONFIG_$setting is not on in the .config"
    done
    ! grep -qE '^CONFIG_(WOLFPSA|TEST_RANDOM_GENERATOR|TEST_CSPRNG_GENERATOR)=y' "$config" ||
        fail "$name: the .config has wolfPSA or a test generator"
    printf 'built: %s\n' "$out/$name/zephyr/zephyr.exe"
}

part_shipped() {
    build shipped "$repo/templates/product/app" -DFILE_SUFFIX=web_ssh
    python3 "$repo/scripts/check-composition-image.py" --profile mbed-ssh "$out/shipped/zephyr/zephyr.elf"
    local log="$out/shipped.log" line status=0
    # The image runs until it is stopped.
    timeout 30 "$out/shipped/zephyr/zephyr.exe" > "$log" 2>&1 || status=$?
    [[ "$status" == 124 ]] || { tail -30 "$log" >&2; fail "shipped: the image ended with status $status"; }
    for line in 'https management started on 127.0.0.1 port 443' 'ssh started on port 22 host key SHA256:' \
        'startup done phases=[0-9]+ failed=0' 'product: init' 'product: start'; do
        grep -qE "$line" "$log" || { tail -40 "$log" >&2; fail "shipped: the log has no line \"$line\""; }
        printf 'ok:   shipped: %s\n' "$line"
    done
}

part_clients() {
    build clients "$repo/tests/native/framework_web_ssh"
    python3 -u "$repo/tests/native/framework_web_ssh/driver.py" "$out/clients/zephyr/zephyr.exe" 2>&1 |
        tee "$out/clients.log"
    tail -n 1 "$out/clients.log" | grep -qx 'All cases passed\.' || fail 'clients: not every case passed'
}

for part in "${parts[@]}"; do
    "part_$part"
done
printf 'The template with web management and SSH (%s): native_sim only. No board was operated.\n' "${parts[*]}"
