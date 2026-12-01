# SPDX-License-Identifier: Apache-2.0
"""The framework's repository-wide checks cover the framework's paths, not all of Crux (ADR-0032)."""

import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts" / "framework"))

import analyze_host  # noqa: E402
import check_spdx  # noqa: E402
import framework_trees  # noqa: E402


class Trees(unittest.TestCase):
    def test_this_repository_gives_the_framework_paths_only(self):
        specs = framework_trees.pathspecs(ROOT)
        for tree in ("framework", framework_trees.APPLICATION, "tests/framework", "scripts/framework"):
            self.assertIn(tree, specs)
        self.assertIn(framework_trees.WORKFLOWS, specs)
        for crux in ("components", "zephyr", "tests", "scripts", "docs"):
            self.assertNotIn(crux, specs)

    def test_a_tree_without_framework_paths_is_checked_whole(self):
        with tempfile.TemporaryDirectory() as directory:
            self.assertEqual([], framework_trees.pathspecs(directory))


class SpdxScope(unittest.TestCase):
    def test_the_spdx_check_lists_framework_files_and_no_crux_file(self):
        names = check_spdx.list_files(ROOT)
        self.assertIn("framework/src/startup.c", names)
        self.assertFalse([n for n in names if n.startswith(("components/", "zephyr/", ".devcontainer/"))])



class AnalysisScope(unittest.TestCase):
    def test_the_not_analysed_list_counts_framework_sources_and_no_crux_source(self):
        names = [p.relative_to(ROOT).as_posix() for p in analyze_host.tracked_sources(ROOT)]
        self.assertIn("framework/src/startup.c", names)
        self.assertFalse([n for n in names if n.startswith(("components/", "samples/", "tests/build/"))])


if __name__ == "__main__":
    unittest.main()
