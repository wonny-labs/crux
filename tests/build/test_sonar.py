# SPDX-License-Identifier: Apache-2.0
"""Check the SonarCloud analysis: scripts/ci/jenkins/sonar.sh, sonar-project.properties and the
scanner in the CI image (docs/ci.md#sonarcloud).

The rules held here:

- the scope is the first-party C code of the components, with the tests as test code,
- the analysis uses compilation database mode with the database of the Host coverage build, and
  the Host coverage of the same build in SonarQube's generic format,
- Host coverage runs first, without the token; SonarCloud not configured is a failure, never a pass,
- the token reaches the scanner through the environment only, never its command line,
- a pull request build passes the pull request parameters, a branch build the branch name,
- gate mode scanner records OK on exit status 0, or NOT_PASSED when the analysis was sent and the
  scanner then failed (gate failed or its wait timed out); a failure before the upload fails,
- the scanner comes from the CI image: version and SHA-256 pinned per architecture in the ci stage
  of the Dockerfile and checked there; the developer stage, the default, has no scanner; the
  download prints its errors; a missing scanner fails before the analysis,
- failures name what failed, one action and the doc link.

The script runs in a temporary copy of the files it needs, with stubbed coverage, gcovr and
scanner commands; no build, network or SonarCloud is used.
"""
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/ci/jenkins/sonar.sh"
DOCKERFILE = REPO / ".devcontainer/Dockerfile"
DEVCONTAINER_JSON = REPO / ".devcontainer/devcontainer.json"
PROPERTIES = REPO / "sonar-project.properties"
TOKEN = "squ_test_token_value"

# Writes what the coverage-host job leaves behind.
COVERAGE = """\
#!/bin/sh
echo "coverage TIER=$TIER $*" >> "$STUB_LOG"
echo "coverage-token ${SONAR_TOKEN:+set}${SONAR_TOKEN:-unset}" >> "$STUB_LOG"
[ "${STUB_COVERAGE_RC:-0}" = 0 ] || exit "$STUB_COVERAGE_RC"
mkdir -p build/coverage/host/report
[ -n "$STUB_NO_REPORT" ] || echo '{}' > build/coverage/host/report/coverage.json
mkdir -p build/coverage/host/report/framework
[ -n "$STUB_NO_FRAMEWORK_REPORT" ] || echo '{}' > build/coverage/host/report/framework/coverage.json
cat > build/coverage/host/compile_commands.json <<EOF
[{"directory": "$PWD/build/coverage/host", "file": "$PWD/components/base/src/base.c", "command": "cc -c base.c"},
 {"directory": "$PWD/build/coverage/host", "file": "/cache/cmake/googletest-src/gtest.cc", "command": "c++ -c gtest.cc"}]
EOF
# The coverage gate is the job's last check: it fails after the report exists.
[ "${STUB_GATE_RC:-0}" = 0 ] || exit "$STUB_GATE_RC"
"""
GCOVR = """\
#!/bin/sh
echo "gcovr $*" >> "$STUB_LOG"
while [ $# -gt 0 ]; do [ "$1" = --sonarqube ] && echo '<coverage version="1"/>' > "$2"; shift; done
"""
# Configures the framework host tests: writes their compile database into the -B directory.
CMAKE = """\
#!/bin/sh
echo "cmake $*" >> "$STUB_LOG"
[ "${STUB_CMAKE_RC:-0}" = 0 ] || exit "$STUB_CMAKE_RC"
while [ $# -gt 0 ]; do [ "$1" = -B ] && out="$2"; shift; done
mkdir -p "$out"
cat > "$out/compile_commands.json" <<EOF
[{"directory": "$out", "file": "$PWD/framework/src/startup.c", "command": "cc -c startup.c"}]
EOF
"""
# Logs its arguments and whether it saw the token; writes report-task.txt when the upload "worked".
SCANNER = """\
#!/usr/bin/env python3
import os, sys
args = sys.argv[1:]
with open(os.environ["STUB_LOG"], "a") as log:
    log.write("scanner " + " ".join(args) + "\\n")
    log.write("scanner-token " + ("set" if os.environ.get("SONAR_TOKEN") else "unset") + "\\n")
work = next(a.split("=", 1)[1] for a in args if a.startswith("-Dsonar.working.directory="))
if os.environ.get("STUB_UPLOADED", "1") == "1":
    os.makedirs(work, exist_ok=True)
    with open(os.path.join(work, "report-task.txt"), "w") as task:
        task.write("ceTaskId=AX1\\ndashboardUrl=https://sonarcloud.example/dashboard?id=crux\\n")
sys.exit(int(os.environ.get("STUB_SCANNER_RC", "0")))
"""


def executable(path, text):
    path.write_text(text)
    path.chmod(path.stat().st_mode | stat.S_IEXEC)
    return path


class Sandbox:
    def __init__(self, test):
        self.tmp = tempfile.TemporaryDirectory()
        test.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.repo = root / "crux"
        for source, target in [(SCRIPT, "scripts/ci/jenkins/sonar.sh"), (PROPERTIES, "sonar-project.properties")]:
            (self.repo / target).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(source, self.repo / target)
        header = self.repo / "components/base/include/crux/version.h"
        header.parent.mkdir(parents=True)
        header.write_text("#define CRUX_VERSION_MAJOR 1\n#define CRUX_VERSION_MINOR 4\n#define CRUX_VERSION_PATCH 2\n")
        (self.repo / "components/base/src").mkdir(parents=True)
        (self.repo / "components/base/src/base.c").write_text("int x;\n")
        self.bin = root / "bin"
        self.bin.mkdir()
        executable(self.bin / "gcovr", GCOVR)
        executable(self.bin / "cmake", CMAKE)
        self.coverage = executable(root / "coverage", COVERAGE)
        self.scanner = executable(root / "sonar-scanner", SCANNER)
        self.log = root / "log"

    def run(self, scanner=True, **env):
        self.log.write_text("")
        full = {key: value for key, value in os.environ.items()
                if not key.startswith(("CRUX_", "SONAR", "CHANGE_", "BRANCH_"))}
        full.update(PATH=f"{self.bin}:{os.environ['PATH']}", STUB_LOG=str(self.log),
                    CRUX_SONAR_COVERAGE=str(self.coverage), CRUX_CACHE_DIR=str(self.repo.parent / "cache"))
        if scanner:
            full["CRUX_SONAR_SCANNER"] = str(self.scanner)
        full.update(env)
        return subprocess.run(["bash", str(self.repo / "scripts/ci/jenkins/sonar.sh")], cwd=self.repo, env=full,
                              capture_output=True, text=True)

    def configured(self, **env):
        return self.run(**{"CRUX_SONAR_ORGANIZATION": "example-org", "CRUX_SONAR_PROJECT_KEY": "example-crux",
                           "SONAR_TOKEN": TOKEN, **env})

    def lines(self, prefix):
        return [line for line in self.log.read_text().splitlines() if line.startswith(prefix)]

    def scanner_args(self):
        return self.lines("scanner -")[0].split()[1:]

    def gate(self):
        path = self.repo / "build/ci/sonar/quality-gate.txt"
        return path.read_text().strip() if path.exists() else None


class ScopeTest(unittest.TestCase):
    def test_the_scope_is_first_party_c_with_tests_as_test_code(self):
        properties = dict(line.split("=", 1) for line in PROPERTIES.read_text().splitlines()
                          if line and not line.startswith("#"))
        self.assertEqual("components,framework", properties["sonar.sources"])
        # The Host coverage job measures the framework too (one gate, ADR-0009 T12), so the
        # framework counts towards coverage like the components.
        self.assertNotIn("sonar.coverage.exclusions", properties)
        self.assertEqual("**/*.c,**/*.h", properties["sonar.inclusions"])
        self.assertEqual("tests", properties["sonar.tests"])
        # Settings that belong to the organisation or the build are never committed.
        for key in ["sonar.organization", "sonar.projectKey", "sonar.host.url", "sonar.token", "sonar.login"]:
            self.assertNotIn(key, properties)


class AnalysisTest(unittest.TestCase):
    def setUp(self):
        self.box = Sandbox(self)

    def test_coverage_runs_first_and_not_configured_fails(self):
        result = self.box.run()
        self.assertEqual(1, result.returncode)
        self.assertEqual(["coverage TIER=nightly "], self.box.lines("coverage TIER"))
        self.assertIn("error: SonarCloud is not configured, so no analysis was sent; Host coverage ran. "
                      "Set CRUX_SONAR_ORGANIZATION CRUX_SONAR_PROJECT_KEY SONAR_TOKEN", result.stderr)
        self.assertIn("docs/ci.md#sonarcloud", result.stderr)
        self.assertEqual([], self.box.lines("scanner"))
        self.assertIsNone(self.box.gate())

    def test_the_default_coverage_command_is_the_coverage_host_job(self):
        self.assertIn("coverage=${CRUX_SONAR_COVERAGE:-scripts/ci/jenkins/run-job.sh coverage-host}", SCRIPT.read_text())
        self.assertIn("TIER=nightly $coverage", SCRIPT.read_text())

    def test_a_coverage_failure_stops_before_the_analysis(self):
        result = self.box.configured(STUB_COVERAGE_RC="1")
        self.assertNotEqual(0, result.returncode)
        self.assertEqual([], self.box.lines("scanner"))
        result = self.box.configured(STUB_NO_REPORT="1")
        self.assertEqual(1, result.returncode)
        self.assertIn("the Host coverage report build/coverage/host/report/coverage.json is missing", result.stderr)

    def test_a_gate_failure_still_sends_the_analysis_then_fails(self):
        # The coverage gate (coverage-host-gate) blocks in the Build and Test stage; here the job
        # only measures for the report, so a failure after the report keeps the analysis and the
        # Quality Gate status, and the script still fails at the end with the job's status.
        result = self.box.configured(STUB_GATE_RC="2")
        self.assertNotEqual(0, result.returncode)
        self.assertEqual(1, len(self.box.lines("scanner -D")))
        self.assertEqual("OK", self.box.gate())
        self.assertIn("the coverage-host job failed with exit status 2", result.stderr)
        self.assertIn("The analysis was sent", result.stderr)

    def test_a_configured_analysis_uses_the_database_and_the_coverage(self):
        result = self.box.configured()
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual([f"gcovr -r {self.box.repo} --json-add-tracefile build/coverage/host/report/coverage.json "
                          "--json-add-tracefile build/coverage/host/report/framework/coverage.json "
                          "--sonarqube build/ci/sonar/coverage.xml"], self.box.lines("gcovr"))
        args = self.box.scanner_args()
        for expected in ["-Dsonar.organization=example-org", "-Dsonar.projectKey=example-crux",
                         "-Dsonar.projectVersion=1.4.2",
                         "-Dsonar.cfamily.compile-commands=build/ci/sonar/compile_commands.json",
                         "-Dsonar.coverageReportPaths=build/ci/sonar/coverage.xml",
                         "-Dsonar.host.url=https://sonarcloud.io", "-Dsonar.qualitygate.wait=true",
                         "-Dsonar.qualitygate.timeout=300"]:
            self.assertIn(expected, args)
        self.assertEqual("OK", self.box.gate())
        self.assertIn("https://sonarcloud.example/dashboard?id=crux", result.stdout)

    def test_without_a_framework_report_the_components_report_is_sent_alone(self):
        # The coverage gate fails when the framework was not measured; the analysis still goes out.
        self.box.configured(STUB_NO_FRAMEWORK_REPORT="1")
        self.assertEqual([f"gcovr -r {self.box.repo} --json-add-tracefile build/coverage/host/report/coverage.json "
                          "--sonarqube build/ci/sonar/coverage.xml"], self.box.lines("gcovr"))

    def test_the_database_adds_the_configured_framework_host_tests(self):
        result = self.box.configured()
        self.assertEqual(0, result.returncode, result.stderr)
        cmake = self.box.lines("cmake")
        self.assertEqual(1, len(cmake), cmake)
        for fragment in ("-S tests/framework/host", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"):
            self.assertIn(fragment, cmake[0])
        self.assertNotIn("--build", cmake[0], "configure only: nothing is built")
        files = [entry["file"] for entry in
                 json.loads((self.box.repo / "build/ci/sonar/compile_commands.json").read_text())]
        self.assertEqual([f"{self.box.repo}/components/base/src/base.c", "/cache/cmake/googletest-src/gtest.cc",
                          f"{self.box.repo}/framework/src/startup.c"], files)

    def test_a_failed_framework_configure_stops_before_the_analysis(self):
        result = self.box.configured(STUB_CMAKE_RC="1")
        self.assertEqual(1, result.returncode)
        self.assertIn("error: the configure of tests/framework/host failed", result.stderr)
        self.assertIn("docs/ci.md#sonarcloud", result.stderr)
        self.assertEqual([], self.box.lines("scanner"))

    def test_the_token_is_never_on_the_command_line_or_printed(self):
        result = self.box.configured()
        self.assertEqual(["scanner-token set"], self.box.lines("scanner-token"))
        self.assertNotIn(TOKEN, self.box.log.read_text().replace("scanner-token set", ""))
        self.assertNotIn(TOKEN, result.stdout + result.stderr)
        self.assertEqual(["coverage-token unset"], self.box.lines("coverage-token"))

    def test_a_pull_request_and_a_branch_pass_their_parameters(self):
        self.box.configured(CHANGE_ID="42", CHANGE_BRANCH="feature/x", CHANGE_TARGET="main", BRANCH_NAME="PR-42")
        args = self.box.scanner_args()
        for expected in ["-Dsonar.pullrequest.key=42", "-Dsonar.pullrequest.branch=feature/x",
                         "-Dsonar.pullrequest.base=main"]:
            self.assertIn(expected, args)
        self.assertFalse([a for a in args if a.startswith("-Dsonar.branch.name")])
        self.box.configured(BRANCH_NAME="main")
        args = self.box.scanner_args()
        self.assertIn("-Dsonar.branch.name=main", args)
        self.assertFalse([a for a in args if a.startswith("-Dsonar.pullrequest")])

    def test_the_settings_override_the_defaults(self):
        self.box.configured(CRUX_SONAR_PROJECT_VERSION="2.0.0", CRUX_SONAR_HOST_URL="https://sonar.example.com",
                            CRUX_SONAR_GATE_TIMEOUT="900")
        args = self.box.scanner_args()
        for expected in ["-Dsonar.projectVersion=2.0.0", "-Dsonar.host.url=https://sonar.example.com",
                         "-Dsonar.qualitygate.timeout=900"]:
            self.assertIn(expected, args)

    def test_a_gate_failure_after_the_upload_is_recorded_for_the_quality_gate_stage(self):
        result = self.box.configured(STUB_SCANNER_RC="1")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual("NOT_PASSED", self.box.gate())
        self.assertIn("warning: the analysis was sent, and the scanner then failed with exit status 1: "
                      "the quality gate failed or its wait timed out", result.stderr)
        self.assertTrue((self.box.repo / "build/ci/sonar/report-task.txt").is_file())

    def test_a_scanner_failure_before_the_upload_fails(self):
        result = self.box.configured(STUB_SCANNER_RC="1", STUB_UPLOADED="0")
        self.assertEqual(1, result.returncode)
        self.assertIn("error: the SonarCloud analysis failed", result.stderr)
        self.assertIsNone(self.box.gate())

    def test_webhook_mode_needs_the_jenkins_server_and_leaves_the_gate_to_jenkins(self):
        result = self.box.run(CRUX_SONAR_GATE_MODE="webhook", CRUX_SONAR_ORGANIZATION="example-org",
                              CRUX_SONAR_PROJECT_KEY="example-crux")
        self.assertEqual(1, result.returncode)
        self.assertIn("the Jenkins SonarQube server (CRUX_SONAR_SERVER)", result.stderr)
        result = self.box.run(CRUX_SONAR_GATE_MODE="webhook", CRUX_SONAR_ORGANIZATION="example-org",
                              CRUX_SONAR_PROJECT_KEY="example-crux", SONARQUBE_SCANNER_PARAMS="{}")
        self.assertEqual(0, result.returncode, result.stderr)
        args = self.box.scanner_args()
        self.assertFalse([a for a in args if a.startswith(("-Dsonar.qualitygate", "-Dsonar.host.url"))])
        self.assertIsNone(self.box.gate())

    def test_bad_settings_are_usage_errors(self):
        for env in [{"CRUX_SONAR_GATE_MODE": "maybe"}, {"CRUX_SONAR_GATE_TIMEOUT": "soon"}]:
            with self.subTest(env=env):
                result = self.box.configured(**env)
                self.assertEqual(2, result.returncode)
                self.assertIn("docs/ci.md#sonarcloud", result.stderr)


class ScannerInImageTest(unittest.TestCase):
    def test_a_missing_scanner_fails_before_the_analysis(self):
        box = Sandbox(self)
        result = box.configured(scanner=False, CRUX_SONAR_SCANNER="no-such-sonar-scanner")
        self.assertEqual(1, result.returncode)
        self.assertIn("error: the CI image lacks no-such-sonar-scanner. Rebuild it from the current "
                      ".devcontainer/Dockerfile.", result.stderr)
        self.assertEqual([], box.lines("scanner"))

    def test_the_default_scanner_is_the_one_on_the_path(self):
        self.assertIn("scanner=${CRUX_SONAR_SCANNER:-sonar-scanner}", SCRIPT.read_text())
        self.assertNotIn("curl", SCRIPT.read_text())

    def test_the_dockerfile_pins_and_checks_the_scanner_per_architecture(self):
        text = DOCKERFILE.read_text()
        self.assertIn("ARG CRUX_SONAR_SCANNER_VERSION=8.4.0.16527", text)
        self.assertRegex(text, r"ARG CRUX_SONAR_SCANNER_SHA256_X64=[0-9a-f]{64}\n")
        self.assertRegex(text, r"ARG CRUX_SONAR_SCANNER_SHA256_AARCH64=[0-9a-f]{64}\n")
        self.assertIn("https://binaries.sonarsource.com/Distribution/sonar-scanner-cli/", text)
        self.assertIn("sha256sum -c -", text)
        self.assertIn("/usr/local/bin/sonar-scanner", text)

    def test_only_the_ci_stage_has_the_scanner_and_the_developer_stage_is_the_default(self):
        stages = dockerfile_stages(DOCKERFILE.read_text())
        self.assertEqual(["base", "ci", "dev"], [name for name, _, _ in stages])
        self.assertEqual(["base", "base"], [parent for _, parent, _ in stages[1:]])
        # Docker builds the last stage when no --target is given: the Dev Container gets no scanner.
        for name, _, body in stages:
            self.assertEqual(name == "ci", "sonar-scanner" in body, name)
        self.assertEqual("dev", json.loads(DEVCONTAINER_JSON.read_text())["build"]["target"])

    def test_the_scanner_download_prints_its_errors(self):
        # wget -q also hides the error message of a failed download; -nv keeps it (GNU Wget manual).
        ci = dict((name, body) for name, _, body in dockerfile_stages(DOCKERFILE.read_text()))["ci"]
        self.assertIn("wget -nv -O /tmp/sonar-scanner.zip", ci)
        self.assertNotRegex(ci, r"wget\s+(-\w+\s+)*-q\b")


def dockerfile_stages(text):
    """Return (name, parent, body) for each FROM ... AS name stage of a Dockerfile."""
    stages = []
    for line in text.splitlines():
        match = re.match(r"FROM\s+(\S+)\s+AS\s+(\S+)\s*$", line, re.IGNORECASE)
        if match:
            stages.append([match.group(2), match.group(1), ""])
        elif line.startswith("FROM "):
            raise AssertionError(f"unnamed stage: {line}")
        elif stages:
            stages[-1][2] += line + "\n"
    return [tuple(stage) for stage in stages]


if __name__ == "__main__":
    unittest.main()
