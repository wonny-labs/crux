# SPDX-License-Identifier: Apache-2.0
"""Check the SonarCloud analysis: scripts/ci/jenkins/sonar.sh, scripts/ci/sonar_tools.py and
sonar-project.properties (docs/ci.md#sonarcloud).

The rules held here:

- the scope is the first-party C code of the components, with the tests as test code,
- the analysis uses compilation database mode with a database of repository files only,
  and the Host coverage of the same build in SonarQube's generic format,
- Host coverage runs first; SonarCloud not configured is a failure, never a pass,
- the token reaches the scanner through the environment only, never its command line,
- a pull request build passes the pull request parameters, a branch build the branch name,
- gate mode scanner records OK, or FAILED when the analysis was sent but the gate did not pass;
  a scanner failure before the upload fails the script,
- the scanner archive is pinned and checked against its SHA-256, and unpacking keeps file modes,
- failures name what failed, one action and the doc link.

The script runs in a temporary copy of the files it needs, with stubbed coverage, gcovr and
scanner commands; no build, network or SonarCloud is used.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
import zipfile

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/ci/jenkins/sonar.sh"
TOOLS = REPO / "scripts/ci/sonar_tools.py"
PROPERTIES = REPO / "sonar-project.properties"
TOKEN = "squ_test_token_value"

# Writes what the coverage-host job leaves behind.
COVERAGE = """\
#!/bin/sh
echo "coverage TIER=$TIER $*" >> "$STUB_LOG"
[ "${STUB_COVERAGE_RC:-0}" = 0 ] || exit "$STUB_COVERAGE_RC"
mkdir -p build/coverage/host/report
[ -n "$STUB_NO_REPORT" ] || echo '{}' > build/coverage/host/report/coverage.json
cat > build/coverage/host/compile_commands.json <<EOF
[{"directory": "$PWD/build/coverage/host", "file": "$PWD/components/base/src/base.c", "command": "cc -c base.c"},
 {"directory": "$PWD/build/coverage/host", "file": "/cache/cmake/googletest-src/gtest.cc", "command": "c++ -c gtest.cc"}]
EOF
"""
GCOVR = """\
#!/bin/sh
echo "gcovr $*" >> "$STUB_LOG"
while [ $# -gt 0 ]; do [ "$1" = --sonarqube ] && echo '<coverage version="1"/>' > "$2"; shift; done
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
        for source, target in [(SCRIPT, "scripts/ci/jenkins/sonar.sh"), (TOOLS, "scripts/ci/sonar_tools.py"),
                               (PROPERTIES, "sonar-project.properties")]:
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
        self.assertEqual("components", properties["sonar.sources"])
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
        self.assertEqual(["coverage TIER=nightly "], self.box.lines("coverage"))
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

    def test_a_configured_analysis_uses_the_database_and_the_coverage(self):
        result = self.box.configured()
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual([f"gcovr -r {self.box.repo} --json-add-tracefile build/coverage/host/report/coverage.json "
                          "--sonarqube build/ci/sonar/coverage.xml"], self.box.lines("gcovr"))
        args = self.box.scanner_args()
        for expected in ["-Dsonar.organization=example-org", "-Dsonar.projectKey=example-crux",
                         "-Dsonar.projectVersion=1.4.2",
                         "-Dsonar.cfamily.compile-commands=build/ci/sonar/compile_commands.json",
                         "-Dsonar.coverageReportPaths=build/ci/sonar/coverage.xml",
                         "-Dsonar.host.url=https://sonarcloud.io", "-Dsonar.qualitygate.wait=true",
                         "-Dsonar.qualitygate.timeout=300"]:
            self.assertIn(expected, args)
        database = json.loads((self.box.repo / "build/ci/sonar/compile_commands.json").read_text())
        self.assertEqual([str(self.box.repo / "components/base/src/base.c")], [e["file"] for e in database])
        self.assertEqual("OK", self.box.gate())
        self.assertIn("https://sonarcloud.example/dashboard?id=crux", result.stdout)

    def test_the_token_is_never_on_the_command_line_or_printed(self):
        result = self.box.configured()
        self.assertEqual(["scanner-token set"], self.box.lines("scanner-token"))
        self.assertNotIn(TOKEN, self.box.log.read_text().replace("scanner-token set", ""))
        self.assertNotIn(TOKEN, result.stdout + result.stderr)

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
        self.assertEqual("FAILED", self.box.gate())
        self.assertIn("warning: the quality gate did not pass", result.stderr)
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


class ScannerDownloadTest(unittest.TestCase):
    NAME = "sonar-scanner-8.4.0.16527-linux-x64"

    def setUp(self):
        self.box = Sandbox(self)
        self.archive = Path(self.box.tmp.name) / "scanner.zip"
        with zipfile.ZipFile(self.archive, "w") as archive:
            info = zipfile.ZipInfo(f"{self.NAME}/bin/sonar-scanner")
            info.external_attr = (0o755 | stat.S_IFREG) << 16
            archive.writestr(info, Path(self.box.scanner).read_text())
        self.sha = hashlib.sha256(self.archive.read_bytes()).hexdigest()

    def download(self, sha):
        return self.box.configured(scanner=False, CRUX_SONAR_SCANNER_URL=self.archive.as_uri(),
                                   CRUX_SONAR_SCANNER_SHA256=sha)

    def test_the_pinned_archive_is_checked_unpacked_and_cached(self):
        result = self.download(self.sha)
        self.assertEqual(0, result.returncode, result.stderr)
        cached = self.box.repo.parent / "cache/sonar-scanner" / self.NAME / "bin/sonar-scanner"
        self.assertTrue(os.access(cached, os.X_OK))
        self.assertEqual(1, len(self.box.lines("scanner -")))
        self.archive.unlink()  # a second run uses the cache
        self.assertEqual(0, self.download(self.sha).returncode)

    def test_a_wrong_checksum_fails_and_runs_nothing(self):
        result = self.download("0" * 64)
        self.assertEqual(1, result.returncode)
        self.assertIn("does not match its pinned SHA-256", result.stderr)
        self.assertEqual([], self.box.lines("scanner"))

    def test_the_version_and_checksum_are_pinned_together(self):
        text = SCRIPT.read_text()
        self.assertIn("scanner_version=8.4.0.16527", text)
        self.assertRegex(text, r"CRUX_SONAR_SCANNER_SHA256:-[0-9a-f]{64}\}")
        self.assertIn("https://binaries.sonarsource.com/Distribution/sonar-scanner-cli/", text)


class ToolsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)

    def tools(self, *args):
        return subprocess.run([sys.executable, str(TOOLS), *args], capture_output=True, text=True)

    def test_compile_db_keeps_repository_files_first_wins(self):
        repo = self.tmp / "crux"
        first = [{"directory": str(repo / "build/a"), "file": "../../components/x.c", "command": "first"},
                 {"directory": str(repo / "build/a"), "file": str(repo / "build/a/generated.c"), "command": "g"},
                 {"directory": "/elsewhere", "file": "/elsewhere/zephyr.c", "command": "z"}]
        second = [{"directory": str(repo), "file": "components/x.c", "command": "second"},
                  {"directory": str(repo), "file": "tests/t.cc", "command": "t"}]
        (self.tmp / "one.json").write_text(json.dumps(first))
        (self.tmp / "two.json").write_text(json.dumps(second))
        result = self.tools("compile-db", "--root", str(repo), "--out", str(self.tmp / "out.json"),
                            str(self.tmp / "one.json"), str(self.tmp / "two.json"))
        self.assertEqual(0, result.returncode, result.stderr)
        kept = json.loads((self.tmp / "out.json").read_text())
        self.assertEqual(["first", "t"], [entry["command"] for entry in kept])

    def test_compile_db_without_repository_files_fails(self):
        (self.tmp / "db.json").write_text(json.dumps([{"directory": "/x", "file": "/x/a.c", "command": "c"}]))
        result = self.tools("compile-db", "--root", str(self.tmp / "crux"), "--out", str(self.tmp / "o.json"),
                            str(self.tmp / "db.json"))
        self.assertEqual(1, result.returncode)
        self.assertIn("name no file of the repository", result.stderr)
        self.assertIn("docs/ci.md#sonarcloud", result.stderr)
        result = self.tools("compile-db", "--root", str(self.tmp), "--out", str(self.tmp / "o.json"),
                            str(self.tmp / "missing.json"))
        self.assertEqual(1, result.returncode)

    def test_unpack_keeps_modes_and_refuses_paths_outside(self):
        archive = self.tmp / "a.zip"
        with zipfile.ZipFile(archive, "w") as zip_file:
            info = zipfile.ZipInfo("tool/bin/run")
            info.external_attr = (0o755 | stat.S_IFREG) << 16
            zip_file.writestr(info, "#!/bin/sh\n")
            zip_file.writestr("tool/conf/a.properties", "x=1\n")
        self.assertEqual(0, self.tools("unpack", str(archive), str(self.tmp / "out")).returncode)
        self.assertTrue(os.access(self.tmp / "out/tool/bin/run", os.X_OK))
        evil = self.tmp / "evil.zip"
        with zipfile.ZipFile(evil, "w") as zip_file:
            zip_file.writestr("../outside.txt", "x")
        result = self.tools("unpack", str(evil), str(self.tmp / "out2"))
        self.assertEqual(1, result.returncode)
        self.assertFalse((self.tmp / "outside.txt").exists())


if __name__ == "__main__":
    unittest.main()
