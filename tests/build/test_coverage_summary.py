"""Check scripts/coverage-summary.py, which turns gcovr JSON reports into a per-component table.

Without --fail-under-line the output is advisory: it groups by component directory, merges
several reports of the same file, ignores non-code lines, and never fails on a coverage figure.
With --fail-under-line it is the Host coverage gate: the line total of each named area (the
first directory of a path, such as components/ for Core and framework/) must reach the
threshold, and a named area with no lines fails, so a missing build cannot pass the gate.
"""
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/coverage-summary.py"


def load():
    spec = importlib.util.spec_from_file_location("coverage_summary", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def line(number, count, branches=(), **extra):
    entry = {"line_number": number, "count": count,
             "branches": [{"count": c} for c in branches]}
    entry.update(extra)
    return entry


def report(*files):
    return {"gcovr/format_version": "0.6", "files": [{"file": name, "lines": lines}
                                                      for name, lines in files]}


class SummaryTest(unittest.TestCase):
    def setUp(self):
        self.module = load()

    def test_groups_by_component_directory(self):
        data = report(
            ("components/file/a.c", [line(1, 1), line(2, 0)]),
            ("components/file/b.c", [line(1, 3)]),
            ("components/time/t.c", [line(1, 0)]),
            ("samples/x/main.c", [line(1, 1)]),
        )
        table = self.module.summarise([data])
        self.assertEqual((2, 3), table["file"]["lines"])
        self.assertEqual((0, 1), table["time"]["lines"])
        self.assertEqual((1, 1), table["samples"]["lines"])

    def test_counts_branches_taken(self):
        data = report(("components/file/a.c", [line(1, 2, branches=[1, 0, 4]), line(2, 1)]))
        table = self.module.summarise([data])
        self.assertEqual((2, 3), table["file"]["branches"])

    def test_ignores_non_code_and_excluded_lines(self):
        data = report(("components/file/a.c", [
            line(1, 1),
            line(2, 0, **{"gcovr/noncode": True}),
            line(3, 0, **{"gcovr/excluded": True}),
        ]))
        self.assertEqual((1, 1), self.module.summarise([data])["file"]["lines"])

    def test_merging_reports_counts_a_line_once_and_covered_if_any_run_hit_it(self):
        first = report(("components/file/a.c", [line(1, 1, branches=[1, 0]), line(2, 0)]))
        second = report(("components/file/a.c", [line(1, 0, branches=[0, 2]), line(2, 5)]))
        table = self.module.summarise([first, second])
        self.assertEqual((2, 2), table["file"]["lines"])
        self.assertEqual((2, 2), table["file"]["branches"])

    def test_percentage_of_nothing_is_a_dash_not_an_error(self):
        self.assertEqual("-", self.module.percent(0, 0))
        self.assertEqual("50.0%", self.module.percent(1, 2))

    def test_markdown_has_one_row_per_component_and_a_total(self):
        data = report(("components/file/a.c", [line(1, 1), line(2, 0)]),
                      ("components/time/t.c", [line(1, 1)]))
        text = self.module.markdown("Host", self.module.summarise([data]))
        self.assertIn("### Host", text)
        self.assertIn("| file | 1 / 2 (50.0%) | - |", text)
        self.assertIn("| time | 1 / 1 (100.0%) | - |", text)
        self.assertIn("| **total** | 2 / 3 (66.7%) | - |", text)
        self.assertIn("no threshold applies to a row", text)

    def test_command_line_reads_files_and_exits_zero_even_at_zero_percent(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "coverage.json"
            path.write_text(json.dumps(report(("components/file/a.c", [line(1, 0)]))))
            result = subprocess.run([sys.executable, "-I", str(SCRIPT), "--title", "Host", str(path)],
                                    capture_output=True, text=True)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("| file | 0 / 1 (0.0%) | - |", result.stdout)

    def test_command_line_reports_a_missing_or_broken_input_as_failure(self):
        with tempfile.TemporaryDirectory() as directory:
            broken = Path(directory) / "broken.json"
            broken.write_text("{")
            for argument in (str(Path(directory) / "absent.json"), str(broken)):
                with self.subTest(argument=argument):
                    result = subprocess.run([sys.executable, "-I", str(SCRIPT), argument],
                                            capture_output=True, text=True)
                    self.assertNotEqual(0, result.returncode)


def gate(directory, data, *arguments):
    path = Path(directory) / "coverage.json"
    path.write_text(json.dumps(data))
    return subprocess.run([sys.executable, "-I", str(SCRIPT), *arguments, str(path)],
                          capture_output=True, text=True)


def lines_of(name, hit, total):
    return (name, [line(n, 1 if n <= hit else 0) for n in range(1, total + 1)])


AREAS = ("--area", "components", "--area", "framework")


class GateTest(unittest.TestCase):
    def setUp(self):
        self.module = load()

    def test_an_area_is_the_first_directory_of_a_path(self):
        self.assertEqual("components", self.module.area("components/file/a.c"))
        self.assertEqual("framework", self.module.area("framework/src/startup.c"))

    def test_every_area_at_or_above_the_threshold_passes(self):
        data = report(lines_of("components/file/a.c", 96, 100), lines_of("framework/src/b.c", 97, 100))
        with tempfile.TemporaryDirectory() as directory:
            result = gate(directory, data, "--fail-under-line", "96", *AREAS)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("| components | 96 / 100 (96.0%) | pass |", result.stdout)
        self.assertIn("| framework | 97 / 100 (97.0%) | pass |", result.stdout)

    def test_one_area_below_fails_even_when_the_combined_total_passes(self):
        # 1950 of 2000 is 97.5 % in total, but framework alone is 95 %: each area must pass.
        data = report(lines_of("components/file/a.c", 1855, 1900), lines_of("framework/src/b.c", 95, 100))
        with tempfile.TemporaryDirectory() as directory:
            result = gate(directory, data, "--fail-under-line", "96", *AREAS)
        self.assertEqual(2, result.returncode, result.stdout + result.stderr)
        self.assertIn("| framework | 95 / 100 (95.0%) | FAIL |", result.stdout)
        self.assertIn("framework", result.stderr)

    def test_just_below_the_threshold_fails(self):
        data = report(lines_of("components/file/a.c", 9599, 10000), lines_of("framework/src/b.c", 1, 1))
        with tempfile.TemporaryDirectory() as directory:
            result = gate(directory, data, "--fail-under-line", "96", *AREAS)
        self.assertEqual(2, result.returncode, result.stdout + result.stderr)

    def test_a_named_area_without_lines_fails(self):
        data = report(lines_of("components/file/a.c", 100, 100))
        with tempfile.TemporaryDirectory() as directory:
            result = gate(directory, data, "--fail-under-line", "96", *AREAS)
        self.assertEqual(2, result.returncode, result.stdout + result.stderr)
        self.assertIn("| framework | - | FAIL |", result.stdout)

    def test_the_gate_needs_at_least_one_area(self):
        data = report(lines_of("components/file/a.c", 100, 100))
        with tempfile.TemporaryDirectory() as directory:
            result = gate(directory, data, "--fail-under-line", "96")
        self.assertNotEqual(0, result.returncode)

    def test_the_gate_table_states_the_threshold_and_is_not_advisory(self):
        data = report(lines_of("components/file/a.c", 100, 100), lines_of("framework/src/b.c", 1, 1))
        with tempfile.TemporaryDirectory() as directory:
            result = gate(directory, data, "--fail-under-line", "96", *AREAS)
        self.assertIn("at least 96 percent", result.stdout)
        self.assertNotIn("advisory", result.stdout.lower())


if __name__ == "__main__":
    unittest.main()
