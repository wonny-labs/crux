#!/usr/bin/env bash
# Host coverage and the one coverage gate of the repository (tests/suites.md#test-coverage, ADR-0009 T12):
# build the Host tree and the framework host tests (tests/framework/host) with --coverage, run
# their CTest sets, report, and check the line total of Core and of the framework.
#
#   coverage-host.sh run      configure, build and run both CTest sets (a build or test failure fails)
#   coverage-host.sh report   collect the data and write the reports (a tool failure never gates)
#   coverage-host.sh gate     fail when the line total of Core (components/) or of the framework
#                             (framework/src/) is below the floor below, or was not measured
#
# The coverage flags of the Host tree are passed on the command line: CMakePresets.json is not
# edited. The other settings equal the host-debug preset. The framework host tests switch their
# own coverage option on. Reports go to build/coverage/host/report.
set -euo pipefail

# The gate: the measured floor of Core, the lowest Host line total of the main branch's runs from
# 2 to 4 December 2026 (96.47 percent, 14935 of 15482 lines), rounded down; the framework gate that
# it replaced was the same. Raise it with an approved change; never lower it to make a check pass.
floor=96

if [[ "$(uname -s)" != Linux ]]; then
    printf 'Host coverage is configured for Linux only; reopen this repository in the Dev Container.\n' >&2
    exit 2
fi
mode="${1:-}"
if [[ "$mode" != run && "$mode" != report && "$mode" != gate ]]; then
    printf 'Usage: %s run|report|gate\n' "$0" >&2
    exit 2
fi

repo="$(git rev-parse --show-toplevel)"
build="$repo/build/coverage/host"
out="$build/report"
# A build folder of its own, outside the Host tree's: gcovr reads each tree with its own settings.
framework_build="$repo/build/coverage/framework-host"
export CRUX_CACHE_DIR="${CRUX_CACHE_DIR:-${repo}/../.crux-cache}"
# Clang writes gcov-compatible data; llvm-cov reads it. Set CRUX_GCOV for another reader.
gcov_tool="${CRUX_GCOV:-llvm-cov-18 gcov}"

if [[ "$mode" == run ]]; then
    mkdir -p "$CRUX_CACHE_DIR/cmake"
    rm -rf "$build"
    cmake -S "$repo" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
        -DFETCHCONTENT_BASE_DIR="$CRUX_CACHE_DIR/cmake" \
        -DCMAKE_C_FLAGS=--coverage -DCMAKE_CXX_FLAGS=--coverage -DCMAKE_EXE_LINKER_FLAGS=--coverage
    cmake --build "$build"
    # Ssh.cli_entry_symbols reads the undefined symbols of the SSH entry points' object files
    # and refuses any it does not know. --coverage adds llvm_gcda_* and llvm_gcov_init
    # references, so the test fails only in this instrumented build and says nothing here. It
    # still runs, un-instrumented, in the normal Host job (host.yml). Exclude only that test.
    ctest --test-dir "$build" --output-on-failure --output-junit "$build/ctest-junit.xml" \
        -E '^Ssh\.cli_entry_symbols$'
    # The framework host tests are a CMake project of their own (tests/framework/host); its
    # CRUX_HOST_COVERAGE option adds --coverage, built by the same compiler as the Host tree.
    rm -rf "$framework_build"
    cmake -S "$repo/tests/framework/host" -B "$framework_build" -G Ninja -DCMAKE_BUILD_TYPE=Debug \
        -DWORKLOAD_SANITIZE=OFF -DCRUX_HOST_COVERAGE=ON
    cmake --build "$framework_build"
    ctest --test-dir "$framework_build" --output-on-failure --output-junit "$framework_build/ctest-junit.xml"
    exit 0
fi

if [[ "$mode" == gate ]]; then
    python3 "$repo/scripts/coverage-summary.py" --fail-under-line "$floor" \
        --area components --area framework "$out/coverage.json" "$out/framework/coverage.json"
    exit 0
fi

# Component sources only: tests, the fetched test library and Zephyr or kernel code are out.
# CMake's compiler-identification probes (CMakeFiles/<version>/CompilerId*) are built with
# --coverage too, and gcovr finds no working directory in which gcov can read their notes
# (no_working_dir_found), so it stops before it writes a report. They hold no component code:
# skip those directories instead of ignoring errors.
mkdir -p "$out"
cd "$repo"
gcovr -r "$repo" --gcov-executable "$gcov_tool" --gcov-object-directory "$build" \
    --filter 'components/' --exclude '.*/tests?/.*' \
    --exclude-directories '.*/CMakeFiles/[0-9][0-9.]*/CompilerId[A-Za-z]*' \
    --exclude-unreachable-branches --exclude-throw-branches \
    --merge-mode-functions separate \
    --gcov-ignore-parse-errors=negative_hits.warn_once_per_file \
    --gcov-ignore-parse-errors=suspicious_hits.warn_once_per_file \
    --json "$out/coverage.json" --html-details "$out/index.html" --txt "$out/coverage.txt" \
    "$build"
# The framework sources that its host tests build, from their own tree, with the same settings.
mkdir -p "$out/framework"
gcovr -r "$repo" --gcov-executable "$gcov_tool" --gcov-object-directory "$framework_build" \
    --filter 'framework/src/' \
    --exclude-directories '.*/CMakeFiles/[0-9][0-9.]*/CompilerId[A-Za-z]*' \
    --exclude-unreachable-branches --exclude-throw-branches \
    --merge-mode-functions separate \
    --gcov-ignore-parse-errors=negative_hits.warn_once_per_file \
    --gcov-ignore-parse-errors=suspicious_hits.warn_once_per_file \
    --json "$out/framework/coverage.json" --txt "$out/framework/coverage.txt" \
    "$framework_build"
python3 "$repo/scripts/coverage-summary.py" --title "Host (CTest, debug build)" \
    "$out/coverage.json" "$out/framework/coverage.json" > "$out/summary.md"
