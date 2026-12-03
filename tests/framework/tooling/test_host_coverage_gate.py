# SPDX-License-Identifier: Apache-2.0
"""Tests of the host coverage gate of criterion 41 (requirement Q1, Framework MVP part).

The rules held here:

- the check host-coverage fails when the total line coverage of the host tests falls below the
  threshold, through gcovr's --fail-under-line, which exits with status 2 below the minimum (gcovr
  8.3, src/gcovr/configuration.py and src/gcovr/__main__.py);
- the threshold is a whole percentage, the total line coverage of the main branch rounded down when
  the gate was set, and it never goes down without an approved change;
- the gcovr command's status reaches the check: the check runs with pipefail, and nothing after the
  pipe hides a failure.
"""

import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tests" / "framework" / "tooling"))

import ci_map  # noqa: E402

# Total line coverage 96.9 % (973 of 1004 lines) in the host-coverage check of CI run 46200906780,
# job "Host tests (sanitize OFF)", at ff68a3d after the removal of the build configurations other than
# base and minimal, rounded down (maintainer decision M4). Raise it with an approved change; never
# lower it to make a check pass.
THRESHOLD = 96


@ci_map.needs_tomllib
class HostCoverageGate(unittest.TestCase):
    def setUp(self):
        self.run_text = ci_map.run("host-coverage")

    def test_gcovr_fails_below_the_threshold(self):
        found = re.findall(r"--fail-under-line[ =](\S+)", self.run_text)
        self.assertEqual([str(THRESHOLD)], found)

    def test_the_threshold_is_whole_and_not_lower_than_recorded(self):
        value = int(re.search(r"--fail-under-line[ =](\d+)\b", self.run_text).group(1))
        self.assertGreaterEqual(value, THRESHOLD)
        self.assertLessEqual(value, 100)

    def test_the_check_still_measures_the_same_sources(self):
        # The filter of workload/ left with the workload library (approved removal, decision M4).
        for part in ("-DCRUX_HOST_COVERAGE=ON", "gcovr==8.3", "--filter 'framework/src/'",
                     "--filter 'tests/framework/fixture/image/src/'", "--exclude 'tests/'",
                     "--txt-summary", "--print-summary"):
            self.assertIn(part, self.run_text)

    def test_the_gate_is_not_hidden(self):
        self.assertNotIn("does not gate", self.run_text)
        self.assertNotIn("|| true", self.run_text)
        # The scope code: every change except a documentation-only one while it is developed.
        self.assertNotIn("scope", ci_map.check("host-coverage"))


if __name__ == "__main__":
    unittest.main()
