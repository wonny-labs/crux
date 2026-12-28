#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Commands that modules register at build time with CRUX_CLI_MODULE(), and the build's list and check of them, on
# native_sim with the Mbed profile. No hardware.
#
#   tests/native/cli_console/modules/run.sh
#
# 1. The list of the image, zephyr/crux_cli_commands.tsv, is the expected one, and the build log shows it. The
#    commands run at the console. The record and the handlers are in the image.
# 2. The same with CONFIG_PUMP_CLI=n: the module stays, and its commands are in neither.
# 3. A record that is compiled and is no part of the image is accepted.
# 4. The build refuses each wrong image of CMakeLists.txt, and leaves no list.
#
# tests/native/cli_console/run.sh runs this.
set -euo pipefail

if [[ "$(uname -s)" != Linux ]]; then
    printf 'Run this script in the Linux Dev Container image.\n' >&2
    exit 2
fi

fixture="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$fixture/../../../.." && pwd)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
out="${CRUX_CONSOLE_OUTPUT:-$repo/build/cli-console}/modules"
jobs="${CRUX_CONSOLE_JOBS:-4}"
board=native_sim/native/64
profile="-DEXTRA_CONF_FILE=$repo/tests/native/tls_offload_probe/mbed.conf;$repo/tests/native/management_composition/profile-psa.conf;$repo/tests/native/management_composition/mbed-threading.conf"
export ZEPHYR_TOOLCHAIN_VARIANT="${ZEPHYR_TOOLCHAIN_VARIANT:-host}"
build="$out/image"
list="$build/zephyr/crux_cli_commands.tsv"

fail() {
    printf 'FAIL: %s\n' "$*" >&2
    exit 1
}

# The images differ in a few files, so one build folder serves all of them.
build_image() { # name, value of CRUX_TEST_CLI_MODULES, value of CONFIG_PUMP_CLI
    (cd "$workspace" && west build -p never -b "$board" -d "$build" -o="-j$jobs" "$fixture" -- \
        "$profile" "-DCRUX_TEST_CLI_MODULES=$2" "-DCONFIG_PUMP_CLI=$3") > "$out/$1-build.log" 2>&1
}

# The names of the built-in commands, in the order of the source.
builtins="$(sed -n '/^const crux_cli_command_t crux_cli_builtin_commands\[\] = {$/,/^};$/s/^ *CRUX_CLI_COMMAND("\([^"]*\)",.*/\1/p' \
    "$repo/components/cli/src/cli_commands.c")"
[[ "$builtins" == help* ]] || fail 'cannot read the built-in commands of cli_commands.c'

accept() { # name, value of CRUX_TEST_CLI_MODULES, value of CONFIG_PUMP_CLI, expected lines after the built-ins
    build_image "$1" "$2" "$3" || { tail -40 "$out/$1-build.log" >&2; fail "the image '$1' failed to build"; }
    grep -v $'^-\t' "$list" > "$out/$1-list.tsv" || true
    printf 'module\tcommand\taccess\tpermission\tchannels\tflags\tmin_args\tmax_args\n%b' "$4" > "$out/$1-expected.tsv"
    cmp "$out/$1-expected.tsv" "$out/$1-list.tsv" || fail "the list of the image '$1' differs from the expected one"
    [[ "$(sed -n $'s/^-\t\\([^\t]*\\)\t.*/\\1/p' "$list")" == "$builtins" ]] ||
        fail "the list of the image '$1' has other built-in commands than the source"
    for line in $'-\thelp\tsession\t-\tserial\tforced-change-ok\t0\t2' \
        $'-\tlogout\tsession\t-\tserial\tforced-change-ok\t0\t0' \
        $'-\tpasswd\tsession\t-\tserial\tinteractive,forced-change-ok\t0\t0' \
        $'-\taccount list\tpermission\taccess.manage\tserial\t-\t0\t0'; do
        grep -qxF -- "$line" "$list" || fail "the list of the image '$1' does not have: $line"
    done
    while IFS= read -r line; do
        grep -qxF -- "$line" "$out/$1-build.log" || fail "the build log of '$1' does not show: $line"
    done < "$list"
}

run_image() { # name
    rm -f "$out/disk.bin"
    timeout -k 10 "${CRUX_CONSOLE_RUN_TIMEOUT:-300}" "$build/zephyr/zephyr.exe" --flash="$out/disk.bin" --seed=7 \
        > "$out/$1-run.log" 2>&1 ||
        { tail -40 "$out/$1-run.log" >&2; fail "the image '$1' failed to run, or ran past its time limit"; }
    grep -q 'PROJECT EXECUTION SUCCESSFUL' "$out/$1-run.log" || fail "the image '$1' did not report success"
    grep -q 'pass = 2, fail = 0' "$out/$1-run.log" || fail "the image '$1' did not pass its two cases"
}

refuse() { # value of CRUX_TEST_CLI_MODULES, expected text
    if build_image "$1" "$1" y; then
        fail "the image '$1' was accepted, and it must not be"
    fi
    grep -qE "$2" "$out/$1-build.log" || { tail -40 "$out/$1-build.log" >&2; fail "'$1' failed for another reason"; }
    [[ ! -e "$list" ]] || fail "the refused image '$1' left a list"
}

rm -rf "$out"
mkdir -p "$out"
# This environment has Zephyr's Python requirements and a compiler that links ELF files, so no missing tool may
# skip a test. Only the one that links LLVM bitcode skips with clang, and another covers its record.
CRUX_REQUIRE_CLI_IMAGES=1 python3 -m unittest discover -s "$repo/tests/build" -p test_cli_commands.py ||
    fail 'the tests of the command check'
CRUX_REQUIRE_CLI_IMAGES=1 python3 -m unittest discover -s "$repo/tests/framework/tooling" \
    -p test_framework_command_check.py || fail "the tests of the framework's command check"
fan='fan\tfan show\tpermission\tapp.read\tserial\t-\t0\t0\n'
pump='pump\tpump show\tpermission\tapp.read\tserial\t-\t0\t0\npump\tpump stop\tpermission\tapp.write\tserial\t-\t0\t0\n'

accept good '' y "$fan$pump"
run_image good
symbols="$(nm "$build/zephyr/zephyr.exe")"
for entry in crux_cli_module_fan crux_cli_module_pump pump_commands pump_show pump_set_speed; do
    grep -qE " [A-Za-z] ${entry}\$" <<< "$symbols" || fail "the image does not define $entry"
done
printf 'ok: the records of the image register their commands, and the list and the build log show them\n'

accept unlinked unlinked y "$fan$pump"
printf 'ok: a record that is compiled and is no part of the image is accepted and not listed\n'

accept left-out '' n "$fan"
run_image left-out
symbols="$(nm "$build/zephyr/zephyr.exe")"
grep -qE ' [A-Za-z] pump_set_speed$' <<< "$symbols" || fail 'the pump module left the image with its commands'
for entry in crux_cli_module_pump pump_commands pump_show pump_stop; do
    ! grep -qE " [A-Za-z] ${entry}\$" <<< "$symbols" || fail "the image without the pump commands defines $entry"
done
printf 'ok: CONFIG_PUMP_CLI=n leaves the commands out and keeps the module\n'

refuse clash "command 'help' of module clash clashes with the built-in command 'help'"
refuse reserved 'module crux_product .*reserved'
refuse plain 'module valve .*not in the image'
refuse late 'module valve .*not in the image'
# This one stops at the link, so it comes last: no check runs that would remove the list of the image before it.
build_image good '' y || fail 'the good image failed to build again'
if build_image duplicate duplicate y; then
    fail 'two records with one id were linked'
fi
grep -qE 'multiple definition of .crux_cli_module_pump' "$out/duplicate-build.log" ||
    { tail -40 "$out/duplicate-build.log" >&2; fail "'duplicate' failed for another reason"; }
printf 'ok: a clash, a reserved id, two kinds of lost record and a second record with one id are refused\n'
