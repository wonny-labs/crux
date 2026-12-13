# SPDX-License-Identifier: Apache-2.0
"""Check the Node.js check of scripts/ci/jenkins/run-job.sh for the web jobs (docs/ci.md#jenkins).

The rules held here:

- each web job runs only on the Node.js version in engines.node of the package.json that the GitHub
  workflow web.yml gives setup-node as node-version-file for the same job,
- another version, or no node, stops the job before its checks with the action and the link,
- a job that is not a web job does not look for Node.js.

run-job.sh runs from a copy in a temporary repository, with stubbed run-tier.sh, node, npm and
google-chrome; no Jenkins, Node.js or network is used. Each version file there pins its own
version, so a job that read the wrong file would fail.
"""
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
RUN_JOB = REPO / "scripts/ci/jenkins/run-job.sh"
WEB_WORKFLOW = REPO / ".github/workflows/web.yml"
SYSTEM_PATH = "/usr/bin:/bin"

# The version file of each web job, as web.yml names it, and the version the temporary repository pins there.
VERSION_FILES = {
    "web-specification": "web/api/lint/package.json",
    "web-client": "web/package.json",
    "web-browser": "web/package.json",
    "web-angular": "samples/web/angular/package.json",
}
PINS = {"web/package.json": "1.0.1", "web/api/lint/package.json": "1.0.2", "samples/web/angular/package.json": "1.0.3"}

RUN_TIER = """\
#!/usr/bin/env bash
printf '%s\\n' "$*" >> "$STUB_LOG"
if [[ " $* " == *" --count "* ]]; then
    echo 1
fi
"""


def workflow_version_files(text):
    """Return {map file job: node-version-file} of the setup-node steps in web.yml."""
    files = {}
    for block in re.split(r"^  (?=[\w-]+:$)", text, flags=re.MULTILINE)[1:]:
        jobs = set(re.findall(r"--job (web-[\w-]+)", block))
        version_file = re.findall(r"^\s+node-version-file: (\S+)$", block, re.MULTILINE)
        if jobs or version_file:
            files[jobs.pop()] = version_file[0]
    return files


class RunJobNodeTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name).resolve() / "crux"
        script = self.root / "scripts/ci/jenkins/run-job.sh"
        script.parent.mkdir(parents=True)
        shutil.copy2(RUN_JOB, script)
        self.script = script
        self.write_executable(self.root / "scripts/ci/run-tier.sh", RUN_TIER)
        for name, version in PINS.items():
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(f'{{\n  "name": "fixture",\n  "engines": {{\n    "node": "{version}"\n  }}\n}}\n')
        self.bin = Path(folder.name).resolve() / "bin"
        self.bin.mkdir()
        (self.bin / "python3").symlink_to(sys.executable)
        self.log = Path(folder.name).resolve() / "log"

    def write_executable(self, path, text):
        path.write_text(text)
        path.chmod(path.stat().st_mode | stat.S_IEXEC)

    def agent(self, node=None):
        """Stub the agent's tools; node is the version that `node --version` prints, or None for no node."""
        for name in ["npm", "google-chrome"]:
            self.write_executable(self.bin / name, "#!/bin/sh\nexit 0\n")
        if node is not None:
            self.write_executable(self.bin / "node", f"#!/bin/sh\necho v{node}\n")

    def run_job(self, job, **extra):
        self.log.write_text("")
        env = {key: value for key, value in os.environ.items()
               if key not in ("TIER", "CRUX_WORKSPACE", "CRUX_CI_PYTHON")}
        env.update(PATH=f"{self.bin}{os.pathsep}{SYSTEM_PATH}", STUB_LOG=str(self.log))
        env.update(extra)
        return subprocess.run(["bash", str(self.script), job], capture_output=True, text=True, env=env,
                              cwd=self.root, timeout=60)

    def ran_checks(self, job):
        return f"auto --job {job}" in self.log.read_text().splitlines()

    def test_each_web_job_runs_on_the_node_of_its_version_file(self):
        for job, name in VERSION_FILES.items():
            with self.subTest(job=job):
                self.agent(node=PINS[name])
                result = self.run_job(job)
                self.assertEqual(0, result.returncode, result.stderr)
                self.assertTrue(self.ran_checks(job), self.log.read_text())

    def test_another_node_stops_the_job_before_its_checks(self):
        for job, name in VERSION_FILES.items():
            for found in sorted({*PINS.values(), "24.0.0"} - {PINS[name]}):
                with self.subTest(job=job, node=found):
                    self.agent(node=found)
                    result = self.run_job(job)
                    self.assertEqual(2, result.returncode)
                    self.assertEqual(
                        f"error: job {job} needs Node.js {PINS[name]} (engines.node in {name}, as on GitHub), "
                        f"and the agent has {found}. Install Node.js {PINS[name]} on the agent. "
                        "See docs/ci.md#jenkins.\n", result.stderr)
                    self.assertFalse(self.ran_checks(job))

    def test_an_unreadable_version_file_stops_the_job_before_its_checks(self):
        cases = {"no engines.node": '{"engines": {}}\n', "not JSON": "{\n", "no file": None}
        for case, text in cases.items():
            with self.subTest(case=case):
                path = self.root / "web/package.json"
                path.unlink(missing_ok=True)
                if text is not None:
                    path.write_text(text)
                self.agent(node="1.0.1")
                result = self.run_job("web-client")
                self.assertEqual(2, result.returncode)
                self.assertEqual("error: job web-client cannot read engines.node from web/package.json. Pin the "
                                 "Node.js version there, as GitHub CI reads it. See docs/ci.md#jenkins.\n",
                                 result.stderr)
                self.assertFalse(self.ran_checks("web-client"))

    def test_the_version_file_is_read_with_the_python_of_run_tier(self):
        # run-tier.sh takes its Python from CRUX_CI_PYTHON, so the Node.js check does too.
        python = self.bin / "chosen-python"
        self.write_executable(python, f'#!/bin/sh\necho chosen-python >> "$STUB_LOG"\nexec "{sys.executable}" "$@"\n')
        self.agent(node=PINS["web/package.json"])
        result = self.run_job("web-client", CRUX_CI_PYTHON=str(python))
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("chosen-python", self.log.read_text().splitlines())
        self.assertTrue(self.ran_checks("web-client"))

    @unittest.skipIf(shutil.which("node", path=SYSTEM_PATH), "node is installed in the system folders")
    def test_no_node_stops_the_job_before_its_checks(self):
        self.agent(node=None)
        result = self.run_job("web-client")
        self.assertEqual(2, result.returncode)
        self.assertIn("error: job web-client needs node on the agent, and it is missing. See docs/ci.md#jenkins.",
                      result.stderr)
        self.assertFalse(self.ran_checks("web-client"))

    @unittest.skipIf(shutil.which("node", path=SYSTEM_PATH), "node is installed in the system folders")
    def test_a_job_that_is_not_a_web_job_does_not_look_for_node(self):
        self.agent(node=None)
        result = self.run_job("docs")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertTrue(self.ran_checks("docs"))

    def test_the_web_jobs_are_those_of_the_map_file(self):
        jobs = re.findall(r"^\[jobs\.(web-[\w-]+)\]$", (REPO / "scripts/ci/checks.toml").read_text(), re.MULTILINE)
        self.assertEqual(sorted(VERSION_FILES), sorted(jobs))

    @unittest.skipUnless(WEB_WORKFLOW.is_file(), "a copy without .github/ has no workflow to compare")
    def test_the_version_files_are_those_of_the_github_workflow(self):
        self.assertEqual(VERSION_FILES, workflow_version_files(WEB_WORKFLOW.read_text()))


if __name__ == "__main__":
    unittest.main()
