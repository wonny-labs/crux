#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The starter image check (criterion 47): a copy of templates/product/ joins a west workspace of its
# own with the framework at the commit under test, builds and runs on native_sim, runs its first
# test, and builds for the reference board.
#
#   tests/framework/template/run.sh workspace|build|run|test|board|all FOLDER
#
#   workspace  make FOLDER a new west workspace by the joining steps of templates/product/README.md: a copy of
#              templates/product/ as the manifest repository, pinned by scripts/update-crux-pin.py at the commit
#              of this clone, a clone of that commit and west init; then, in the order of
#              tests/framework/product_integration/run.sh, west update with the default groups, the project
#              list checked, the copy's Mbed TLS group switched on, the list checked again against
#              the first, and west update for the Mbed modules (with CRUX_TEMPLATE_WEST_CACHE as
#              west's --path-cache when it is set); then the framework's commit, the template checks
#              of the copy, and the Python requirements of Zephyr and Twister
#   build      build the copy for native_sim/native/64 with the verified Zephyr gate
#   run        run the image until a simulated time limit and check that the log shows the init and
#              start entries of the template's descriptor, in that order, under the log source
#              app.product that the copy declares
#   test       run the copy's first test with Twister on native_sim
#   board      build the copy for the reference board (CRUX_TEMPLATE_BOARD, by default
#              mimxrt1060_evk@B/mimxrt1062/qspi) with the Zephyr SDK and the verified Zephyr gate,
#              then its signed build with sysbuild and MCUboot, and verify the signature with
#              MCUboot's published development key; it pip-installs MCUboot's
#              scripts/requirements.txt into the active Python ($PYTHON, by default python3) for imgtool,
#              pinned by the framework's scripts/requirements-constraints.txt
#   all        workspace, build, run and test in order
#
# FOLDER must not exist, be empty, or be a workspace that this script made earlier (it holds the file
# .template-workspace); anything else is refused and left alone. The script needs Linux (native_sim),
# git, west, CMake, Ninja, a host C compiler and Python 3 with PyYAML, and the Zephyr SDK for the
# board step. It flashes nothing and operates no board. scripts/ci/checks.toml runs it in the
# job framework-template (native_sim, full and nightly) and in framework-base (the board build, nightly);
# docs/ci.md#framework-jobs.
set -euo pipefail

usage() {
    printf 'Usage: %s workspace|build|run|test|board|all FOLDER\n' "$0" >&2
    exit 2
}

[[ $# -eq 2 ]] || usage
step=$1
case "$step" in
    workspace | build | run | test | board | all) ;;
    *) usage ;;
esac
if [[ "$(uname -s)" != Linux && -z "${CRUX_TEMPLATE_ANY_HOST:-}" ]]; then
    printf 'error: native_sim needs a Linux host. Run this in the Dev Container. See docs/ci.md#framework-jobs.\n' >&2
    exit 2
fi

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
repo=$(git -C "$here" rev-parse --show-toplevel)
folder=$2
# An absolute folder below the root only: an empty value or / would put the workspace in the wrong place.
if [[ "$folder" != /?* || "$folder" == / || "$folder" =~ ^/+$ ]]; then
    printf 'error: FOLDER must be an absolute path below /, and it is %s\n' "${folder:-empty}" >&2
    exit 2
fi
marker=.template-workspace
native=native_sim/native/64
board=${CRUX_TEMPLATE_BOARD:-mimxrt1060_evk@B/mimxrt1062/qspi}
python=${PYTHON:-python3}

fail() {
    printf 'FAIL: %s\n' "$*" >&2
    exit 1
}

make_workspace() {
    if [[ -e "$folder" ]]; then
        if [[ -f "$folder/$marker" ]]; then
            rm -rf -- "$folder"
        elif [[ -d "$folder" && -z "$(ls -A "$folder")" ]]; then
            rmdir -- "$folder"
        else
            printf 'error: %s exists and is not a workspace that this script made; it is left alone.\n' "$folder" >&2
            exit 2
        fi
    fi
    local sha
    sha=$(git -C "$repo" rev-parse HEAD)
    mkdir -p "$folder"
    : > "$folder/$marker"
    folder=$(cd "$folder" && pwd)

    # The joining steps of templates/product/README.md, with the clone of this check as Crux.
    cp -R "$repo/templates/product" "$folder/product-x"
    "$python" "$repo/scripts/update-crux-pin.py" --manifest "$folder/product-x/west.yml" --to "$sha" --no-hook
    git -C "$folder/product-x" init --quiet
    git -C "$folder/product-x" add .
    git -C "$folder/product-x" -c user.name="template check" -c user.email="template-check@localhost" \
        commit --quiet -m "feat: start product-x"

    # The commit under test is cloned before west update, so west finds it in place and does not
    # fetch it: the commit may exist only in this clone. A product fetches it from its remote.
    git clone --quiet --no-checkout "$repo" "$folder/crux"
    git -C "$folder/crux" checkout --quiet --detach "$sha"

    cd "$folder"
    west init -l product-x
    # The copy's manifest switches the Mbed TLS group on. Nothing of that group is fetched before
    # scripts/framework/check_mbed_only.py has checked the resolved list (framework checks, "The workspace
    # manifest"), so the first update runs with the group off: the local manifest.group-filter
    # option is applied after the manifest's group-filter (west's group filters). Removing the
    # option then leaves the copy's own manifest in force, which is what the second check reads.
    west config --local manifest.group-filter -- -crux-secure-management
    update_workspace
    west list --all -f '{name} {active}' > list-default.txt
    cat list-default.txt
    "$python" crux/scripts/framework/check_mbed_only.py --mode default < list-default.txt
    west config --local --delete manifest.group-filter
    # The import of Crux keeps the wolf projects out of the resolved manifest.
    west list --all -f '{name} {active}' > list-mbed.txt
    cat list-mbed.txt
    "$python" crux/scripts/framework/check_mbed_only.py --mode mbed --baseline list-default.txt < list-mbed.txt
    update_workspace
    for name in wolfssl wolfssh wolfpsa; do
        [[ ! -e "modules/crypto/$name" ]] || fail "unexpected $name in the workspace"
    done
    for name in mbedtls tf-psa-crypto; do
        [[ -d "modules/crypto/$name" ]] || fail "missing $name in the workspace"
    done
    [[ "$(git -C crux rev-parse HEAD)" == "$sha" ]] || fail "crux is not at $sha"
    [[ "$(west list crux -f '{sha}')" == "$sha" ]] || fail "west does not resolve crux at $sha"
    "$python" "$repo/scripts/framework/check_template.py" --root "$folder/product-x/app"
    "$python" -m pip install --quiet -r zephyr/scripts/requirements-base.txt \
        -r zephyr/scripts/requirements-build-test.txt -r zephyr/scripts/requirements-run-test.txt \
        -c crux/scripts/requirements-constraints.txt
    printf 'ok: a copy of the template at %s imports crux at %s\n' "$folder/product-x" "$sha"
}

# West update for the workspace step, with the cache when one is set.
update_workspace() {
    if [[ -n "${CRUX_TEMPLATE_WEST_CACHE:-}" ]]; then
        west update --path-cache "$CRUX_TEMPLATE_WEST_CACHE"
    else
        west update
    fi
}

need_workspace() {
    [[ -f "$folder/$marker" && -d "$folder/.west" ]] ||
        fail "$folder is not a workspace of this script; run the workspace step first"
    folder=$(cd "$folder" && pwd)
    cd "$folder"
    export ZEPHYR_BASE="$folder/zephyr"
}

require_options() {
    local config=$1
    shift
    for option in "$@"; do
        grep -qxF "$option" "$config" || fail "missing $option in the configuration of the copy"
    done
}

refuse_options() {
    local config=$1
    shift
    for option in "$@"; do
        ! grep -qxF "$option" "$config" || fail "unexpected $option in the configuration of the copy"
    done
}

build_native() {
    need_workspace
    export ZEPHYR_TOOLCHAIN_VARIANT="${ZEPHYR_TOOLCHAIN_VARIANT:-host}"
    west build -p always -b "$native" -d "$folder/build/native_sim" product-x/app -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON
    local config="$folder/build/native_sim/zephyr/.config"
    require_options "$config" CONFIG_ZEPHYR_CRUX_MODULE=y CONFIG_CRUX_FRAMEWORK=y \
        CONFIG_CRUX_FRAMEWORK_SUPERVISION=y CONFIG_CRUX_FRAMEWORK_MANAGEMENT=y \
        CONFIG_CRUX_FRAMEWORK_CLI_SERIAL=y CONFIG_CRUX_FRAMEWORK_TIME_SYNC=y
    # The framework comes from the project of the workspace, not from the clone that ran this script.
    grep -qF "$folder/crux" "$folder/build/native_sim/zephyr_modules.txt" ||
        fail "the module crux is not the project of the workspace"
    printf 'ok: the copy of the template builds for %s with the imported framework\n' "$native"
}

run_native() {
    need_workspace
    local log="$folder/run.log"
    # --stop_at ends the simulation at that simulated time with exit status 0 (native_sim's timer
    # model); timeout guards the host time.
    timeout -k 10 "${CRUX_TEMPLATE_TIMEOUT:-300}" "$folder/build/native_sim/zephyr/zephyr.exe" \
        --stop_at="${CRUX_TEMPLATE_STOP_AT:-30}" > "$log" 2>&1 ||
        { tail -40 "$log" >&2; fail 'the image failed, or ran past its time limit'; }
    cat "$log"
    local init start
    init=$(grep -nF 'app.product: init' "$log" | head -n 1 | cut -d: -f1)
    start=$(grep -nF 'app.product: start' "$log" | head -n 1 | cut -d: -f1)
    [[ -n "$init" ]] || fail 'the log does not show the init entry of the template'
    [[ -n "$start" ]] || fail 'the log does not show the start entry of the template'
    ((init < start)) || fail 'the log shows start before init'
    printf 'ok: the copy of the template runs on native_sim; init and start ran. Nothing was flashed.\n'
}

test_native() {
    need_workspace
    export ZEPHYR_TOOLCHAIN_VARIANT="${ZEPHYR_TOOLCHAIN_VARIANT:-host}"
    west twister -T product-x/app -p "$native" -O "$folder/twister-out" --inline-logs \
        -x=CRUX_REQUIRE_VERIFIED_ZEPHYR=ON
    printf 'ok: the first test of the copy passes on native_sim\n'
}

build_board() {
    need_workspace
    west build -p always -b "$board" -d "$folder/build/board" product-x/app -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON
    local build="$folder/build/board/zephyr"
    for output in zephyr.bin zephyr.elf; do
        [[ -f "$build/$output" ]] || fail "missing $output"
    done
    check_product_image "$build"
    printf 'ok: the copy of the template builds for %s. No flash, reset or hardware command was run.\n' "$board"
    build_signed
}

# The signed build of README.md, "Build a signed image": sysbuild builds MCUboot and the application
# from app/sysbuild.conf and app/sysbuild/, and signs the application. No key argument is given, so
# Zephyr signs with MCUboot's published development key, which only a build check may use.
build_signed() {
    local mcuboot="$folder/bootloader/mcuboot"
    local key="$mcuboot/root-ec-p256.pem"
    local build="$folder/build/signed"
    [[ -f "$key" ]] || fail "MCUboot is not in the workspace: the copy's west.yml must switch on crux-boot"
    # imgtool, which signs the image, imports packages that the Zephyr requirements do not list.
    "$python" -m pip install --quiet -r "$mcuboot/scripts/requirements.txt" \
        -c "$folder/crux/scripts/requirements-constraints.txt"
    west build -p always --sysbuild -b "$board" -d "$folder/build/signed" product-x/app -- \
        -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON -DPython3_EXECUTABLE="$(command -v "$python")"
    for output in app/zephyr/zephyr.signed.bin app/zephyr/zephyr.signed.confirmed.bin mcuboot/zephyr/zephyr.bin; do
        [[ -s "$build/$output" ]] || fail "missing $output in the signed build"
    done
    check_product_image "$build/app/zephyr"
    require_options "$build/app/zephyr/.config" CONFIG_BOOTLOADER_MCUBOOT=y \
        CONFIG_MCUBOOT_BOOTLOADER_MODE_RAM_LOAD_WITH_REVERT=y
    require_options "$build/mcuboot/zephyr/.config" CONFIG_BOOT_RAM_LOAD=y CONFIG_BOOT_RAM_LOAD_REVERT=y \
        CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=y CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START=0x80000000 \
        CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE=33554432
    # The framework's retained region is where Crux's boot composition keeps the shared boot data.
    refuse_options "$build/mcuboot/zephyr/.config" CONFIG_BOOT_SHARE_DATA=y CONFIG_BOOT_SHARE_BACKEND_RETENTION=y
    "$python" "$mcuboot/scripts/imgtool.py" verify -k "$key" "$build/app/zephyr/zephyr.signed.bin" ||
        fail 'the signed application does not verify with the key it was signed with'
    # The SBOM of the application image, from its own folder, as docs/product-release.md writes it.
    west spdx -d "$build/app"
    west spdx -d "$build/app" --spdx-version 3.0 -s "$build/app/spdx3"
    "$python" "$repo/scripts/check-spdx-output.py" --spdx2 "$build/app/spdx" --spdx3 "$build/app/spdx3"
    printf 'ok: the copy of the template builds a signed image with MCUboot for %s, signed with the published development key of MCUboot (never program it). No flash, reset or hardware command was run.\n' "$board"
}

# The options and devicetree roles of a product build on the reference board, in an image folder.
check_product_image() {
    local build=$1
    require_options "$build/.config" CONFIG_ZEPHYR_CRUX_MODULE=y CONFIG_CRUX_FRAMEWORK=y \
        CONFIG_CRUX_FRAMEWORK_SUPERVISION=y CONFIG_CRUX_FRAMEWORK_MANAGEMENT=y \
        CONFIG_CRUX_FRAMEWORK_CLI_SERIAL=y CONFIG_CRUX_FRAMEWORK_TIME_SYNC=y \
        CONFIG_STACK_CANARIES=y CONFIG_HW_STACK_PROTECTION=y CONFIG_RETENTION=y
    # The board files are no development build: no start without a watchdog, no test entropy, no
    # shell and no task watchdog hardware fallback (criteria 19 and 38 for these options).
    refuse_options "$build/.config" CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG=y \
        CONFIG_FAKE_ENTROPY_NATIVE_SIM=y CONFIG_TEST_RANDOM_GENERATOR=y CONFIG_SHELL=y \
        CONFIG_TASK_WDT_HW_FALLBACK=y CONFIG_CRUX_DEVELOPMENT_IMAGE=y CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS=y
    for node in crux-watchdog0 crux_framework_storage crux_framework_retained; do
        grep -q "$node" "$build/zephyr.dts" || fail "no $node in the devicetree of the copy"
    done
}

case "$step" in
    workspace) make_workspace ;;
    build) build_native ;;
    run) run_native ;;
    test) test_native ;;
    board) build_board ;;
    all)
        make_workspace
        build_native
        run_native
        test_native
        ;;
esac
