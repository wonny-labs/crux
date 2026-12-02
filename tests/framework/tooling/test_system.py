# SPDX-License-Identifier: Apache-2.0
"""Checks of Crux System as the framework uses it through the boundary, and of the findings notes of the
former system configuration (docs/framework/findings/s4-system-composition.md and its wording)."""

import pathlib
import re
import sys
import tempfile
import subprocess
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts" / "framework"))

import check_boundary  # noqa: E402
import fake_crux  # noqa: E402


def c_code(path):
    """A C file without its comments."""
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", pathlib.Path(path).read_text(), flags=re.S)


def includes(path):
    return re.findall(r"^\s*#\s*include\s*([<\"][^>\"]+[>\"])", c_code(path), re.M)



def assert_crux_commit_in_history(case, sha):
    """The Crux commit that a record names is part of this repository's history (ADR-0032 M7).

    The framework used to pin Crux at that commit in its own west.yml; with the framework in this
    repository the pin is gone and the commit is an ancestor instead."""
    shallow = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--is-shallow-repository"],
                             capture_output=True, text=True).stdout.strip()
    if shallow == "true":
        case.skipTest("shallow clone: the ancestry needs the full history (fetch-depth: 0)")
    result = subprocess.run(["git", "-C", str(ROOT), "merge-base", "--is-ancestor", sha, "HEAD"],
                            capture_output=True, text=True)
    case.assertEqual(0, result.returncode, f"{sha} is not in the history of HEAD")

class SystemSources(unittest.TestCase):
    """Crux System through the boundary: the framework uses <crux/system.h> only."""

    def test_the_sources_pass_the_boundary_check_against_a_crux_that_publishes_system(self):
        # The headers come from tests/framework/tooling/fake_crux.py, which also lists the Access and web headers
        # that the composition zone includes, so this fixture publishes them too.
        with tempfile.TemporaryDirectory() as directory:
            crux = fake_crux.publish(directory)
            self.assertEqual([], check_boundary.check(ROOT, crux))

    def test_the_other_trees_still_refuse_every_zephyr_header_that_system_uses_natively(self):
        # System needs <zephyr/drivers/watchdog.h>, <zephyr/drivers/hwinfo.h> and
        # <zephyr/sys/reboot.h> inside Crux. A product never needs them, and no zone lists them.
        for header in ("zephyr/drivers/watchdog.h", "zephyr/drivers/hwinfo.h",
                       "zephyr/sys/reboot.h", "fsl_wdog.h"):
            for tree in ("tests/framework/fixture/image/src", "framework/src", "framework/compose", "framework/ports/zephyr", "framework/include"):
                with tempfile.TemporaryDirectory() as directory:
                    path = pathlib.Path(directory) / tree / "x.c"
                    path.parent.mkdir(parents=True)
                    path.write_text(f"#include <{header}>\n")
                    found = check_boundary.check(directory)
                    self.assertEqual([header], [v.include for v in found], f"{tree}: {header}")

    def test_a_private_system_header_fails_in_every_tree(self):
        for name in ("crux/system_zephyr.h", "crux/system_port.h", "system_port.h"):
            for tree in ("tests/framework/fixture/image/src", "framework/src", "framework/compose", "framework/ports/zephyr"):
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
    NOTE = ROOT / "docs" / "framework" / "findings" / "s4-system-composition.md"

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

    # Approved behaviour change: the board column is on the status page, the roadmap, the findings links are in
    # the findings index, and the row per capability is in the capabilities reference, which the README links.
    def test_the_roadmap_lists_the_watchdog_in_base_and_never_run_on_a_board(self):
        self.assertIn("(capabilities.md)", (ROOT / "docs" / "framework" / "repository-readme.md").read_text())
        reference = (ROOT / "docs" / "framework" / "capabilities.md").read_text()
        # The watchdog of health supervision is a service of the base image.
        self.assertRegex(reference, r"(?m)^\|[^|\n]*watchdog[^|\n]*\|\s*`base`\s*\|")
        roadmap = (ROOT / "docs" / "framework" / "roadmap.md").read_text()
        row = re.search(r"^\|\s*`base`\s*\|.*$", roadmap, re.M)
        self.assertIsNotNone(row)
        self.assertIn("not run", row.group(0))
        self.assertIn("s4-system-composition.md", (ROOT / "docs" / "framework" / "findings" / "README.md").read_text())

    def test_the_findings_index_names_system(self):
        # Approved change (one documentation set, 2026-12-02): the framework change log is deleted (ADR-0008 O8);
        # the findings index names the former system configuration.
        self.assertIn("`system`", (ROOT / "docs" / "framework" / "findings" / "README.md").read_text())

    def test_the_crux_commit_of_the_note_is_in_the_history(self):
        assert_crux_commit_in_history(self, "bf9a0bb1fbc0b8cec48e311fc2dedff40096ba1d")


class SystemStartFailureWording(unittest.TestCase):
    """A failed start does not always mean that no watchdog runs. Crux can fail after the native
    start was attempted, with the outcome unknown, and then WDOG1 may run unfed."""

    def words(self, path):
        return " ".join(pathlib.Path(path).read_text().split())

    def test_the_findings_row_for_a_failed_start_no_longer_says_it_always_means_no_watchdog(self):
        text = self.words(ROOT / "docs" / "framework" / "findings" / "s4-system-composition.md")
        row = re.search(r"\| A start that fails \|[^|]*\|", text)
        self.assertIsNotNone(row)
        self.assertNotIn("the workload runs without a watchdog", row.group(0))
        self.assertIn("CRUX_ERR_OUT_OF_RANGE", row.group(0))
        self.assertIn("CRUX_ERR_NOT_SUPPORTED", row.group(0))

    def test_the_note_records_the_possible_reset_loop_and_the_supervision_it_needs(self):
        text = self.words(ROOT / "docs" / "framework" / "findings" / "s4-system-composition.md")
        self.assertIn("keep resetting", text)
        self.assertIn("supervised and time-limited", text)
        self.assertIn("armed before workload_thread_start", text)


class SystemWordingFixes(unittest.TestCase):
    def test_the_findings_note_carries_no_line_counts_that_a_later_edit_makes_wrong(self):
        text = (ROOT / "docs" / "framework" / "findings" / "s4-system-composition.md").read_text()
        self.assertNotIn("| Lines |", text)
        self.assertNotIn("wc -l", text)

    def test_the_findings_note_carries_no_line_counts_of_the_overlay_and_the_fragment(self):
        text = " ".join((ROOT / "docs" / "framework" / "findings" / "s4-system-composition.md").read_text().split())
        self.assertNotRegex(text, r"\d+ lines each")
        self.assertIn("The composition proper is the fragment and the overlay.", text)

    def test_the_findings_say_which_refused_feeds_fault_and_which_do_not(self):
        text = " ".join((ROOT / "docs" / "framework" / "findings" / "s4-system-composition.md").read_text().split())
        self.assertIn("without moving the lifecycle to faulted", text)

if __name__ == "__main__":
    unittest.main()
