# SPDX-License-Identifier: Apache-2.0
"""The verdict of scripts/test-update-agent-native.sh on a Twister report.

The script holds a Python program that reads twister.json. These tests run that program on reports
made here. Nothing builds and nothing runs on native_sim.
"""

import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[2] / "scripts" / "test-update-agent-native.sh"
PREFIX = "crux.update_agent.native.tf_psa_crypto"
CONFIGURATIONS = [PREFIX] + [f"{PREFIX}.{name}" for name in (
    "counter", "emmc", "record_flash", "emmc_counter_store", "all_options")]


def report(statuses=("passed", "passed")):
    """Six configurations that passed, each with one case per status."""
    return [{"name": name, "status": "passed",
             "testcases": [{"identifier": f"{name}.case_{i}", "status": status}
                           for i, status in enumerate(statuses)]}
            for name in CONFIGURATIONS]


class UpdateAgentNativeResultTest(unittest.TestCase):
    def verdict(self, suites):
        program = re.search(r"<<'PY'\n(.*?)^PY$", SCRIPT.read_text(encoding="utf-8"),
                            re.DOTALL | re.MULTILINE)
        self.assertIsNotNone(program)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "twister.json"
            path.write_text(json.dumps({"testsuites": suites}), encoding="utf-8")
            summary = Path(folder) / "summary.txt"
            result = subprocess.run([sys.executable, "-", str(path), str(summary)],
                                    input=program.group(1), text=True, capture_output=True,
                                    check=False)
            self.assertNotIn("Traceback", result.stderr)
            return result, summary.read_text(encoding="utf-8")

    def test_any_number_of_passed_cases_is_accepted(self):
        for count in (1, 2, 11):
            with self.subTest(count=count):
                result, summary = self.verdict(report(("passed",) * count))
                self.assertEqual(0, result.returncode, result.stderr)
                self.assertEqual(6 * count, len(summary.splitlines()))
                for name in CONFIGURATIONS:
                    self.assertIn(f"{name}: {count} cases passed", result.stdout)

    def test_a_case_that_did_not_pass_is_refused_and_named(self):
        for status in ("failed", "skipped", "blocked", "error", "filtered", "not run", None):
            for index in range(len(CONFIGURATIONS)):
                with self.subTest(status=status, configuration=CONFIGURATIONS[index]):
                    suites = report()
                    suites[index]["testcases"][1]["status"] = status
                    result, _ = self.verdict(suites)
                    self.assertEqual(1, result.returncode)
                    self.assertIn(f"{CONFIGURATIONS[index]}.case_1", result.stderr)

    def test_a_configuration_without_a_case_is_refused(self):
        for cases in ([], None):
            with self.subTest(cases=cases):
                suites = report()
                if cases is None:
                    del suites[2]["testcases"]
                else:
                    suites[2]["testcases"] = cases
                result, _ = self.verdict(suites)
                self.assertEqual(1, result.returncode)
                self.assertIn(CONFIGURATIONS[2], result.stderr)

    def test_a_configuration_that_did_not_pass_is_refused(self):
        for status in ("failed", "error", "skipped", "filtered", "not run"):
            with self.subTest(status=status):
                suites = report()
                suites[5]["status"] = status
                result, _ = self.verdict(suites)
                self.assertEqual(1, result.returncode)
                self.assertIn(CONFIGURATIONS[5], result.stderr)

    def test_the_six_configurations_are_required(self):
        extra = report() + [{**report()[0], "name": f"{PREFIX}.other"}]
        double = report() + [report()[0]]
        for name, suites in (("missing", report()[1:]), ("extra", extra), ("double", double),
                             ("none", [])):
            with self.subTest(case=name):
                result, _ = self.verdict(suites)
                self.assertEqual(1, result.returncode)
                self.assertIn("expected configurations", result.stderr)


if __name__ == "__main__":
    unittest.main()
