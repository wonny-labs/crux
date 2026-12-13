#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Jenkins pre-check: reports whether this agent reaches what a Crux build needs, before a build
# fails on it. The Checkout stage of the root Jenkinsfile runs it; run it by hand on a new agent.
#
#   scripts/ci/jenkins/pre-check.sh
#
# Each target is checked and printed as ok, FAIL, warn or skip. A required target that is not ok
# fails the script (exit 1); any other target only warns. Exit 2 is a usage error.
# Settings, all optional (docs/ci.md#pre-check):
#   CRUX_PRECHECK_GITHUB_URL     default https://github.com
#   CRUX_PRECHECK_RELEASES_URL   default a GitHub release download (the Zephyr SDK checksums); its
#                                first byte is fetched through the redirect to the download host
#   CRUX_PRECHECK_BITBUCKET_URL  default https://bitbucket.org
#   CRUX_PRECHECK_PYPI_URL       default https://pypi.org/simple/
#   CRUX_PRECHECK_REGISTRY_URL   default https://mcr.microsoft.com/v2/ (the base image registry)
#   CRUX_PRECHECK_SCANNER_URL    default https://binaries.sonarsource.com/ (the CI image's scanner)
#   CRUX_PRECHECK_SONAR_URL      default https://sonarcloud.io
#   CRUX_PRECHECK_CA_FILE        your organisation's root CA as PEM; checked when set
#   CRUX_PRECHECK_DISK_PATH      default the current folder
#   CRUX_PRECHECK_MIN_DISK_GIB   default 50
#   CRUX_PRECHECK_TIMEOUT        seconds per host, default 15
#   CRUX_PRECHECK_REQUIRED       default "github releases pypi registry scanner docker disk ca"
# A URL set to the empty string skips that target. It prints host names only, never a URL's user
# name, password, path or the proxy settings.
set -uo pipefail

doc=docs/ci.md#pre-check
if [[ $# -gt 0 ]]; then
    if [[ "$1" == -h || "$1" == --help ]]; then
        sed -n '3,25p' "$0" | sed 's/^# \{0,1\}//'
        exit 0
    fi
    printf 'Usage: %s [--help]. See %s.\n' "$0" "$doc" >&2
    exit 2
fi

required=" ${CRUX_PRECHECK_REQUIRED-github releases pypi registry scanner docker disk ca} "
timeout=${CRUX_PRECHECK_TIMEOUT:-15}
min_gib=${CRUX_PRECHECK_MIN_DISK_GIB:-50}
disk_path=${CRUX_PRECHECK_DISK_PATH:-$PWD}
for number in "$timeout" "$min_gib"; do
    if [[ ! "$number" =~ ^[0-9]+$ ]]; then
        printf 'error: CRUX_PRECHECK_TIMEOUT and CRUX_PRECHECK_MIN_DISK_GIB must be whole numbers. See %s.\n' "$doc" >&2
        exit 2
    fi
done

failed=()
errors=()
ca_problem=""

is_required() { [[ "$required" == *" $1 "* ]]; }

# report NAME OK|BAD DETAIL [ACTION]
report() {
    local name=$1 good=$2 detail=$3 action=${4:-} status
    if [[ "$good" == ok ]]; then
        status=ok
    elif [[ "$good" == skip ]] && ! is_required "$name"; then
        status=skip
    elif is_required "$name"; then
        status=FAIL
        failed+=("$name")
        errors+=("error: $name: $detail. $action See $doc.")
    else
        status=warn
    fi
    printf '  %-10s %-5s %s\n' "$name" "$status" "$detail"
}

host_of() {
    local rest=${1#*://}
    rest=${rest%%/*}
    rest=${rest##*@}
    printf '%s' "$rest"
}

# check_url NAME URL VARIABLE [download]
# Without download, any HTTP 2xx, 3xx or 401 answer counts. With download, curl follows redirects and
# fetches the first byte, as a build's download does, and only 2xx counts; the line names the host
# that answered last, because a GitHub release download is redirected to another host.
check_url() {
    local name=$1 url=$2 variable=$3 mode=${4:-} host code status out reachable
    if [[ -z "$url" ]]; then
        report "$name" skip "not configured ($variable is empty)" "Set $variable."
        return
    fi
    host=$(host_of "$url")
    if [[ "$mode" == download ]]; then
        out=$(curl -sS -L -r 0-0 -o /dev/null --max-time "$timeout" -w '%{http_code} %{url_effective}' "$url" 2>/dev/null)
        status=$?
        code=${out%% *}
        if [[ "$out" == *" "?* ]]; then
            host=$(host_of "${out#* }")
        fi
        [[ "$code" == 2?? ]] && reachable=yes || reachable=no
    else
        code=$(curl -sS -o /dev/null --max-time "$timeout" -w '%{http_code}' "$url" 2>/dev/null)
        status=$?
        [[ "$code" == 2?? || "$code" == 3?? || "$code" == 401 ]] && reachable=yes || reachable=no
    fi
    case "$status" in
        0)
            if [[ "$reachable" == yes ]]; then
                report "$name" ok "$host answered HTTP $code"
            elif [[ "$code" == 407 ]]; then
                report "$name" bad "$host: the proxy asks for authentication (HTTP 407)" "Give the agent proxy credentials."
            else
                report "$name" bad "$host answered HTTP $code; a proxy or firewall may block it" "Allow $host for this agent, or set $variable to your mirror."
            fi
            ;;
        5) report "$name" bad "cannot resolve the proxy for $host" "Check the agent's HTTPS_PROXY setting." ;;
        6) report "$name" bad "cannot resolve $host" "Check DNS on the agent, or set $variable to your mirror." ;;
        7) report "$name" bad "cannot connect to $host" "Allow $host for this agent, or set $variable to your mirror." ;;
        28) report "$name" bad "no answer from $host within ${timeout}s" "Allow $host for this agent, or raise CRUX_PRECHECK_TIMEOUT." ;;
        35) report "$name" bad "TLS handshake with $host failed" "Allow TLS to $host for this agent." ;;
        60 | 77)
            ca_problem="$host"
            report "$name" bad "the certificate of $host is not trusted" "Add your organisation's root CA to the agent's trust store."
            ;;
        *) report "$name" bad "cannot reach $host (curl exit $status)" "Allow $host for this agent, or set $variable to your mirror." ;;
    esac
}

printf 'Crux CI pre-check on %s (%s)\n' "$(uname -n)" "$doc"
if [[ -n "${HTTPS_PROXY:-${https_proxy:-}}" ]]; then
    printf '  proxy      HTTPS proxy is set\n'
else
    printf '  proxy      no HTTPS proxy is set\n'
fi

if ! command -v curl >/dev/null 2>&1; then
    for name in github releases bitbucket pypi registry scanner sonarcloud; do
        report "$name" bad "curl is missing on the agent" "Install curl on the agent."
    done
else
    check_url github "${CRUX_PRECHECK_GITHUB_URL-https://github.com}" CRUX_PRECHECK_GITHUB_URL
    # Any release asset reaches the same download host; this is the first one a Zephyr job fetches.
    check_url releases "${CRUX_PRECHECK_RELEASES_URL-https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v1.0.1/sha256.sum}" \
        CRUX_PRECHECK_RELEASES_URL download
    check_url bitbucket "${CRUX_PRECHECK_BITBUCKET_URL-https://bitbucket.org}" CRUX_PRECHECK_BITBUCKET_URL
    check_url pypi "${CRUX_PRECHECK_PYPI_URL-https://pypi.org/simple/}" CRUX_PRECHECK_PYPI_URL
    check_url registry "${CRUX_PRECHECK_REGISTRY_URL-https://mcr.microsoft.com/v2/}" CRUX_PRECHECK_REGISTRY_URL
    check_url scanner "${CRUX_PRECHECK_SCANNER_URL-https://binaries.sonarsource.com/}" CRUX_PRECHECK_SCANNER_URL
    check_url sonarcloud "${CRUX_PRECHECK_SONAR_URL-https://sonarcloud.io}" CRUX_PRECHECK_SONAR_URL
fi

if ! command -v docker >/dev/null 2>&1; then
    report docker bad "docker is missing on the agent" "Install Docker Engine on the agent."
elif ! version=$(docker info --format '{{.ServerVersion}}' 2>/dev/null); then
    report docker bad "the Docker daemon does not answer this user" "Start Docker, or add the agent's user to the docker group."
elif ! docker buildx version >/dev/null 2>&1; then
    report docker bad "Docker $version has no BuildKit (buildx); the Dockerfile needs RUN --mount" "Install the Docker buildx plugin."
else
    report docker ok "Docker $version with BuildKit (buildx)"
fi

if ! available_kib=$(df -Pk "$disk_path" 2>/dev/null | awk 'NR == 2 { print $4 }') || [[ ! "$available_kib" =~ ^[0-9]+$ ]]; then
    report disk bad "cannot read the free space of $disk_path" "Set CRUX_PRECHECK_DISK_PATH to the agent's workspace folder."
else
    available_gib=$((available_kib / 1024 / 1024))
    if ((available_gib < min_gib)); then
        report disk bad "$available_gib GiB free in $disk_path, below $min_gib GiB" "Free space on the agent, or set CRUX_PRECHECK_MIN_DISK_GIB."
    else
        report disk ok "$available_gib GiB free in $disk_path (minimum $min_gib GiB)"
    fi
fi

ca_file=${CRUX_PRECHECK_CA_FILE:-}
if [[ -n "$ca_file" && ! -r "$ca_file" ]]; then
    report ca bad "the CA file in CRUX_PRECHECK_CA_FILE cannot be read" "Point CRUX_PRECHECK_CA_FILE at the CA file."
elif [[ -n "$ca_file" ]] && ! grep -q -- '-----BEGIN CERTIFICATE-----' "$ca_file"; then
    report ca bad "the CA file in CRUX_PRECHECK_CA_FILE holds no PEM certificate" "Convert the CA to PEM."
elif [[ -n "$ca_problem" ]]; then
    report ca bad "the agent does not trust the certificate of $ca_problem" "Add your organisation's root CA to the agent's trust store."
elif [[ -n "$ca_file" ]]; then
    report ca ok "the agent trusts every host it reached; the CA file holds $(grep -c -- '-----BEGIN CERTIFICATE-----' "$ca_file") certificate(s)"
else
    report ca ok "the agent trusts every host it reached; no CA file given"
fi

if ((${#failed[@]})); then
    printf '%s\n' "${errors[@]}" >&2
    printf 'Pre-check failed: %s.\n' "${failed[*]}" >&2
    exit 1
fi
printf 'Pre-check passed.\n'
