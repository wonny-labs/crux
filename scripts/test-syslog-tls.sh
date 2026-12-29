#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# The remote syslog output with wolfSSL against TLS servers on this computer (tests/logging/syslog_tls), on
# native_sim. CI does not run it, because CI does not build the wolf libraries.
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
cmake -GNinja -S "$suite" -B "$build/build" -DBOARD=native_sim/native/64 \
    -DZEPHYR_MODULES="$repo;$wolfssl" -DTEST_CERTIFICATES="$keys" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build "$build/build"
python3 "$suite/server.py" serve "$keys" >"$build/server.log" 2>&1 &
server=$!
for _ in $(seq 50); do
    if grep -q '^ready$' "$build/server.log"; then break; fi
    sleep 0.1
done
grep -q '^ready$' "$build/server.log"
timeout 300 "$build/build/zephyr/zephyr.exe" | tee "$build/client.log"
grep -q 'PROJECT EXECUTION SUCCESSFUL' "$build/client.log"

# What the servers got: a message on each of the 14 accepted connections.
expect() {
    if ! grep -Eq "$1" "$build/server.log"; then
        printf 'test-syslog-tls: the servers did not see: %s\n' "$1" >&2
        exit 1
    fi
}
for number in $(seq 14); do
    expect "message <134>1 [0-9T:.-]+Z 127\.0\.0\.1 syslog_tls_test - - \[timeQuality .*\[meta .*\] accepted $number\$"
done
expect '^7101 message .* accepted 1$'
expect '^7102 message .* accepted 2$'
expect '^7101 connected TLSv1\.3 name=None$'
expect '^7102 connected TLSv1\.2 name=a\.name\.that\.is\.only\.sent$'
expect '^7101 connected TLSv1\.3 name=syslog\.example\.com$'
expect '^7108 closes$'
expect '^7108 message .* into the closed connection$'
expect '^7101 message .* waits for buffers$'
expect '^710[1-6] ended with 0 bytes left$'
# The option brings the AES code whose timing does not depend on the key (the dependency review, section 7).
if ! grep -q '^CONFIG_WOLFSSL_AES_CONSTANT_TIME=y$' "$build/build/zephyr/.config"; then
    printf 'test-syslog-tls: the image has no constant-time AES\n' >&2
    exit 1
fi
printf 'test-syslog-tls: passed\n'
