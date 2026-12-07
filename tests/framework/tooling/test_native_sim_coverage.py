# SPDX-License-Identifier: Apache-2.0
"""Tests of the coverage report of the native_sim scenarios (the check native-sim-coverage).

The rules held here:

- the report comes from Zephyr's own way: Twister's --coverage over the scenarios of tests/framework
  on native_sim, with gcovr as its tool, as Zephyr v4.5.0 documents it (doc/develop/test/coverage.rst,
  "Coverage reports using Twister"), and gcovr is the version that the coverage-host job pins;
- it is a report only: no threshold, so low coverage never fails the job, and a failure of Twister,
  of a scenario or of the coverage tool still fails the check, because no check may hide a failure;
- it runs in its own Twister run with its own output folder, so the run of base-native-sim and the
  compile database that static-analysis-zephyr reads stay without coverage instrumentation;
- it writes its table to the job summary, as the Host coverage job does, and works without one;
- it runs in the full and nightly tiers but not in the fast tier, as the last check of the base job,
  so that its failure skips no other check.
"""

import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tests" / "framework" / "tooling"))

import ci_map  # noqa: E402

CHECK = "native-sim-coverage"


def norm(text):
    return " ".join(text.replace("\\\n", " ").split())


@ci_map.needs_tomllib
class NativeSimCoverage(unittest.TestCase):
    def setUp(self):
        self.check = ci_map.check(CHECK)
        self.run_text = norm(self.check["run"])

    def test_it_is_the_last_check_of_the_base_job(self):
        # Last, so that its failure skips no other check of the job, nightly ones included.
        self.assertEqual("framework-base", self.check["job"])
        self.assertEqual(CHECK, ci_map.ids("framework-base")[-1])

    def test_it_runs_in_the_full_and_nightly_tiers_and_not_in_the_fast_tier(self):
        self.assertNotIn("fast", self.check)
        self.assertEqual(["full"], self.check.get("tiers", ["full"]))

    def test_twister_measures_the_scenarios_with_its_coverage_option(self):
        self.assertEqual(ci_map.WORKSPACE_LINES, tuple(self.check["run"].splitlines()[:2]))
        self.assertIn("west twister -p native_sim/native/64 -T crux/tests/framework", self.run_text)
        self.assertRegex(self.run_text, r"west twister .*--coverage(?![-\w])")
        self.assertIn("--coverage-tool gcovr", self.run_text)
        self.assertIn('--coverage-basedir "$PWD/crux"', self.run_text)
        self.assertIn("--coverage-formats txt", self.run_text)

    def test_it_has_its_own_output_folder(self):
        folders = re.findall(r"-O (\S+)", self.run_text)
        self.assertEqual(["twister-out-coverage"], folders)
        self.assertNotIn("twister-out-base", self.run_text)

    def test_gcovr_is_the_version_that_host_coverage_pins(self):
        # The Host coverage job installs gcovr through scripts/ci/jenkins/run-job.sh and coverage.yml.
        jobs = (ROOT / "scripts" / "ci" / "jenkins" / "run-job.sh").read_text()
        pinned = re.findall(r"coverage-host\) tools=\"[^\"]*gcovr==([\d.]+)", jobs)
        self.assertEqual(["8.3"], pinned)
        self.assertEqual(pinned, re.findall(r"gcovr==([\d.]+)", self.run_text))

    def test_it_reports_without_a_threshold_and_hides_no_failure(self):
        for word in ("--fail-under", "fail_under", "|| true", "|| :", "set +e", "continue-on-error"):
            self.assertNotIn(word, self.run_text)
        self.assertFalse(self.check.get("advisory", False))

    def test_the_table_reaches_the_job_summary(self):
        self.assertIn("twister-out-coverage/coverage/coverage.txt", self.run_text)
        self.assertIn('tee -a "${GITHUB_STEP_SUMMARY:-/dev/stdout}"', self.run_text)

    def test_a_table_without_a_framework_row_fails(self):
        # gcovr 8.3 prints each file relative to the root (--coverage-basedir), so a framework source
        # is a row that starts with framework/ (gcovr/formats/txt/write.py, presentable_filename).
        # A table of only the header and TOTAL measured nothing of the framework.
        self.assertIn("grep -q '^framework/' \"$report\"", self.run_text)

    def test_the_existing_twister_run_stays_without_coverage(self):
        for check_id in ("base-native-sim", "devcontainer-native-sim"):
            with self.subTest(check=check_id):
                self.assertNotIn("--coverage", ci_map.run(check_id))
                self.assertNotIn("CONFIG_COVERAGE", ci_map.run(check_id))

    def test_the_host_gate_is_unchanged(self):
        script = (ROOT / "scripts" / "coverage-host.sh").read_text()
        self.assertEqual(["96"], re.findall(r"^floor=(\d+)$", script, re.MULTILINE))


if __name__ == "__main__":
    unittest.main()
