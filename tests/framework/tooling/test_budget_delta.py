# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/framework/budgets/delta.py, the advisory size delta of the Budget jobs.

The rule is the one of Twister's --footprint-threshold: warn when a metric grows by at least the
threshold percentage of its baseline value. The delta never fails the job."""

import json
import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
FIXTURES = pathlib.Path(__file__).resolve().parent / "fixtures"
BUDGETS = ROOT / "tests" / "framework" / "fixture" / "image" / "budgets"
DELTA = ROOT / "scripts" / "framework" / "budgets" / "delta.py"
sys.path.insert(0, str(ROOT / "scripts" / "framework" / "budgets"))

import delta  # noqa: E402


def measurement(used, rom_report=1000, ram_report=100, config="base"):
    return {
        "config": config,
        "regions": {name: {"used": value, "size": 1 << 20} for name, value in used.items()},
        "rom_report": rom_report,
        "ram_report": ram_report,
    }


def baseline(used, threshold=2, config="base"):
    return {"warn_increase_percent": threshold, "used": {config: used}}


class Compare(unittest.TestCase):
    def test_growth_below_the_threshold_is_not_reported(self):
        m = measurement({"FLASH": 1019})
        b = baseline({"FLASH": 1000, "rom_report": 1000, "ram_report": 100})
        self.assertEqual([], delta.compare(m, b))

    def test_growth_at_the_threshold_is_reported(self):
        # Twister: "greater or equal to the specified percentage value".
        m = measurement({"FLASH": 1020})
        messages = delta.compare(m, baseline({"FLASH": 1000, "rom_report": 1000, "ram_report": 100}))
        self.assertEqual(1, len(messages))
        self.assertIn("FLASH", messages[0])
        self.assertIn("1000", messages[0])
        self.assertIn("1020", messages[0])
        self.assertIn("+20", messages[0])
        self.assertIn("+2.00%", messages[0])

    def test_a_decrease_is_never_reported(self):
        m = measurement({"FLASH": 500}, rom_report=10, ram_report=1)
        self.assertEqual([], delta.compare(m, baseline({"FLASH": 1000, "rom_report": 1000, "ram_report": 100})))

    def test_growth_from_zero_is_reported(self):
        # Twister computes 0 % here; a region that starts to be used is reported instead.
        m = measurement({"ITCM": 4})
        messages = delta.compare(m, baseline({"ITCM": 0, "rom_report": 1000, "ram_report": 100}))
        self.assertEqual(1, len(messages))
        self.assertIn("ITCM", messages[0])

    def test_a_threshold_of_zero_reports_any_increase(self):
        m = measurement({"FLASH": 1001})
        b = baseline({"FLASH": 1000, "rom_report": 1000, "ram_report": 100}, threshold=0)
        self.assertEqual(1, len(delta.compare(m, b)))

    def test_the_report_totals_are_compared_as_well_as_the_regions(self):
        m = measurement({"FLASH": 1000}, rom_report=1100, ram_report=110)
        messages = delta.compare(m, baseline({"FLASH": 1000, "rom_report": 1000, "ram_report": 100}))
        self.assertEqual(2, len(messages))
        self.assertIn("rom_report", messages[0] + messages[1])
        self.assertIn("ram_report", messages[0] + messages[1])

    def test_a_metric_without_a_baseline_is_reported(self):
        m = measurement({"FLASH": 1000, "OCRAM": 8})
        messages = delta.compare(m, baseline({"FLASH": 1000, "rom_report": 1000, "ram_report": 100}))
        self.assertEqual(1, len(messages))
        self.assertIn("OCRAM", messages[0])
        self.assertIn("no baseline", messages[0])

    def test_a_baseline_metric_that_was_not_measured_is_reported(self):
        m = measurement({"FLASH": 1000})
        b = baseline({"FLASH": 1000, "OCRAM": 0, "rom_report": 1000, "ram_report": 100})
        messages = delta.compare(m, b)
        self.assertEqual(1, len(messages))
        self.assertIn("OCRAM", messages[0])
        self.assertIn("not measured", messages[0])

    def test_a_configuration_without_a_baseline_is_reported_once(self):
        m = measurement({"FLASH": 1000}, config="other")
        messages = delta.compare(m, baseline({"FLASH": 1000}))
        self.assertEqual(1, len(messages))
        self.assertIn("other", messages[0])
        self.assertIn("no baseline", messages[0])

    def test_the_fixture_measurement_against_the_fixture_baseline_reports_ram_only(self):
        m = json.loads((FIXTURES / "budget-measurement.json").read_text())
        b = json.loads((FIXTURES / "budget-baseline.json").read_text())
        messages = delta.compare(m, b)
        self.assertEqual(1, len(messages), messages)
        self.assertIn("base RAM", messages[0])
        self.assertIn("+2.10%", messages[0])

    def test_the_table_lists_every_metric_with_its_change(self):
        m = measurement({"FLASH": 1020}, rom_report=990)
        text = delta.table(m, baseline({"FLASH": 1000, "rom_report": 1000, "ram_report": 100}))
        self.assertIn("| FLASH | 1000 | 1020 | +20 | +2.00% |", text)
        self.assertIn("| rom_report | 1000 | 990 | -10 | -1.00% |", text)
        self.assertIn("| ram_report | 100 | 100 | +0 | +0.00% |", text)

    def test_the_baseline_entry_holds_the_measured_values(self):
        m = measurement({"FLASH": 1020, "RAM": 7}, rom_report=990, ram_report=5)
        self.assertEqual({"FLASH": 1020, "RAM": 7, "rom_report": 990, "ram_report": 5}, delta.baseline_entry(m))


class CommandLine(unittest.TestCase):
    def run_delta(self, m, b):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        measurement_path = pathlib.Path(directory.name) / "m.json"
        baseline_path = pathlib.Path(directory.name) / "b.json"
        measurement_path.write_text(json.dumps(m))
        baseline_path.write_text(b if isinstance(b, str) else json.dumps(b))
        return subprocess.run(
            [sys.executable, str(DELTA), "--measurement", str(measurement_path), "--baseline", str(baseline_path)],
            capture_output=True, text=True,
        )

    def test_a_reported_growth_exits_zero_and_says_it_is_advisory(self):
        result = self.run_delta(measurement({"FLASH": 1100}),
                                baseline({"FLASH": 1000, "rom_report": 1000, "ram_report": 100}))
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("warning: base FLASH", result.stdout)
        self.assertIn("advisory", result.stdout)
        self.assertIn("| FLASH | 1000 | 1100 | +100 | +10.00% |", result.stdout)
        self.assertIn('"FLASH": 1100', result.stdout)

    def test_no_growth_exits_zero(self):
        result = self.run_delta(measurement({"FLASH": 1000}),
                                baseline({"FLASH": 1000, "rom_report": 1000, "ram_report": 100}))
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertNotIn("warning:", result.stdout)
        self.assertIn("base: no metric grew by 2% or more", result.stdout)

    def test_an_unreadable_baseline_exits_two(self):
        result = self.run_delta(measurement({"FLASH": 1000}), "{ not json")
        self.assertEqual(2, result.returncode)
        self.assertIn("error:", result.stderr)


class DeclaredBaseline(unittest.TestCase):
    def setUp(self):
        self.baseline = json.loads((BUDGETS / "baseline.json").read_text())
        self.limits = json.loads((BUDGETS / "limits.json").read_text())

    def test_the_threshold_is_two_percent(self):
        self.assertEqual(2, self.baseline["warn_increase_percent"])

    def test_every_configuration_with_limits_has_a_baseline_of_every_region_and_report(self):
        self.assertEqual(list(self.limits["min_free_percent"]), list(self.baseline["used"]))
        for config, regions in self.limits["min_free_percent"].items():
            with self.subTest(config=config):
                self.assertEqual(set(regions) | {"rom_report", "ram_report"}, set(self.baseline["used"][config]))
                self.assertTrue(all(isinstance(v, int) and v >= 0 for v in self.baseline["used"][config].values()))


class BudgetScript(unittest.TestCase):
    """scripts/ci/budget.sh prints the delta before the blocking limit check, and the delta never stops it."""

    def setUp(self):
        self.lines = (ROOT / "scripts" / "ci" / "budget.sh").read_text().splitlines()

    def index_of(self, fragment):
        return next(i for i, line in enumerate(self.lines) if fragment in line)

    def test_the_delta_runs_against_the_committed_baseline_before_the_limit_check(self):
        start = self.index_of("scripts/framework/budgets/delta.py")
        self.assertLess(start, self.index_of("scripts/framework/budgets/check.py"))
        call = " ".join(self.lines[start:start + 3])
        self.assertIn("crux/tests/framework/fixture/image/budgets/baseline.json", call)

    def test_a_failing_delta_does_not_stop_the_job(self):
        start = self.index_of("scripts/framework/budgets/delta.py")
        call = " ".join(self.lines[start:start + 3])
        self.assertIn("|| echo", call)


if __name__ == "__main__":
    unittest.main()
