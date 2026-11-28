# SPDX-License-Identifier: Apache-2.0
"""Checks of Crux System as the framework uses it through the boundary, and of the findings notes of the
former system configuration (docs/findings/s4-system-composition.md and its wording)."""

import json
import pathlib
import re
import sys
import tempfile
import unittest

import yaml

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "budgets"))
sys.path.insert(0, str(ROOT / "scripts"))

import check  # noqa: E402
import check_boundary  # noqa: E402
import ci_map  # noqa: E402
import fake_crux  # noqa: E402

WORKFLOWS = ROOT / ".github" / "workflows"
BOARD = "mimxrt1060_evk@B//qspi"

REGIONS = {"FLASH", "RAM", "ITCM", "DTCM", "OCRAM", "OCRAM2", "IDT_LIST"}
APP_SRC = ROOT / "app" / "src"


def c_code(path):
    """A C file without its comments."""
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", pathlib.Path(path).read_text(), flags=re.S)


def includes(path):
    return re.findall(r"^\s*#\s*include\s*([<\"][^>\"]+[>\"])", c_code(path), re.M)


def code_lines(path):
    return [line.split("#", 1)[0] for line in pathlib.Path(path).read_text().splitlines()]


def conf_options(path):
    options = {}
    for line in pathlib.Path(path).read_text().splitlines():
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            name, value = line.split("=", 1)
            options[name.strip()] = value.strip()
    return options


class SystemSources(unittest.TestCase):
    """Crux System through the boundary: the framework uses <crux/system.h> only."""

    def test_the_sources_pass_the_boundary_check_against_a_crux_that_publishes_system(self):
        # The headers come from tests/tooling/fake_crux.py, which also lists the Access and web headers
        # that the composition zone includes, so this fixture publishes them too.
        with tempfile.TemporaryDirectory() as directory:
            crux = fake_crux.publish(directory)
            self.assertEqual([], check_boundary.check(ROOT, crux))

    def test_the_other_trees_still_refuse_every_zephyr_header_that_system_uses_natively(self):
        # System needs <zephyr/drivers/watchdog.h>, <zephyr/drivers/hwinfo.h> and
        # <zephyr/sys/reboot.h> inside Crux. A product never needs them, and no zone lists them.
        for header in ("zephyr/drivers/watchdog.h", "zephyr/drivers/hwinfo.h",
                       "zephyr/sys/reboot.h", "fsl_wdog.h"):
            for tree in ("app/src", "framework/src", "framework/compose", "framework/os", "include"):
                with tempfile.TemporaryDirectory() as directory:
                    path = pathlib.Path(directory) / tree / "x.c"
                    path.parent.mkdir(parents=True)
                    path.write_text(f"#include <{header}>\n")
                    found = check_boundary.check(directory)
                    self.assertEqual([header], [v.include for v in found], f"{tree}: {header}")

    def test_a_private_system_header_fails_in_every_tree(self):
        for name in ("crux/system_zephyr.h", "crux/system_port.h", "system_port.h"):
            for tree in ("app/src", "framework/src", "framework/compose", "framework/os"):
                with tempfile.TemporaryDirectory() as directory:
                    path = pathlib.Path(directory) / tree / "x.c"
                    path.parent.mkdir(parents=True)
                    angle = f"<{name}>" if name.startswith("crux/") else f'"{name}"'
                    path.write_text(f"#include {angle}\n")
                    crux = pathlib.Path(directory) / "crux"
                    header = crux / "components" / "system" / "include" / "crux" / "system.h"
                    header.parent.mkdir(parents=True)
                    header.write_text("")
                    found = check_boundary.check(directory, crux)
                    self.assertEqual(1, len(found), f"{tree}: {name}")


class SystemFindings(unittest.TestCase):
    NOTE = ROOT / "docs" / "findings" / "s4-system-composition.md"

    def test_the_findings_note_exists_and_uses_the_three_labels(self):
        text = self.NOTE.read_text()
        for label in ("Measured", "Inferred", "Open"):
            self.assertIn(label, text)

    def test_the_note_says_nothing_ran_on_a_board_and_names_the_pinned_revision(self):
        text = " ".join(self.NOTE.read_text().split())
        self.assertIn("Nothing ran on a board", text)
        self.assertIn("37c92b18b44b7dfb95c2109f036f23d00f05cb4c", text)

    def test_the_note_records_that_the_simulator_cannot_show_a_feed_cycle(self):
        text = " ".join(self.NOTE.read_text().split())
        self.assertIn("a feed cycle", text)
        self.assertIn("system_binding.c", text)

    # Approved behaviour change: CI ran at the merge commit of system and its results were read from the job
    # logs, so the rows that said "not yet known" now record them, with the revision and the source. The
    # claim about the board stays.
    def test_the_note_records_the_ci_results_with_their_revision_and_source(self):
        text = self.NOTE.read_text()
        words = " ".join(text.split())
        self.assertIn("**Recorded**", text)
        self.assertIn("9a906b1", words)
        self.assertIn("read from the GitHub job logs", words)
        self.assertNotIn("not yet known", text)
        for claim in ("CI job \"S4 build", "CI job \"Budget S4", "CI job \"S1 (native_sim"):
            line = next(line for line in text.splitlines() if claim in line)
            self.assertIn("Recorded", line)
        budget = next(line for line in text.splitlines() if "CI job \"Budget S4" in line)
        self.assertIn("45236", budget)
        self.assertIn("22720", budget)
        scenarios = next(line for line in text.splitlines() if "CI job \"S1 (native_sim" in line)
        self.assertIn("24 of 24", scenarios)

    def test_the_note_keeps_its_board_row_open(self):
        line = next(line for line in self.NOTE.read_text().splitlines() if "on a board" in line and line.startswith("|"))
        self.assertIn("not run", line)
        self.assertIn("Open", line)

    # Approved behaviour change: the board column left the README for the status page, the roadmap, and the
    # findings links for the findings index; the README keeps one row per capability.
    def test_the_roadmap_lists_system_as_built_and_never_run_on_a_board(self):
        readme = (ROOT / "README.md").read_text()
        self.assertRegex(readme, r"(?m)^\|[^|\n]*Crux System[^|\n]*\|\s*`system`\s*\|")
        roadmap = (ROOT / "docs" / "roadmap.md").read_text()
        row = re.search(r"^\|\s*`system`\s*\|.*$", roadmap, re.M)
        self.assertIsNotNone(row)
        self.assertIn("not run", row.group(0))
        self.assertIn("s4-system-composition.md", (ROOT / "docs" / "findings" / "README.md").read_text())

    def test_the_changelog_names_system(self):
        self.assertIn("`system`", (ROOT / "CHANGELOG.md").read_text())

    def test_the_manifest_pins_the_approved_commit(self):
        manifest = (ROOT / "west.yml").read_text()
        self.assertIn("revision: cb0c0847a86563d5d713f5d617a617cc68c7ddf0", manifest)


class SystemStartFailureWording(unittest.TestCase):
    """A failed start does not always mean that no watchdog runs. Crux can fail after the native
    start was attempted, with the outcome unknown, and then WDOG1 may run unfed."""

    def words(self, path):
        return " ".join(pathlib.Path(path).read_text().split())

    def test_the_findings_row_for_a_failed_start_no_longer_says_it_always_means_no_watchdog(self):
        text = self.words(ROOT / "docs" / "findings" / "s4-system-composition.md")
        row = re.search(r"\| A start that fails \|[^|]*\|", text)
        self.assertIsNotNone(row)
        self.assertNotIn("the workload runs without a watchdog", row.group(0))
        self.assertIn("CRUX_ERR_OUT_OF_RANGE", row.group(0))
        self.assertIn("CRUX_ERR_NOT_SUPPORTED", row.group(0))

    def test_the_note_records_the_possible_reset_loop_and_the_supervision_it_needs(self):
        text = self.words(ROOT / "docs" / "findings" / "s4-system-composition.md")
        self.assertIn("keep resetting", text)
        self.assertIn("supervised and time-limited", text)
        self.assertIn("armed before workload_thread_start", text)


class SystemWordingFixes(unittest.TestCase):
    def test_the_findings_note_carries_no_line_counts_that_a_later_edit_makes_wrong(self):
        text = (ROOT / "docs" / "findings" / "s4-system-composition.md").read_text()
        self.assertNotIn("| Lines |", text)
        self.assertNotIn("wc -l", text)

    def test_the_findings_note_carries_no_line_counts_of_the_overlay_and_the_fragment(self):
        text = " ".join((ROOT / "docs" / "findings" / "s4-system-composition.md").read_text().split())
        self.assertNotRegex(text, r"\d+ lines each")
        self.assertIn("The composition proper is the fragment and the overlay.", text)

    def test_the_findings_say_which_refused_feeds_fault_and_which_do_not(self):
        text = " ".join((ROOT / "docs" / "findings" / "s4-system-composition.md").read_text().split())
        self.assertIn("without moving the lifecycle to faulted", text)

if __name__ == "__main__":
    unittest.main()
