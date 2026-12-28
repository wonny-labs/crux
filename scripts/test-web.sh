#!/usr/bin/env bash
# Web contract and private HTTP adapter (Issue #184).
#
#   scripts/test-web.sh [host|native|https|target|all] [mbedtls|wolfssl|both]
#
# host:   the suites under debug and sanitizer presets on a fake transport, clang-tidy, the boundary
#         check, the route generator's tests and the review lists.
# native: the adapter on the real Zephyr server, on native_sim over plain HTTP on loopback with the
#         native socket offload, with tests/native/web_http/test_driver.py as the client.
# https:  the adapter over TLS on native_sim (Issue #185), on the management composition and its declared
#         test certificate, with tests/native/web_https/https_driver.py: the native suite over TLS, then the
#         TLS cases. Profiles as for target. CRUX_WEB_FIREFOX names a Firefox binary for the browser check.
# target: compiles and links the adapter for mimxrt1060_evk@B//qspi on a TLS profile. It builds images
#         and never flashes, resets or runs one. mbedtls needs the optional Mbed TLS modules, and
#         wolfssl also the wolfSSL module and a copy of Zephyr with the socket patch. The PSA workflow runs
#         mbedtls, and no default workflow runs wolfssl, because none selects a GPL stack:
#         west config manifest.group-filter -- +crux-secure-management
# all:    host and native.
set -euo pipefail

mode="${1:-all}"
profile="${2:-both}"
case "$mode" in host | native | https | target | all) ;; *)
    printf 'usage: %s [host|native|https|target|all] [mbedtls|wolfssl|both]\n' "$0" >&2
    exit 2
    ;;
esac
case "$profile" in mbedtls | wolfssl | both) ;; *)
    printf 'usage: %s [host|native|https|target|all] [mbedtls|wolfssl|both]\n' "$0" >&2
    exit 2
    ;;
esac
if [[ "$(uname -s)" != Linux ]]; then
    printf 'Web checks are configured for Linux only; reopen this repository in the Dev Container.\n' >&2
    exit 2
fi

repo="$(git rev-parse --show-toplevel)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
export CRUX_CACHE_DIR="${CRUX_CACHE_DIR:-${repo}/../.crux-cache}"
output="${CRUX_WEB_OUTPUT:-$repo/build/web}"
jobs="${CRUX_WEB_JOBS:-4}"
modules="$workspace/modules"
tidy="${CLANG_TIDY:-clang-tidy-18}"
native_board='native_sim/native/64'
# shellcheck source=lib/board.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib/board.sh"
# shellcheck source=lib/zephyr-tree-modules.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib/zephyr-tree-modules.sh"
target_board="$(crux_board_target 'mimxrt1060_evk@B//qspi')"
zephyr_revision=dccb09599635bdff17633fa7e9dab014b91dce90
# v4.4.1, whose files the patch was made against: git apply --3way needs them.
zephyr_patch_base=1f6485eca25431b5ff27ce9a754218c9e559bbbb
zephyr_url=https://github.com/zephyrproject-rtos/zephyr
# As in scripts/test-ssh-wolf-settings.sh. See patches/zephyr/README.md.
patch_url=https://raw.githubusercontent.com/wolfSSL/osp/8c32b060ac6017b1291a6da0875a48637bfb682d/zephyr/4.4/zephyr-tls-4.4.1.patch
patch_sha256=3d1cc0307bbeea5f000698bca5be717f73fdb8c47e90083b003336364e8fdbda
merged_tree=1d00f38c0d029156fb1d34a109fe41a6a7006312

fail() {
    printf 'FAIL: %s\n' "$*" >&2
    exit 1
}

run_host() {
    local targets=(web_routing web_enforcement web_requests web_cpp_headers web_session_login web_session_sessions
        web_session_json web_session_concurrency web_session_cpp_header web_management_status web_management_config
        web_management_save web_management_account web_management_fuzz web_management_cpp_header
        web_management_openapi_fixture web_network_routes web_network_fuzz web_network_short_reads web_network_no_provider
        web_network_openapi_fixture web_network_openapi_fixture_no_provider web_network_cpp_header
        web_reboot_routes web_reboot_no_service web_reboot_openapi_fixture)
    for preset in host-debug host-sanitize; do
        cmake --preset "$preset" -S "$repo" -DFETCHCONTENT_FULLY_DISCONNECTED=ON
        cmake --build --preset "$preset" --target "${targets[@]}"
        ctest --test-dir "$repo/build/linux/${preset#host-}" --output-on-failure --no-tests=error -R '^Web\.'
    done
    "$tidy" -p "$repo/build/linux/debug" "$repo"/components/web/src/*.c "$repo"/tests/web/*.c \
        "$repo"/components/web/session/*.c "$repo"/tests/web/session/*.c \
        "$repo"/components/web/management/*.c "$repo"/tests/web/management/*.c "$repo"/tests/web/network/*.c \
        "$repo"/tests/web/reboot/*.c
    python3 "$repo/scripts/check-web-boundary.py"
    python3 -m unittest discover -s "$repo/tests/build" -p test_web_routes.py
    python3 -m unittest discover -s "$repo/tests/build" -p test_web_tls_profile.py
    python3 "$repo/scripts/check-web-routes.py"
    python3 "$repo/scripts/check-web-routes.py" --reviewed "$repo/tests/native/web_http/reviewed-routes.txt" \
        "$repo"/tests/native/web_http/src/probe_routes.c "$repo"/tests/native/web_http/src/project_routes.c
    python3 "$repo/scripts/check-web-routes.py" --reviewed "$repo/tests/native/web_https/reviewed-routes.txt" \
        "$repo"/tests/native/web_http/src/probe_routes.c "$repo"/tests/native/web_http/src/project_routes.c \
        "$repo"/tests/native/web_https/src/tls_probe.c
}

run_native() {
    local build="$output/native"
    # The build-local server core with the header-phase deadline refuses drift. See patches/zephyr/README.md.
    ZEPHYR_BASE="$workspace/zephyr" python3 "$repo/tests/native/web_http/test_prepare_header_deadline.py"
    ZEPHYR_BASE="$workspace/zephyr" cmake -S "$repo/tests/native/web_http" -B "$build" -G Ninja \
        -DBOARD="$native_board" "-DZEPHYR_MODULES=$repo" "-DPython3_EXECUTABLE=$(command -v python3)"
    ninja -C "$build" -j "$jobs"
    # The image must use Zephyr's fnmatch, as a target does. A test on the host's would show nothing.
    nm "$build/zephyr/zephyr.exe" > "$build/symbols.txt"
    if grep -q 'U fnmatch@' "$build/symbols.txt"; then
        fail "the image uses the host's fnmatch, which reads Zephyr's flags differently"
    fi
    grep -q ' [tT] fnmatch$' "$build/symbols.txt" || fail "the image has no Zephyr fnmatch"
    grep -qx 'CONFIG_NET_NATIVE_OFFLOADED_SOCKETS=y' "$build/zephyr/.config" ||
        fail "the image must use the native socket offload"
    # Both images run, so that a failure of one does not hide the other.
    local failed=0
    python3 "$repo/tests/native/web_http/test_driver.py" "$build/zephyr/zephyr.exe" \
        --results "$output/native-results.json" || failed=1
    printf 'native_sim result, plain HTTP on loopback, not device evidence: %s\n' "$output/native-results.json"
    # A bind text that is not an address must stop the start, and not open every address.
    local refused="$output/native-bad-bind"
    ZEPHYR_BASE="$workspace/zephyr" cmake -S "$repo/tests/native/web_http" -B "$refused" -G Ninja \
        -DBOARD="$native_board" "-DZEPHYR_MODULES=$repo" "-DPython3_EXECUTABLE=$(command -v python3)" \
        "-DEXTRA_CONF_FILE=$repo/tests/native/web_http/bad-bind.conf"
    ninja -C "$refused" -j "$jobs"
    grep -qx 'CONFIG_CRUX_WEB_BIND_ADDRESS="127.0.0.300"' "$refused/zephyr/.config" ||
        fail "the refused image does not hold the bad bind text"
    python3 "$repo/tests/native/web_http/test_driver.py" "$refused/zephyr/zephyr.exe" --expect-start-refused \
        --results "$output/native-bad-bind-results.json" || failed=1
    ((failed == 0)) || fail "a native web case failed; see the output above"
}

run_https() { # profile
    local selected="$1" short="${1%%tls}" tree="$workspace/zephyr" build
    short="${short%%ssl}"
    build="$output/https-$short"
    if [[ "$selected" == wolfssl ]]; then
        prepare_patched_zephyr
        tree="$patched_zephyr"
    fi
    (cd "$workspace" && ZEPHYR_BASE="$tree" ZEPHYR_TOOLCHAIN_VARIANT=host west build -p always -b "$native_board" \
        -d "$build" -o="-j$jobs" "$repo/tests/native/web_https" -- "-DCRUX_WEB_PROFILE=$short") > "$build.log" 2>&1 ||
        { tail -40 "$build.log" >&2; fail "$short: the HTTPS image did not build"; }
    nm "$build/zephyr/zephyr.exe" > "$build/symbols.txt"
    if grep -q 'U fnmatch@' "$build/symbols.txt"; then
        fail "the image uses the host's fnmatch, which reads Zephyr's flags differently"
    fi
    grep -q ' [tT] fnmatch$' "$build/symbols.txt" || fail "the image has no Zephyr fnmatch"
    grep -q ' [tT] crux_nsos_set_rdhup$' "$build/symbols.txt" || fail "the image lacks the offload's FIN fix"
    for setting in NET_NATIVE_OFFLOADED_SOCKETS=y NET_SOCKETS_SOCKOPT_TLS=y NET_SOCKETS_TLS_CONNECT_TIMEOUT=2000; do
        grep -qx "CONFIG_$setting" "$build/zephyr/.config" || fail "$short: the image needs CONFIG_$setting"
    done
    if grep -q '^CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS=y' "$build/zephyr/.config"; then
        fail "the HTTPS image must not hold plain HTTP"
    fi
    python3 "$repo/tests/native/web_https/https_driver.py" "$build/zephyr/zephyr.exe" --profile "$short" \
        --results "$output/https-$short-results.json" ${CRUX_WEB_FIREFOX:+--firefox "$CRUX_WEB_FIREFOX"}
    printf 'native_sim result over TLS, %s profile, not device evidence: %s\n' "$short" "$output/https-$short-results.json"
}

# A depth-1 workspace lacks v4.4.2 and v4.4.1, so the copy fetches them into its own objects.
prepare_patched_zephyr() {
    local tree="$output/zephyr-wolf" patch="$output/zephyr-tls-4.4.1.patch"
    if [[ ! -d "$tree/.git" ]]; then
        if [[ ! -f "$patch" ]]; then
            curl -fsSL -o "$patch" "$patch_url"
        fi
        printf '%s  %s\n' "$patch_sha256" "$patch" | sha256sum --check --quiet
        git clone -q --shared --no-checkout "$workspace/zephyr" "$tree"
        crux_git_fetch_missing "$tree" "$zephyr_url" "$zephyr_revision" ||
            fail "Zephyr v4.4.2 is not available. Delete $tree before the next run."
        crux_git_fetch_missing "$tree" "$zephyr_url" "$zephyr_patch_base" ||
            fail "Zephyr v4.4.1 is not available. Delete $tree before the next run."
        git -C "$tree" config core.sparseCheckout true
        git -C "$tree" config core.sparseCheckoutCone false
        printf '/*\n!/doc/\n!/tests/\n!/samples/\n' > "$tree/.git/info/sparse-checkout"
        git -C "$tree" checkout -q --detach "$zephyr_revision"
        git -C "$tree" apply --3way "$patch"
    fi
    [[ "$(git -C "$tree" write-tree)" == "$merged_tree" ]] ||
        fail "$tree does not hold the expected merge. Delete it to make it again."
    patched_zephyr="$tree"
}

run_target() { # profile
    local selected="$1" build="$output/target-$1" tree="$workspace/zephyr" list tls_symbol
    local nm="$ZEPHYR_SDK_INSTALL_DIR/gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi-nm"
    crux_board_require "$target_board" 'mimxrt1060_evk@B//qspi'
    list="$modules/hal/cmsis;$modules/hal/cmsis_6;$modules/hal/nxp;$repo"
    if [[ "$selected" == wolfssl ]]; then
        prepare_patched_zephyr
        tree="$patched_zephyr"
        # The patched v4.4.2 copy builds with the HAL modules that its own west.yml pins.
        list="$(crux_tree_hal_modules "$workspace" "$tree" "$output/zephyr-wolf-modules")" ||
            fail "the HAL modules of $tree/west.yml are not available"
        list="$list;$repo;$modules/crypto/wolfssl"
        # The image builds the v4.4.2 server core with the header deadline. See patches/zephyr/README.md.
        ZEPHYR_BASE="$tree" python3 "$repo/tests/native/web_http/test_prepare_header_deadline.py"
        tls_symbol=wolfSSL_accept
    else
        list="$list;$modules/crypto/mbedtls;$modules/crypto/tf-psa-crypto"
        tls_symbol=mbedtls_ssl_handshake
    fi
    ZEPHYR_BASE="$tree" cmake -S "$repo/tests/zephyr/web_compile" -B "$build" -G Ninja -DBOARD="$target_board" \
        "-DEXTRA_CONF_FILE=$repo/tests/zephyr/web_compile/$selected.conf" "-DZEPHYR_MODULES=$list" \
        "-DPython3_EXECUTABLE=$(command -v python3)"
    ninja -C "$build" -j "$jobs" | tee "$build.log" | tail -4
    grep -E '^ *(FLASH|RAM):' "$build.log"
    grep -qx 'CONFIG_HTTP_SERVER_RESOURCE_WILDCARD=y' "$build/zephyr/.config" || fail "wildcard resources are off"
    grep -qx 'CONFIG_NET_SOCKETS_SOCKOPT_TLS=y' "$build/zephyr/.config" || fail "the TLS socket is off"
    if grep -q '^CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS=y' "$build/zephyr/.config"; then
        fail "a target image must not hold plain HTTP"
    fi
    "$nm" "$build/zephyr/zephyr.elf" > "$build/symbols.txt"
    for symbol in fnmatch crux_web_zephyr_callback "$tls_symbol"; do
        grep -q " $symbol\$" "$build/symbols.txt" || fail "$symbol is missing from the image"
    done
    # The session module of #186 compiles for the target. It is not linked, see the CMakeLists.
    local session_objects=4
    if [[ "$selected" == mbedtls ]]; then session_objects=5; fi
    [[ "$(find "$build" -path '*crux_web_session_compile.dir*' -name '*.obj' | wc -l)" -eq "$session_objects" ]] ||
        fail "the session module did not compile for the target"
    printf 'Target compile result (not flashed): %s on the %s profile.\n' "$target_board" "$selected"
}

mkdir -p "$output"
case "$mode" in
    host) run_host ;;
    native) run_native ;;
    https)
        if [[ "$profile" == mbedtls || "$profile" == both ]]; then run_https mbedtls; fi
        if [[ "$profile" == wolfssl || "$profile" == both ]]; then run_https wolfssl; fi
        ;;
    all)
        run_host
        run_native
        ;;
    target)
        if [[ "$profile" == mbedtls || "$profile" == both ]]; then run_target mbedtls; fi
        if [[ "$profile" == wolfssl || "$profile" == both ]]; then run_target wolfssl; fi
        ;;
esac
