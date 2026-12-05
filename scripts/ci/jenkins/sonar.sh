#!/usr/bin/env bash
# Jenkins only: Host coverage and the SonarCloud analysis of the first-party C code, in the Code
# Analysis stage of the root Jenkinsfile. It runs in the CI image (docs/ci.md#sonarcloud).
#
#   scripts/ci/jenkins/sonar.sh
#
# 1. Runs the coverage-host job of scripts/ci/checks.toml with tier nightly through run-job.sh,
#    without the SonarCloud token in its environment. The job's last check is the coverage gate,
#    which blocks in the coverage-host stage of Build and Test. Here a job failure after the report
#    exists keeps the analysis: the script sends it and fails at the end with the job's status.
# 2. Converts its gcovr JSON report to SonarQube's generic coverage format. The compilation
#    database of the same build, with that of the configured (not built) framework host tests
#    added, is passed to the scanner: SonarCloud analyses only the files that are both in it and in
#    the scope of sonar-project.properties.
# 3. Stops with an error when SonarCloud is not configured: Host coverage ran, no analysis was sent.
# 4. Runs the SonarScanner CLI of the CI image (.devcontainer/Dockerfile pins and checks it).
# 5. Gate mode scanner: the scanner waits for the quality gate (sonar.qualitygate.wait). Exit
#    status 0 writes OK to build/ci/sonar/quality-gate.txt for the Quality Gate stage; a failure
#    after the upload writes NOT_PASSED (the gate failed or its wait timed out). Gate mode
#    webhook: the Quality Gate stage asks Jenkins' SonarQube plugin instead.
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
#   CRUX_SONAR_SCANNER           the scanner command, default sonar-scanner of the CI image
# Only tests change CRUX_SONAR_COVERAGE (the coverage command).
set -euo pipefail
doc=docs/ci.md#sonarcloud
if [[ $# -ne 0 ]]; then
    printf 'Usage: %s (settings come from the environment). See %s.\n' "$0" "$doc" >&2
    exit 2
fi
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
cd "$repo"
export CRUX_WORKSPACE=${CRUX_WORKSPACE:-$(dirname "$repo")}
gate_mode=${CRUX_SONAR_GATE_MODE:-scanner}
gate_timeout=${CRUX_SONAR_GATE_TIMEOUT:-300}
scanner=${CRUX_SONAR_SCANNER:-sonar-scanner}
database=build/coverage/host/compile_commands.json
out=build/ci/sonar
work=build/sonar-work

fail() {
    printf 'error: %s See %s.\n' "$1" "$doc" >&2
    exit "${2:-1}"
}
case "$gate_mode" in scanner | webhook) ;; *) fail "CRUX_SONAR_GATE_MODE is $gate_mode; set it to scanner or webhook." 2 ;; esac
[[ "$gate_timeout" =~ ^[1-9][0-9]*$ ]] || fail "CRUX_SONAR_GATE_TIMEOUT is $gate_timeout; set it to a number of seconds." 2

rm -rf "$out" "$work"
mkdir -p "$out"

# 1-2. Host coverage, without the token, and its report in SonarQube's format.
coverage=${CRUX_SONAR_COVERAGE:-scripts/ci/jenkins/run-job.sh coverage-host}
coverage_status=0
# shellcheck disable=SC2086 # the command and its argument are separate words
env -u SONAR_TOKEN -u SONARQUBE_SCANNER_PARAMS TIER=nightly $coverage || coverage_status=$?
report=build/coverage/host/report/coverage.json
[[ -f "$report" ]] || fail "the Host coverage report $report is missing. Read build/ci/logs/coverage-host/coverage-host-report.log."
export PATH="$CRUX_WORKSPACE/.crux-tools/bin:$PATH"
# The framework report of the same job (coverage-host.sh), when it exists; the coverage gate fails
# when the framework was not measured.
tracefiles=(--json-add-tracefile "$report")
framework_report=build/coverage/host/report/framework/coverage.json
[[ ! -f "$framework_report" ]] || tracefiles+=(--json-add-tracefile "$framework_report")
gcovr -r "$repo" "${tracefiles[@]}" --sonarqube "$out/coverage.xml" ||
    fail "gcovr could not convert the Host coverage report. Read its output above."
[[ -f "$database" ]] || fail "the compilation database $database is missing. Read build/ci/logs/coverage-host/coverage-host-run.log."

# 2b. The framework sources. The scanner reads one compilation database, so the framework host
#     tests are configured (not built) for theirs, which is added to the one of the coverage build.
framework_build=build/sonar-framework
rm -rf "$framework_build"
cmake -S tests/framework/host -B "$framework_build" -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
    -DWORKLOAD_SANITIZE=OFF >"$out/framework-configure.log" 2>&1 ||
    fail "the configure of tests/framework/host failed. Read $out/framework-configure.log."
python3 - "$database" "$framework_build/compile_commands.json" "$out/compile_commands.json" <<'PY' ||
import json, sys
entries = []
for path in sys.argv[1:-1]:
    with open(path) as source:
        entries += json.load(source)
with open(sys.argv[-1], "w") as target:
    json.dump(entries, target, indent=1)
PY
    fail "the compilation databases could not be merged. Read the Python error above."
database="$out/compile_commands.json"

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

# 4. The scanner of the CI image.
command -v "$scanner" >/dev/null 2>&1 ||
    fail "the CI image lacks $scanner. Rebuild it from the current .devcontainer/Dockerfile."

args=(
    "-Dsonar.organization=$CRUX_SONAR_ORGANIZATION"
    "-Dsonar.projectKey=$CRUX_SONAR_PROJECT_KEY"
    "-Dsonar.projectVersion=$version"
    "-Dsonar.cfamily.compile-commands=$database"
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
    # The analysis reached the server; the scanner failed while it waited for the gate.
    printf 'NOT_PASSED\n' >"$out/quality-gate.txt"
    printf 'warning: the analysis was sent, and the scanner then failed with exit status %s: the quality gate failed or its wait timed out. The Quality Gate stage fails on it. Open %s. See %s.\n' \
        "$status" "${dashboard:-the analysis in SonarCloud}" "$doc" >&2
else
    fail "the SonarCloud analysis failed. Read the scanner output above."
fi

# 6. A coverage-host failure after its report: a Host test or the coverage gate. The analysis above
# used the report; the stage still fails with the job's status.
if ((coverage_status != 0)); then
    fail "the coverage-host job failed with exit status $coverage_status after its report (a Host test or the coverage gate). The analysis was sent. Read build/ci/logs/coverage-host/." "$coverage_status"
fi
