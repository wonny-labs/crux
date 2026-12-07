# SPDX-License-Identifier: Apache-2.0
"""The framework's repository-wide checks cover the framework's paths, not all of Crux (ADR-0032)."""

import json
import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts" / "framework"))

import analyze_host  # noqa: E402
import check_spdx  # noqa: E402
import framework_trees  # noqa: E402
import ci_map  # noqa: E402


class Trees(unittest.TestCase):
    @ci_map.needs_workflows
    def test_this_repository_gives_the_framework_paths_only(self):
        specs = framework_trees.pathspecs(ROOT)
        for tree in ("framework", framework_trees.APPLICATION, "tests/framework", "scripts/framework"):
            self.assertIn(tree, specs)
        self.assertIn(framework_trees.WORKFLOWS, specs)
        for crux in ("components", "zephyr", "tests", "scripts", "docs"):
            self.assertNotIn(crux, specs)

    def test_the_ci_scripts_of_the_framework_jobs_stay_in_the_framework_paths(self):
        # They moved from scripts/framework/ci to scripts/ci, which the other Crux CI files share; the
        # framework's own checks (secret scan, SPDX, names) still cover them by name.
        own = {f"scripts/ci/{name}" for name in ci_map.FRAMEWORK_CI_FILES if name not in ci_map.SHARED_CI_FILES}
        self.assertEqual(own, {tree for tree in framework_trees.TREES if tree.startswith("scripts/ci/")})
        specs = framework_trees.pathspecs(ROOT)
        for path in own:
            with self.subTest(path=path):
                self.assertTrue((ROOT / path).is_file())
                self.assertIn(path, specs)
        self.assertNotIn("scripts/ci", specs)

    def test_a_tree_without_framework_paths_is_checked_whole(self):
        with tempfile.TemporaryDirectory() as directory:
            self.assertEqual([], framework_trees.pathspecs(directory))


class Copy(unittest.TestCase):
    """The secret scan and the include checks run over a copy of the framework's tracked files."""

    def make_repo(self, directory):
        repo = pathlib.Path(directory) / "repo"
        for name in ("framework/a.c", "components/b.c", "tests/framework/c.py", "tests/d.py",
                     ".gitleaksignore"):
            (repo / name).parent.mkdir(parents=True, exist_ok=True)
            (repo / name).write_text("x\n")
        subprocess.run(["git", "-C", str(repo), "init", "-q"], check=True)
        subprocess.run(["git", "-C", str(repo), "add", "-A"], check=True)
        (repo / "framework" / "untracked.c").write_text("x\n")
        return repo

    def test_the_copy_holds_only_the_tracked_framework_files_at_their_paths(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = self.make_repo(directory)
            target = pathlib.Path(directory) / "copy"
            target.mkdir()
            root = framework_trees.copy(repo, target)
            self.assertEqual(target, root)
            names = sorted(p.relative_to(target).as_posix() for p in target.rglob("*") if p.is_file())
            self.assertEqual([".gitleaksignore", "framework/a.c", "tests/framework/c.py"], names)

    def test_a_tree_without_framework_paths_is_used_in_place(self):
        with tempfile.TemporaryDirectory() as directory:
            target = pathlib.Path(directory) / "copy"
            target.mkdir()
            self.assertEqual(pathlib.Path(directory), framework_trees.copy(directory, target))
            self.assertEqual([], list(target.iterdir()))

    def test_the_command_line_prints_the_folder_to_scan(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = self.make_repo(directory)
            target = pathlib.Path(directory) / "copy"
            target.mkdir()
            result = subprocess.run(
                [sys.executable, str(ROOT / "scripts" / "framework" / "framework_trees.py"),
                 "--copy", str(target)], cwd=repo, capture_output=True, text=True)
            self.assertEqual(0, result.returncode, result.stderr)
            self.assertEqual(str(target), result.stdout.strip())
            self.assertTrue((target / "framework" / "a.c").is_file())
            self.assertFalse((target / "components").exists())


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

    def test_the_analysed_database_sources_are_framework_sources_only(self):
        # A Zephyr build of the framework compiles Crux's components too; Crux's own analysis covers them.
        entries = [{"directory": str(ROOT), "file": str(ROOT / name), "command": "cc"}
                   for name in ("framework/src/startup.c", "components/thread/ports/zephyr/thread_native.c",
                                "tests/framework/host/fuzz/fuzz_driver.c")]
        with tempfile.TemporaryDirectory() as directory:
            database = pathlib.Path(directory) / "compile_commands.json"
            database.write_text(json.dumps(entries))
            names = [p.relative_to(ROOT).as_posix() for p in analyze_host.database_sources(database, ROOT)]
        self.assertEqual(["framework/src/startup.c", "tests/framework/host/fuzz/fuzz_driver.c"], names)


if __name__ == "__main__":
    unittest.main()
