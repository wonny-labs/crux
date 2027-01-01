#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The remote syslog output with wolfSSL against TLS servers on this computer (tests/logging/syslog_tls), on
# native_sim. Default CI does not run it, because default CI does not build the wolf libraries; the
# manual wolf suites job does (scripts/ci/wolf-suites.sh).
#
# It needs a west workspace with the crux-secure-management group (docs/dependency-review-wolfssl-5.9.6.md)
# and the Python package cryptography. CRUX_WORKSPACE names the workspace (default: the directory above this
# repository), and WOLFSSL_DIR the wolfSSL module (default: its place in the workspace).
set -euo pipefail
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
workspace="${CRUX_WORKSPACE:-$(dirname "$repo")}"
wolfssl="${WOLFSSL_DIR:-$workspace/modules/crypto/wolfssl}"
suite="$repo/tests/logging/syslog_tls"
build="$repo/build/zephyr/syslog-tls"
export ZEPHYR_BASE="${ZEPHYR_BASE:-$workspace/zephyr}"
if [[ ! -f "$wolfssl/zephyr/module.yml" ]]; then
    printf 'test-syslog-tls: no wolfSSL module at %s\n' "$wolfssl" >&2
    exit 2
fi
mkdir -p "$build"
# The keys are for this run only.
keys="$(mktemp -d)"
server=
trap '[[ -z "$server" ]] || kill "$server" 2>/dev/null; rm -rf "$keys"' EXIT
python3 "$suite/server.py" certificates "$keys"
build_suite() {
    cmake -GNinja -S "$suite" -B "$build/$1" -DBOARD=native_sim/native/64 -DZEPHYR_MODULES="$repo;$wolfssl" \
        -DTEST_CERTIFICATES="$keys" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON "${@:2}"
    cmake --build "$build/$1"
}
build_suite build
python3 "$suite/server.py" serve "$keys" >"$build/server.log" 2>&1 &
server=$!
for _ in $(seq 50); do
    if grep -q '^ready$' "$build/server.log"; then break; fi
    sleep 0.1
done
grep -q '^ready$' "$build/server.log"
timeout 300 "$build/build/zephyr/zephyr.exe" | tee "$build/client.log"
grep -q 'PROJECT EXECUTION SUCCESSFUL' "$build/client.log"

# What the servers got: a message on each of the 26 accepted connections.
expect() {
    if ! grep -Eq "$1" "$build/server.log"; then
        printf 'test-syslog-tls: the servers did not see: %s\n' "$1" >&2
        exit 1
    fi
}
for number in $(seq 26); do
    expect "message <134>1 [0-9T:.-]+Z 127\.0\.0\.1 syslog_tls_test - - \[timeQuality .*\[meta .*\] accepted $number\$"
done
expect '^7101 message .* accepted 1$'
expect '^7102 message .* accepted 2$'
expect '^7101 connected TLSv1\.3 name=None$'
expect '^7102 connected TLSv1\.2 name=a\.name\.that\.is\.only\.sent$'
expect '^7101 connected TLSv1\.3 name=syslog\.example\.com$'
expect '^7108 closes$'
# The only cipher suite of this server is the one that RFC 9662 section 4 asks for.
expect '^7113 connected TLSv1\.2 name=syslog\.example\.com$'
expect '^7108 message .* into the closed connection$'
expect '^7101 message .* waits for buffers$'
expect '^710[1-6] ended with 0 bytes left$'
# The option brings the AES code whose timing does not depend on the key (the dependency review, section 7).
if ! grep -q '^CONFIG_WOLFSSL_AES_CONSTANT_TIME=y$' "$build/build/zephyr/.config"; then
    printf 'test-syslog-tls: the image has no constant-time AES\n' >&2
    exit 1
fi

# By default wolfSSL can use RSA keys of 2048, 3072 and 4096 bits only, so it cannot use the weak keys of the suite.
# With WOLFSSL_SP_MATH_ALL it can use every size, and only the limits that the output sets refuse them.
build_suite any-rsa-size -DEXTRA_CFLAGS=-DWOLFSSL_SP_MATH_ALL=
rsa=syslog_tls::test_e_a_server_can_have_an_rsa_certificate
rsa+=,syslog_tls::test_e_an_rsa_key_of_the_server_needs_2048_bits
rsa+=,syslog_tls::test_e_an_rsa_key_of_an_authority_needs_2048_bits
timeout 60 "$build/any-rsa-size/zephyr/zephyr.exe" -test="$rsa" | tee "$build/any-rsa-size.log"
grep -q 'PROJECT EXECUTION SUCCESSFUL' "$build/any-rsa-size.log"
if [[ "$(grep -c '^ PASS - test_e_' "$build/any-rsa-size.log")" != 3 ]]; then
    printf 'test-syslog-tls: not all RSA tests ran\n' >&2
    exit 1
fi
printf 'test-syslog-tls: passed\n'
