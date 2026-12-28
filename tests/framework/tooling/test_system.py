# SPDX-License-Identifier: Apache-2.0
"""Checks of Crux System as the framework uses it through the boundary, and of the pages that present the
watchdog of the base image."""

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
        # <zephyr/sys/reboot.h> inside Crux. A product never needs them. Only the adapter zone lists
        # one of them, the reset, for the fatal error handler: crux_system_reset() refuses interrupt
        # context.
        for header in ("zephyr/drivers/watchdog.h", "zephyr/drivers/hwinfo.h",
                       "zephyr/sys/reboot.h", "fsl_wdog.h"):
            for tree in ("tests/framework/fixture/image/src", "framework/src", "framework/compose", "framework/ports/zephyr", "framework/include"):
                allowed = (tree, header) == ("framework/ports/zephyr", "zephyr/sys/reboot.h")
                with tempfile.TemporaryDirectory() as directory:
                    path = pathlib.Path(directory) / tree / "x.c"
                    path.parent.mkdir(parents=True)
                    path.write_text(f"#include <{header}>\n")
                    found = check_boundary.check(directory)
                    self.assertEqual([] if allowed else [header], [v.include for v in found],
                                     f"{tree}: {header}")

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
    """Approved change (owner decision of 2 December 2026): the findings note of the former system
    configuration is deleted, and with it the tests that read it."""

    # Approved behaviour change: the board column is on the status page, the roadmap, and the row per capability
    # is in the capabilities reference, which the README links.
    def test_the_roadmap_lists_the_watchdog_in_base_and_no_published_board_record(self):
        self.assertIn("(capabilities.md)", (ROOT / "docs" / "framework" / "repository-readme.md").read_text())
        reference = (ROOT / "docs" / "framework" / "capabilities.md").read_text()
        # The watchdog of health supervision is a service of the base image.
        self.assertRegex(reference, r"(?m)^\|[^|\n]*watchdog[^|\n]*\|\s*`base`\s*\|")
        roadmap = (ROOT / "docs" / "framework" / "roadmap.md").read_text()
        row = re.search(r"^\|\s*`base`\s*\|.*$", roadmap, re.M)
        self.assertIsNotNone(row)
        self.assertIn("no published board record of the services", row.group(0))

    def test_the_crux_commit_of_the_note_is_in_the_history(self):
        assert_crux_commit_in_history(self, "bf9a0bb1fbc0b8cec48e311fc2dedff40096ba1d")



if __name__ == "__main__":
    unittest.main()
