#!/usr/bin/env bash
# Jenkins only: Host coverage and the SonarCloud analysis of the first-party C code, in the Code
# Analysis stage of the root Jenkinsfile. It runs in the CI image (docs/ci.md#sonarcloud).
#
#   scripts/ci/jenkins/sonar.sh
#
# 1. Runs the coverage-host job of scripts/ci/checks.toml with tier nightly through run-job.sh.
# 2. Converts its gcovr JSON report to SonarQube's generic coverage format, and writes the
#    compilation database of the repository's files from the same build.
# 3. Stops with an error when SonarCloud is not configured: Host coverage ran, no analysis was sent.
# 4. Runs the SonarScanner CLI (pinned version, SHA-256 checked) with sonar-project.properties.
# 5. Gate mode scanner: the scanner waits for the quality gate, and the status (OK or FAILED) goes
#    to build/ci/sonar/quality-gate.txt for the Quality Gate stage. Gate mode webhook: the Quality
#    Gate stage asks Jenkins' SonarQube plugin instead.
#
# Settings (environment variables):
#   SONAR_TOKEN                  the analysis token (gate mode scanner), from a Jenkins secret text
#                                credential; the scanner reads it from the environment
#   CRUX_SONAR_ORGANIZATION      the SonarCloud organisation key
#   CRUX_SONAR_PROJECT_KEY       the SonarCloud project key
#   CRUX_SONAR_HOST_URL          default https://sonarcloud.io (gate mode scanner)
#   CRUX_SONAR_PROJECT_VERSION   default the version in components/base/include/crux/version.h
#   CRUX_SONAR_GATE_MODE         scanner (default) or webhook
#   CRUX_SONAR_GATE_TIMEOUT      seconds the scanner waits for the gate, default 300
#   CRUX_SONAR_SCANNER           a sonar-scanner command to use instead of the pinned download
#   CRUX_SONAR_SCANNER_URL       a mirror of the pinned scanner archive (the same file)
# Only tests change these: CRUX_SONAR_COVERAGE (the coverage command), CRUX_SONAR_SCANNER_SHA256.
set -euo pipefail
doc=docs/ci.md#sonarcloud
if [[ $# -ne 0 ]]; then
    printf 'Usage: %s (settings come from the environment). See %s.\n' "$0" "$doc" >&2
    exit 2
fi
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
cd "$repo"
export CRUX_WORKSPACE=${CRUX_WORKSPACE:-$(dirname "$repo")}
cache=${CRUX_CACHE_DIR:-$CRUX_WORKSPACE/.crux-cache}
gate_mode=${CRUX_SONAR_GATE_MODE:-scanner}
gate_timeout=${CRUX_SONAR_GATE_TIMEOUT:-300}
scanner_version=8.4.0.16527
scanner_sha256=${CRUX_SONAR_SCANNER_SHA256:-2a28f118e2e9375dfd36eb27b803e1d37f93daba4db068aca6eef9853041bb24}
scanner_name=sonar-scanner-$scanner_version-linux-x64
scanner_url=${CRUX_SONAR_SCANNER_URL:-https://binaries.sonarsource.com/Distribution/sonar-scanner-cli/sonar-scanner-cli-$scanner_version-linux-x64.zip}
out=build/ci/sonar
work=build/sonar-work

fail() {
    printf 'error: %s See %s.\n' "$1" "$doc" >&2
    exit "${2:-1}"
}
case "$gate_mode" in scanner | webhook) ;; *) fail "CRUX_SONAR_GATE_MODE is $gate_mode; set it to scanner or webhook." 2 ;; esac
[[ "$gate_timeout" =~ ^[1-9][0-9]*$ ]] || fail "CRUX_SONAR_GATE_TIMEOUT is $gate_timeout; set it to a number of seconds." 2

sha256() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | cut -d' ' -f1
    else
        shasum -a 256 "$1" | cut -d' ' -f1
    fi
}

rm -rf "$out" "$work"
mkdir -p "$out"

# 1-2. Host coverage, its report in SonarQube's format and the compilation database.
coverage=${CRUX_SONAR_COVERAGE:-scripts/ci/jenkins/run-job.sh coverage-host}
# shellcheck disable=SC2086 # the command and its argument are separate words
TIER=nightly $coverage
report=build/coverage/host/report/coverage.json
[[ -f "$report" ]] || fail "the Host coverage report $report is missing. Read build/ci/logs/coverage-host/coverage-host-report.log."
export PATH="$CRUX_WORKSPACE/.crux-tools/bin:$PATH"
gcovr -r "$repo" --json-add-tracefile "$report" --sonarqube "$out/coverage.xml" ||
    fail "gcovr could not convert the Host coverage report. Read its output above."
python3 scripts/ci/sonar_tools.py compile-db --root "$repo" --out "$out/compile_commands.json" \
    build/coverage/host/compile_commands.json

# 3. Configuration. Not configured is a failure, so the stage is never green without an analysis.
missing=()
[[ -n "${CRUX_SONAR_ORGANIZATION:-}" ]] || missing+=(CRUX_SONAR_ORGANIZATION)
[[ -n "${CRUX_SONAR_PROJECT_KEY:-}" ]] || missing+=(CRUX_SONAR_PROJECT_KEY)
if [[ "$gate_mode" == scanner ]]; then
    [[ -n "${SONAR_TOKEN:-}" ]] || missing+=("SONAR_TOKEN (CRUX_SONAR_CREDENTIALS)")
else
    [[ -n "${SONARQUBE_SCANNER_PARAMS:-}" ]] || missing+=("the Jenkins SonarQube server (CRUX_SONAR_SERVER)")
fi
if ((${#missing[@]})); then
    fail "SonarCloud is not configured, so no analysis was sent; Host coverage ran. Set ${missing[*]}."
fi
version=${CRUX_SONAR_PROJECT_VERSION:-}
if [[ -z "$version" ]]; then
    header=components/base/include/crux/version.h
    for part in MAJOR MINOR PATCH; do
        number=$(sed -n "s/^#define CRUX_VERSION_$part \([0-9][0-9]*\)$/\1/p" "$header")
        [[ -n "$number" ]] || fail "$header defines no CRUX_VERSION_$part; set CRUX_SONAR_PROJECT_VERSION."
        version="${version:+$version.}$number"
    done
fi

# 4. The scanner: the pinned archive, downloaded once into the cache and checked.
scanner=${CRUX_SONAR_SCANNER:-}
if [[ -z "$scanner" ]]; then
    scanner="$cache/sonar-scanner/$scanner_name/bin/sonar-scanner"
    if [[ ! -x "$scanner" ]]; then
        tmp=$(mktemp -d)
        trap 'rm -rf "$tmp"' EXIT
        curl -fsSL --retry 3 -o "$tmp/scanner.zip" "$scanner_url" ||
            fail "the SonarScanner CLI did not download. Run scripts/ci/jenkins/pre-check.sh, or set CRUX_SONAR_SCANNER_URL to your mirror."
        [[ "$(sha256 "$tmp/scanner.zip")" == "$scanner_sha256" ]] ||
            fail "the SonarScanner CLI archive does not match its pinned SHA-256. Check CRUX_SONAR_SCANNER_URL serves the same file."
        python3 scripts/ci/sonar_tools.py unpack "$tmp/scanner.zip" "$tmp/unpacked"
        [[ -x "$tmp/unpacked/$scanner_name/bin/sonar-scanner" ]] ||
            fail "the SonarScanner CLI archive holds no $scanner_name/bin/sonar-scanner. Check CRUX_SONAR_SCANNER_URL."
        mkdir -p "$cache/sonar-scanner"
        # Another build may have unpacked it meanwhile; keep that copy.
        [[ -x "$scanner" ]] || mv "$tmp/unpacked/$scanner_name" "$cache/sonar-scanner/"
    fi
fi

args=(
    "-Dsonar.organization=$CRUX_SONAR_ORGANIZATION"
    "-Dsonar.projectKey=$CRUX_SONAR_PROJECT_KEY"
    "-Dsonar.projectVersion=$version"
    "-Dsonar.cfamily.compile-commands=$out/compile_commands.json"
    "-Dsonar.coverageReportPaths=$out/coverage.xml"
    "-Dsonar.working.directory=$work"
)
# Pass the Branch Source variables, so the analysis does not rely on the scanner detecting the CI.
if [[ -n "${CHANGE_ID:-}" ]]; then
    args+=("-Dsonar.pullrequest.key=$CHANGE_ID" "-Dsonar.pullrequest.branch=${CHANGE_BRANCH:-}"
        "-Dsonar.pullrequest.base=${CHANGE_TARGET:-}")
elif [[ -n "${BRANCH_NAME:-}" ]]; then
    args+=("-Dsonar.branch.name=$BRANCH_NAME")
fi
if [[ "$gate_mode" == scanner ]]; then
    args+=("-Dsonar.host.url=${CRUX_SONAR_HOST_URL:-https://sonarcloud.io}"
        -Dsonar.qualitygate.wait=true "-Dsonar.qualitygate.timeout=$gate_timeout")
fi

set +e
"$scanner" "${args[@]}"
status=$?
set -e
task="$work/report-task.txt"
[[ ! -f "$task" ]] || cp "$task" "$out/report-task.txt"
dashboard=$(sed -n 's/^dashboardUrl=//p' "$out/report-task.txt" 2>/dev/null || true)

# 5. The gate status for the Quality Gate stage.
if ((status == 0)); then
    if [[ "$gate_mode" == scanner ]]; then
        printf 'OK\n' >"$out/quality-gate.txt"
    fi
    printf 'SonarCloud analysis sent%s.\n' "${dashboard:+: $dashboard}"
elif [[ "$gate_mode" == scanner && -f "$out/report-task.txt" ]]; then
    # The analysis reached the server; the wait for the gate failed or timed out.
    printf 'FAILED\n' >"$out/quality-gate.txt"
    printf 'warning: the quality gate did not pass, or its wait timed out. The Quality Gate stage fails on it. Open %s. See %s.\n' \
        "${dashboard:-the analysis in SonarCloud}" "$doc" >&2
else
    fail "the SonarCloud analysis failed. Read the scanner output above."
fi
