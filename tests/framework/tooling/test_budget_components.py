# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/framework/budgets/components.py, the advisory ROM and RAM table per area.

The fixtures follow the JSON that Zephyr's size_report writes for the rom_report and ram_report
targets (Zephyr v4.5.0 scripts/footprint/size_report, generate_any_tree() and the DictExporter
call in main()): {"symbols": <tree>, "total_size": N}, each node with name, identifier, size and
loc, terminal symbols also with address and section."""

import importlib.util
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
FIXTURES = pathlib.Path(__file__).resolve().parent / "fixtures" / "footprint"
SCRIPT = ROOT / "scripts" / "framework" / "budgets" / "components.py"

# Loaded by path: a plain "import components" can resolve to the top-level components/ folder.
_spec = importlib.util.spec_from_file_location("budget_components", SCRIPT)
components = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(components)

ROM_AREAS = {
    "components/time": 100,
    "components/system": 80,
    "framework": 90,
    "crux (other)": 30,
    "Zephyr (ZEPHYR_BASE)": 400,
    "modules/crypto/mbedtls": 120,
    "modules/crypto/tf-psa-crypto": 50,
    "Build folder (OUTPUT_DIR)": 20,
    "Outside the workspace (/)": 50,
    "(no paths)": 30,
    "(hidden)": 30,
}
RAM_AREAS = {
    "components/time": 40,
    "framework": 20,
    "Zephyr (ZEPHYR_BASE)": 200,
    "modules/crypto/mbedtls": 200,
    "(no paths)": 0,
    "(hidden)": 40,
}


def load(name):
    return json.loads((FIXTURES / name).read_text())


class Areas(unittest.TestCase):
    def test_rom_bytes_are_summed_per_area(self):
        self.assertEqual(ROM_AREAS, components.areas(load("rom.json")))

    def test_ram_bytes_are_summed_per_area(self):
        self.assertEqual(RAM_AREAS, components.areas(load("ram.json")))

    def test_every_byte_lands_in_exactly_one_area(self):
        for name in ("rom.json", "ram.json"):
            with self.subTest(report=name):
                report = load(name)
                self.assertEqual(report["total_size"], sum(components.areas(report).values()))

    def test_a_module_outside_modules_is_grouped_by_its_two_top_folders(self):
        report = {"total_size": 7, "symbols": {"name": "Root", "size": 7, "children": [
            {"name": "WORKSPACE", "size": 7, "children": [
                {"name": "bootloader", "size": 7, "children": [
                    {"name": "mcuboot", "size": 7, "children": [
                        {"name": "boot.c", "size": 7, "children": [
                            {"name": "boot_go", "size": 7, "address": 1, "section": "text"}]}]}]}]}]}}
        self.assertEqual({"bootloader/mcuboot": 7}, components.areas(report))

    def test_a_tree_without_the_top_nodes_counts_as_zephyr(self):
        # size_report drops ZEPHYR_BASE, OUTPUT_DIR and WORKSPACE when every source is under
        # ZEPHYR_BASE; the paths then hang from the root.
        report = {"total_size": 12, "symbols": {"name": "Root", "size": 12, "children": [
            {"name": "(no paths)", "size": 2, "children": [
                {"name": "memcpy", "size": 2, "address": 1, "section": "text"}]},
            {"name": "kernel", "size": 10, "children": [
                {"name": "sched.c", "size": 10, "children": [
                    {"name": "z_swap", "size": 10, "address": 2, "section": "text"}]}]},
            {"name": "(hidden)", "size": 0}]}}
        self.assertEqual({"(no paths)": 2, "Zephyr (ZEPHYR_BASE)": 10, "(hidden)": 0}, components.areas(report))

    def test_the_crux_folder_name_can_be_changed(self):
        report = load("rom.json")
        result = components.areas(report, crux_dir="modules")
        self.assertNotIn("components/time", result)
        self.assertEqual(170, result["modules (other)"])


class Table(unittest.TestCase):
    def test_the_table_has_one_row_per_area_and_the_totals(self):
        text = components.table(load("rom.json"), load("ram.json"))
        self.assertIn("| Area | ROM (B) | RAM (B) |", text)
        self.assertIn("| components/time | 100 | 40 |", text)
        self.assertIn("| components/system | 80 | 0 |", text)
        self.assertIn("| modules/crypto/mbedtls | 120 | 200 |", text)
        self.assertIn("| Total | 1000 | 500 |", text)
        self.assertEqual(len(set(ROM_AREAS) | set(RAM_AREAS)), sum(
            1 for line in text.splitlines()
            if line.startswith("| ") and not line.startswith(("| Area", "| Total", "|---"))))

    def test_the_crux_areas_come_first(self):
        rows = [line.split(" | ")[0][2:] for line in components.table(load("rom.json"), load("ram.json")).splitlines()
                if line.startswith("| ") and not line.startswith(("| Area", "|---"))]
        self.assertEqual(["components/time", "components/system", "framework", "crux (other)"], rows[:4])

    def test_a_difference_from_total_size_is_stated(self):
        rom = load("rom.json")
        rom["total_size"] = 990
        text = components.table(rom, load("ram.json"))
        self.assertIn("ROM: the areas sum to 1000 B, size_report total_size is 990 B", text)


class CommandLine(unittest.TestCase):
    def run_script(self, *files):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        for name in files:
            shutil.copy(FIXTURES / name, pathlib.Path(directory.name) / name)
        result = subprocess.run([sys.executable, str(SCRIPT), "--build-dir", directory.name],
                                capture_output=True, text=True)
        return result, directory.name

    def test_both_reports_print_the_table_and_exit_zero(self):
        result, _ = self.run_script("rom.json", "ram.json")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("| Total | 1000 | 500 |", result.stdout)
        self.assertIn("advisory", result.stdout)

    def test_a_missing_report_prints_one_line_naming_it_and_exits_zero(self):
        result, directory = self.run_script("rom.json")
        self.assertEqual(0, result.returncode, result.stderr)
        lines = (result.stdout + result.stderr).strip().splitlines()
        self.assertEqual(1, len(lines), lines)
        self.assertIn(str(pathlib.Path(directory) / "ram.json"), lines[0])

    def test_an_unreadable_report_prints_one_line_naming_it_and_exits_zero(self):
        result, directory = self.run_script("rom.json", "ram.json")
        (pathlib.Path(directory) / "rom.json").write_text("{ not json")
        result = subprocess.run([sys.executable, str(SCRIPT), "--build-dir", directory],
                                capture_output=True, text=True)
        self.assertEqual(0, result.returncode, result.stderr)
        lines = (result.stdout + result.stderr).strip().splitlines()
        self.assertEqual(1, len(lines), lines)
        self.assertIn(str(pathlib.Path(directory) / "rom.json"), lines[0])

    def test_a_report_without_a_symbol_tree_counts_as_unreadable(self):
        result, directory = self.run_script("rom.json", "ram.json")
        (pathlib.Path(directory) / "ram.json").write_text('{"total_size": 3}')
        result = subprocess.run([sys.executable, str(SCRIPT), "--build-dir", directory],
                                capture_output=True, text=True)
        self.assertEqual(0, result.returncode, result.stderr)
        lines = (result.stdout + result.stderr).strip().splitlines()
        self.assertEqual(1, len(lines), lines)
        self.assertIn("ram.json", lines[0])


class BudgetScript(unittest.TestCase):
    """scripts/ci/budget.sh prints the table in the Budget jobs, and the table never stops a job."""

    def setUp(self):
        self.lines = (ROOT / "scripts" / "ci" / "budget.sh").read_text().splitlines()

    def index_of(self, fragment):
        return next((i for i, line in enumerate(self.lines) if fragment in line), None)

    def call(self):
        start = self.index_of("scripts/framework/budgets/components.py")
        self.assertIsNotNone(start, "scripts/ci/budget.sh does not call components.py")
        end = start
        while self.lines[end].rstrip().endswith("\\"):
            end += 1
        return start, "\n".join(self.lines[start:end + 1])

    def run_call(self, python_body):
        """Run the call as budget.sh does (bash -eo pipefail), with python replaced by a function."""
        _, call = self.call()
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        summary = pathlib.Path(directory.name) / "summary.md"
        script = f"python() {{ {python_body}; }}\nbuild=crux/build/minimal\n{call}\necho after-the-table\n"
        result = subprocess.run(["bash", "-eo", "pipefail", "-c", script], capture_output=True, text=True,
                                cwd=directory.name, env={"PATH": "/usr/bin:/bin", "GITHUB_STEP_SUMMARY": str(summary)})
        return result, summary

    def test_the_table_reads_the_build_after_its_reports_and_before_the_limit_check(self):
        start, call = self.call()
        self.assertLess(self.index_of("-t ram_report"), start)
        self.assertLess(start, self.index_of("scripts/framework/budgets/check.py"))
        self.assertIn('--build-dir "$build"', call)

    def test_the_table_goes_to_the_log_and_the_job_summary(self):
        result, summary = self.run_call('echo "| Total | 1000 | 500 |"')
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("| Total | 1000 | 500 |", result.stdout)
        self.assertIn("| Total | 1000 | 500 |", summary.read_text())

    def test_a_failing_table_does_not_stop_the_job(self):
        result, _ = self.run_call("echo partial; return 3")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("after-the-table", result.stdout)


if __name__ == "__main__":
    unittest.main()
