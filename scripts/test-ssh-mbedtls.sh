#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# SSH on wolfCrypt beside HTTPS and PSA Crypto on Mbed TLS, in one image (ADR-0034, Experimental). It is native_sim
# only, and it never flashes, resets or runs anything on a board.
#
#   scripts/test-ssh-mbedtls.sh [part...]
#
# The parts, all of them but pools when none is named:
#   image:    tests/native/management_ssh with CRUX_WEB_PROFILE=mbed on an unmodified Zephyr: the build, its .config,
#             the symbols of the image and its SBOM.
#   run:      tests/native/management_ssh/driver.py against that image: ssh, sftp and curl, also at the same time.
#   provider: tests/zephyr/ssh_provider with CRUX_SSH_TEST_PROFILE=mbed: the conformance and OpenSSH cases of
#             scripts/test-ssh-provider.sh on this profile.
#   stored:   the host key from the credential store: made once and kept, and one that the Wolf profile stored.
#   entropy:  a PSA seed from a device that fails, at the start and at a later reseed: no key and no signature. The
#             control builds Zephyr's own entropy source, which falls back, and must show a signature and a key.
#   identity: tests/native/framework_ssh_identity: with the framework, no device identity leaves HTTPS and SSH off.
#   pools:    the image on Zephyr's own TCP, to read the peaks of its packet pools under load. It makes the network
#             interface zeth, so it needs CAP_NET_ADMIN and /dev/net/tun, which the Dev Container does not have.
#
# It needs Linux with the OpenSSH client tools, curl and OpenSSL, and a workspace with the optional stacks:
#   west config manifest.group-filter -- +crux-secure-management && west update
# No default workflow runs it, because wolfSSH stays out of default CI: scripts/check-ssh-boundaries.py.
# CRUX_WORKSPACE names the workspace, CRUX_SSH_MBEDTLS_OUTPUT the output folder and CRUX_SSH_MBEDTLS_JOBS the
# parallelism of a build. CRUX_SSH_MBEDTLS_KEEP=n removes each build folder after its part.
set -euo pipefail

parts=("$@")
[[ ${#parts[@]} -gt 0 ]] || parts=(image run provider stored entropy identity)
for part in "${parts[@]}"; do
    case "$part" in image | run | provider | stored | entropy | identity | pools) ;; *)
        printf 'usage: %s [image|run|provider|stored|entropy|identity|pools ...]\n' "$0" >&2
        exit 2
        ;;
    esac
done
[[ "$(uname -s)" == Linux ]] || { printf 'Run this script in the Linux Dev Container image.\n' >&2; exit 2; }

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
out="${CRUX_SSH_MBEDTLS_OUTPUT:-$repo/build/ssh-mbedtls}"
jobs="${CRUX_SSH_MBEDTLS_JOBS:-4}"
crypto="$workspace/modules/crypto"
provider="$repo/tests/zephyr/ssh_provider"
composition="$repo/tests/native/management_ssh"
export ZEPHYR_BASE="$workspace/zephyr" ZEPHYR_TOOLCHAIN_VARIANT=host

fail() {
    printf 'FAIL: %s\n' "$*" >&2
    exit 1
}

for module in wolfssl wolfssh mbedtls tf-psa-crypto; do
    [[ -e "$crypto/$module/.git" ]] ||
        fail "$module is missing. Enable the optional stacks: west config manifest.group-filter -- +crux-secure-management && west update"
done
[[ -e "$workspace/modules/fs/fatfs/.git" ]] || fail 'the fatfs module is missing: west update fatfs'
[[ -z "$(git -C "$ZEPHYR_BASE" status --porcelain --untracked-files=no)" ]] ||
    fail 'the Zephyr checkout has changes: this profile is for an unmodified Zephyr'
mkdir -p "$out"
# wolfPSA is left out: no part of this profile uses it. Only the image of the Wolf profile adds it.
modules="$repo;$crypto/wolfssl;$crypto/wolfssh;$crypto/mbedtls;$crypto/tf-psa-crypto;$workspace/modules/fs/fatfs"

configure() { # name, source folder, extra arguments
    local name="$1" source="$2"
    shift 2
    rm -rf "${out:?}/$name"
    cmake -S "$source" -B "$out/$name" -G Ninja -DBOARD=native_sim/native/64 "-DZEPHYR_MODULES=$modules" \
        "-DPython3_EXECUTABLE=$(command -v python3)" "$@" > "$out/$name-configure.log" 2>&1 ||
        { tail -30 "$out/$name-configure.log" >&2; fail "$name: the configuration failed"; }
}

compile() { # name
    ninja -C "$out/$1" -j "$jobs" > "$out/$1-build.log" 2>&1 ||
        { grep -E 'error|FAILED|undefined' "$out/$1-build.log" | head -20 >&2; fail "$1: the build failed"; }
    printf 'built: %s\n' "$out/$1/zephyr/zephyr.exe"
}

drop() { # name
    [[ "${CRUX_SSH_MBEDTLS_KEEP:-y}" != n ]] || rm -rf "${out:?}/$1"
}

# What makes the profile safe to use, from the resolved configuration.
check_config() { # name
    local config="$out/$1/zephyr/.config" setting
    for setting in CONFIG_MBEDTLS=y CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS=y CONFIG_WOLFSSL_CRYPTO_ONLY=y \
        CONFIG_WOLFSSL_AES_CONSTANT_TIME=y CONFIG_CRUX_PSA_THREADING=y; do
        grep -qx "$setting" "$config" || fail "$1: $setting is missing from the .config"
    done
    ! grep -qE '^CONFIG_(WOLFPSA|TEST_RANDOM_GENERATOR|TEST_CSPRNG_GENERATOR)=y' "$config" ||
        fail "$1: the .config has wolfPSA or a test generator"
}

# Which zephyr_entropy.c the build compiles: "corrected" (the copy that fails closed) or "original".
entropy_source() { # name
    python3 - "$out/$1/compile_commands.json" "$ZEPHYR_BASE/modules/mbedtls/zephyr_entropy.c" <<'PY'
import json
import sys
from pathlib import Path

files = {Path(item["file"]).resolve() for item in json.loads(Path(sys.argv[1]).read_text())
         if Path(item["file"]).name.endswith("zephyr_entropy.c")}
original = Path(sys.argv[2]).resolve()
print("none" if not files else "original" if files == {original} else
      "corrected" if original not in files and len(files) == 1 else "both")
PY
}

run_cases() { # log name, command
    local log="$out/$1.log"
    shift
    "$@" 2>&1 | tee "$log"
    tail -n 1 "$log" | grep -q '^All cases passed\.$' || fail "not every case passed: $log"
}

part_image() {
    # west spdx needs the CMake file API query before the configuration (Zephyr, "Software bill of materials").
    rm -rf "$out/image"
    (cd "$workspace" && west spdx --init -d "$out/image") > "$out/image-spdx.log" 2>&1 || fail 'west spdx --init failed'
    cmake -S "$composition" -B "$out/image" -G Ninja -DBOARD=native_sim/native/64 "-DZEPHYR_MODULES=${modules#*;}" \
        "-DPython3_EXECUTABLE=$(command -v python3)" -DCRUX_WEB_PROFILE=mbed -DCONFIG_BUILD_OUTPUT_META=y \
        > "$out/image-configure.log" 2>&1 ||
        { tail -30 "$out/image-configure.log" >&2; fail 'image: the configuration failed'; }
    compile image
    check_config image
    size "$out/image/zephyr/zephyr.elf" | tee "$out/size.txt"
    python3 "$repo/scripts/check-composition-image.py" --profile mbed-ssh --services "$out/image/zephyr/zephyr.elf"
    (cd "$workspace" && west spdx -d "$out/image") >> "$out/image-spdx.log" 2>&1 || fail 'west spdx failed'
    local module
    for module in mbedtls tf-psa-crypto wolfssl wolfssh; do
        grep -qE "^PackageName: .*$module" "$out"/image/spdx/*.spdx || fail "the SBOM does not list $module"
    done
    ! grep -qiE '^PackageName: .*wolfpsa' "$out"/image/spdx/*.spdx || fail 'the SBOM lists wolfPSA'
    printf 'SBOM ok: Mbed TLS, TF-PSA-Crypto, wolfSSL and wolfSSH, and no wolfPSA\n'
}

part_run() {
    local executable="$out/image/zephyr/zephyr.exe"
    [[ -x "$executable" ]] || fail "no image at $executable: run the part image first"
    python3 -I "$composition/driver.py" "$executable" --profile mbed --output "$out"
}

part_provider() {
    configure provider "$provider" -DCRUX_SSH_TEST_PROFILE=mbed "-DEXTRA_CONF_FILE=$provider/native_sim.conf"
    compile provider
    check_config provider
    "$out/provider/zephyr/zephyr.exe" -testargs conformance | tee "$out/conformance.log"
    grep -qE '^[1-9][0-9]* cases, 0 failed$' "$out/conformance.log" || fail 'the conformance cases did not all pass'
    run_cases openssh python3 -u "$provider/openssh_test.py" "$out/provider/zephyr/zephyr.exe"
    drop provider
}

part_stored() {
    local mbed_modules="$modules"
    [[ -e "$crypto/wolfpsa/.git" ]] || fail 'the image of the Wolf profile needs wolfpsa. Run: west update wolfpsa'
    modules="$modules;$crypto/wolfpsa"
    configure stored-wolf "$provider" -DCRUX_SSH_TEST_STORED_HOST_KEY=ON "-DEXTRA_CONF_FILE=$provider/native_sim.conf"
    modules="$mbed_modules"
    compile stored-wolf
    configure stored "$provider" -DCRUX_SSH_TEST_PROFILE=mbed -DCRUX_SSH_TEST_STORED_HOST_KEY=ON \
        "-DEXTRA_CONF_FILE=$provider/native_sim.conf"
    compile stored
    check_config stored
    run_cases stored-host-key python3 -u "$provider/openssh_test.py" "$out/stored/zephyr/zephyr.exe" \
        --stored-host-key --profile mbed --wolf-image "$out/stored-wolf/zephyr/zephyr.exe"
    drop stored-wolf
    drop stored
}

entropy_image() { # name, extra arguments
    local name="$1"
    shift
    configure "$name" "$provider" -DCRUX_SSH_TEST_PROFILE=mbed -DCRUX_SSH_TEST_STORED_HOST_KEY=ON \
        -DCRUX_SSH_TEST_ENTROPY_DEVICE=ON "-DEXTRA_CONF_FILE=$provider/native_sim.conf" "$@"
    compile "$name"
    check_config "$name"
}

part_entropy() {
    local seen
    entropy_image entropy
    # One corrected copy, although this image has no web component, which used to be what added it.
    seen="$(entropy_source entropy)"
    [[ "$seen" == corrected ]] || fail "entropy: the image compiles this zephyr_entropy.c: $seen"
    run_cases entropy-reseed python3 -u "$provider/openssh_test.py" "$out/entropy/zephyr/zephyr.exe" --entropy reseed
    drop entropy
    entropy_image entropy-start -DCONFIG_CRUX_TEST_ENTROPY_INIT_FAILS=y
    run_cases entropy-start python3 -u "$provider/openssh_test.py" "$out/entropy-start/zephyr/zephyr.exe" --entropy start
    drop entropy-start
    # The control: the same cases must fail on Zephyr's own source, which reads sys_rand_get() instead.
    entropy_image entropy-control -DCRUX_MBEDTLS_ENTROPY_CONTROL=ON -DCRUX_SSH_TEST_IMAGE=ON
    seen="$(entropy_source entropy-control)"
    [[ "$seen" == original ]] || fail "entropy-control: the image compiles this zephyr_entropy.c: $seen"
    if python3 -u "$provider/openssh_test.py" "$out/entropy-control/zephyr/zephyr.exe" --entropy reseed \
        > "$out/entropy-control.log" 2>&1; then
        fail 'control: the reseed case passed on the source that falls back'
    fi
    local line
    for line in 'ENTROPY device=failing reseed=1 sign=1' 'ENTROPY device=failing reseed=1 key=1'; do
        grep -q "$line" "$out/entropy-control.log" ||
            fail "control: the case failed for another reason: $out/entropy-control.log"
    done
    printf 'control ok: with the source that falls back, a signature and a key follow a failed reseed\n'
    drop entropy-control
}

part_identity() {
    local scenario picolibc="$workspace/modules/lib/picolibc"
    # The framework's image runs on picolibc: the web adapter refuses the host's C library.
    [[ -e "$picolibc/.git" ]] || fail 'identity needs the picolibc module: west update picolibc'
    local modules="$modules;$picolibc"
    for scenario in required first-start; do
        configure "identity-$scenario" "$repo/tests/native/framework_ssh_identity" \
            "-DCRUX_IDENTITY_FIRST_START=$([[ "$scenario" == first-start ]] && echo ON || echo OFF)"
        compile "identity-$scenario"
        check_config "identity-$scenario"
        timeout 300 "$out/identity-$scenario/zephyr/zephyr.exe" 2>&1 | tee "$out/identity-$scenario.log" ||
            fail "identity-$scenario: the image failed"
        grep -q 'PROJECT EXECUTION SUCCESSFUL' "$out/identity-$scenario.log" || fail "identity-$scenario: the case failed"
        drop "identity-$scenario"
    done
}

part_pools() {
    [[ -c /dev/net/tun ]] || fail 'pools needs /dev/net/tun and CAP_NET_ADMIN'
    rm -rf "$out/pools"
    cmake -S "$composition" -B "$out/pools" -G Ninja -DBOARD=native_sim/native/64 "-DZEPHYR_MODULES=${modules#*;}" \
        "-DPython3_EXECUTABLE=$(command -v python3)" -DCRUX_WEB_PROFILE=mbed -DCRUX_SSH_TEST_ZEPHYR_TCP=ON \
        > "$out/pools-configure.log" 2>&1 ||
        { tail -30 "$out/pools-configure.log" >&2; fail 'pools: the configuration failed'; }
    compile pools
    check_config pools
    python3 -I "$composition/driver.py" "$out/pools/zephyr/zephyr.exe" --profile mbed --tap --output "$out/pools-run"
    drop pools
}

for part in "${parts[@]}"; do
    "part_$part"
done
printf 'SSH beside Mbed TLS (%s): native_sim only. No board was operated.\n' "${parts[*]}"
