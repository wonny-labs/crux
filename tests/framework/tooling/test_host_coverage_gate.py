# SPDX-License-Identifier: Apache-2.0
"""Tests of the one Host coverage gate (ADR-0009 T12), which also holds criterion 41 (requirement Q1).

The rules held here:

- one check, coverage-host-gate, gates the Host line coverage of Core (components/) and of the
  framework (framework/src/), each against the same threshold; no other check has a threshold;
- the threshold is a whole percentage, the measured floor of Core rounded down, and it is not lower
  than the framework gate that it replaced; it never goes down without an approved change;
- the gate runs whenever the framework's host-tested sources change, in the fast tier too, as the
  framework gate that it replaced did;
- the instrumented run builds and runs the framework host tests, so the framework area is measured.
"""

import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tests" / "framework" / "tooling"))

import ci_map  # noqa: E402

SCRIPT = ROOT / "scripts" / "coverage-host.sh"
# The measured floor of Core: the lowest Host line total of the main branch's coverage-host runs
# 46989596115 to 47257285641 (2026-12-02 to 2026-12-04) is 96.47 % (14935 of 15482 lines, run
# 47212625826), rounded down. The framework gate it replaced was 96 (97.1 %, 1039 of 1070 lines, in
# run 47257285641). Raise it with an approved change; never lower it to make a check pass.
THRESHOLD = 96


def all_checks():
    """Every check of the map file: the gate is in the Crux job coverage-host, not a framework job."""
    return ci_map.tomllib.loads(ci_map.MAP.read_text())["check"]


def check(check_id):
    found = [c for c in all_checks() if c["id"] == check_id]
    assert len(found) == 1, f"{check_id}: {len(found)} checks"
    return found[0]


@ci_map.needs_tomllib
class HostCoverageGate(unittest.TestCase):
    def setUp(self):
        self.script = SCRIPT.read_text()
        self.gate = check("coverage-host-gate")

    def test_the_gate_check_runs_the_script_and_is_blocking(self):
        self.assertEqual("coverage-host", self.gate["job"])
        self.assertEqual("scripts/coverage-host.sh gate", self.gate["run"].strip())
        self.assertFalse(self.gate.get("advisory", False))

    def test_the_threshold_is_whole_and_not_lower_than_recorded(self):
        found = re.findall(r"^floor=(\d+)$", self.script, re.MULTILINE)
        self.assertEqual([str(THRESHOLD)], found)
        self.assertIn('--fail-under-line "$floor"', self.script)

    def test_core_and_the_framework_are_each_gated(self):
        self.assertIn("--area components --area framework", self.script)

    def test_the_run_builds_and_runs_the_framework_host_tests_with_coverage(self):
        run = self.script[self.script.index('if [[ "$mode" == run ]]'):]
        self.assertIn('cmake -S "$repo/tests/framework/host"', run)
        self.assertIn("-DCRUX_HOST_COVERAGE=ON", run)
        self.assertIn('ctest --test-dir "$framework_build"', run)
        self.assertIn("--filter 'framework/src/'", self.script)

    def test_no_other_check_has_a_coverage_threshold(self):
        holders = [c["id"] for c in all_checks() if "fail-under" in c["run"]]
        self.assertEqual([], holders)

    def test_the_gate_runs_for_the_framework_sources_in_the_fast_tier(self):
        for check_id in ("coverage-host-run", "coverage-host-report", "coverage-host-gate"):
            with self.subTest(check=check_id):
                fast = check(check_id).get("fast", [])
                self.assertLessEqual({"framework-product", "framework-host-tests"}, set(fast))

    def test_the_gate_is_not_hidden(self):
        gate = self.script[self.script.index('if [[ "$mode" == gate ]]'):]
        self.assertNotIn("|| true", gate)
        self.assertNotIn("set +e", gate)


if __name__ == "__main__":
    unittest.main()
