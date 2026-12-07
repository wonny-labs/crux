# SPDX-License-Identifier: Apache-2.0
"""Checks of scripts/framework/check_include_domains.py, the run of the Crux product include check
over the framework's files.

The checker templates/product/check_domain_includes.py and the style kit wrapper
templates/product/style/check-includes.sh are files of this repository (ADR-0032). The script runs
the two files of this tree, or one given file, over a copy of the framework's tracked files only.
Nothing is downloaded and no hash is pinned: a change of either file is checked as part of the
change itself. The tests build a fake tree in a temporary directory and use no network.
"""

import ast
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "scripts" / "framework" / "check_include_domains.py"
CHECKER = "templates/product/check_domain_includes.py"
WRAPPER = "templates/product/style/check-includes.sh"

# A stand-in checker that prints each file it can see from its working directory, and reports a
# violation when a file VIOLATION exists there.
LISTING_CHECKER = """\
import os, pathlib, sys
print("checker " + " ".join(sys.argv[1:]))
for top, dirs, files in os.walk("."):
    dirs[:] = [d for d in dirs if d != ".git"]
    for name in files:
        print("seen " + os.path.relpath(os.path.join(top, name), "."))
if pathlib.Path("framework/VIOLATION").exists():
    print("framework/src/a.c:1: forbidden include")
    sys.exit(1)
"""

LISTING_WRAPPER = """\
#!/usr/bin/env bash
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
echo "wrapper in $(git rev-parse --show-toplevel)"
exec "${PYTHON:-python3}" "$here/../check_domain_includes.py"
"""


class Tree:
    """A temporary repository with framework and Crux files and the two checker files in the tree."""

    def __init__(self, test, checker=LISTING_CHECKER, wrapper=LISTING_WRAPPER):
        directory = tempfile.TemporaryDirectory()
        test.addCleanup(directory.cleanup)
        base = pathlib.Path(directory.name)
        self.repo = base / "crux"
        files = {"framework/src/a.c": "int x;\n", "components/sync/b.c": "int x;\n",
                 "tests/framework/c.c": "int x;\n", "tests/sync/d.c": "int x;\n"}
        if checker is not None:
            files[CHECKER] = checker
        if wrapper is not None:
            files[WRAPPER] = wrapper
        for name, text in files.items():
            (self.repo / name).parent.mkdir(parents=True, exist_ok=True)
            (self.repo / name).write_text(text)
        self.kit = base / "kit"
        (self.kit / "style").mkdir(parents=True)
        self.checker = self.kit / "check_domain_includes.py"
        self.checker.write_text(LISTING_CHECKER)
        self.wrapper = self.kit / "style" / "check-includes.sh"
        self.wrapper.write_text(LISTING_WRAPPER)

    def commit(self):
        subprocess.run(["git", "-C", str(self.repo), "init", "-q"], check=True)
        subprocess.run(["git", "-C", str(self.repo), "add", "-A"], check=True)
        return self

    def run(self, *args):
        return subprocess.run([sys.executable, str(SCRIPT), "--repo", str(self.repo), *args],
                              capture_output=True, text=True)


def assert_framework_only(case, result):
    case.assertEqual(0, result.returncode, result.stdout + result.stderr)
    case.assertIn("seen framework/src/a.c", result.stdout)
    case.assertIn("seen tests/framework/c.c", result.stdout)
    case.assertNotIn("components/sync/b.c", result.stdout)
    case.assertNotIn("tests/sync/d.c", result.stdout)


class InTreeFiles(unittest.TestCase):
    """Without an option the script runs the checker, then the wrapper, of this tree."""

    def test_the_checker_then_the_wrapper_run_over_the_framework_files(self):
        result = Tree(self).commit().run()
        assert_framework_only(self, result)
        self.assertIn("checker --product .", result.stdout)
        self.assertLess(result.stdout.index("checker --product ."), result.stdout.index("wrapper in"))

    def test_a_violation_fails_the_run(self):
        tree = Tree(self)
        (tree.repo / "framework" / "VIOLATION").write_text("")
        result = tree.commit().run()
        self.assertEqual(1, result.returncode)
        self.assertIn("forbidden include", result.stdout)
        self.assertNotIn("wrapper in", result.stdout)

    def test_a_missing_checker_fails_with_its_path_before_anything_runs(self):
        result = Tree(self, checker=None).commit().run()
        self.assertEqual(2, result.returncode)
        self.assertIn(CHECKER, result.stderr)
        self.assertNotIn("wrapper in", result.stdout)

    def test_no_pin_and_no_download_is_needed(self):
        self.assertFalse((ROOT / "scripts" / "framework" / "include-check-pins.json").exists())
        text = SCRIPT.read_text()
        for word in ("sha256", "CHECK_COMMIT", "crux-root", "include-check-pins"):
            self.assertNotIn(word, text, word)


class ScriptRules(unittest.TestCase):
    def test_the_script_uses_no_network_module(self):
        text = SCRIPT.read_text()
        for module in ("urllib", "http.client", "socket", "requests", "curl"):
            self.assertNotIn(module, text, module)

    def test_the_script_imports_no_third_party_module(self):
        names = set()
        for node in ast.walk(ast.parse(SCRIPT.read_text())):
            if isinstance(node, ast.Import):
                names.update(alias.name.split(".")[0] for alias in node.names)
            elif isinstance(node, ast.ImportFrom):
                names.add(node.module.split(".")[0])
        stdlib = {"argparse", "os", "pathlib", "shutil", "subprocess", "sys", "tempfile"}
        # framework_trees is this repository's own module beside the script, with only reviewed
        # standard modules of its own.
        local = {"framework_trees"}
        self.assertTrue(names)
        self.assertEqual(set(), names - stdlib - local, "import outside the reviewed standard modules")
        trees = ast.parse((SCRIPT.parent / "framework_trees.py").read_text())
        self.assertEqual(set(), {alias.name for node in ast.walk(trees) if isinstance(node, ast.Import)
                                 for alias in node.names} - stdlib)
        self.assertFalse([node for node in ast.walk(trees) if isinstance(node, ast.ImportFrom)])


class GivenFiles(unittest.TestCase):
    """--checker or --wrapper runs one given file only, over the same copy of the framework's files."""

    def setUp(self):
        self.tree = Tree(self).commit()

    def test_the_given_checker_sees_only_the_framework_files(self):
        result = self.tree.run("--checker", str(self.tree.checker))
        assert_framework_only(self, result)
        self.assertNotIn("wrapper in", result.stdout)

    def test_the_given_wrapper_runs_in_the_framework_copy(self):
        result = self.tree.run("--wrapper", str(self.tree.wrapper))
        assert_framework_only(self, result)
        self.assertNotIn(f"wrapper in {self.tree.repo.resolve()}\n", result.stdout)

    def test_a_failing_given_checker_fails_the_run(self):
        self.tree.checker.write_text("import sys\nprint('forbidden include')\nsys.exit(1)\n")
        result = self.tree.run("--checker", str(self.tree.checker))
        self.assertEqual(1, result.returncode)
        self.assertIn("forbidden include", result.stdout)

    def test_a_given_file_that_does_not_exist_fails_before_anything_runs(self):
        result = self.tree.run("--checker", str(self.tree.kit / "missing.py"))
        self.assertEqual(2, result.returncode)
        self.assertIn("missing.py", result.stderr)


class RealCheckout(unittest.TestCase):
    """The real check runs the two files of this tree over the framework's files."""

    def test_the_check_passes_on_this_repository(self):
        result = subprocess.run([sys.executable, str(SCRIPT)], capture_output=True, text=True,
                                cwd=ROOT, env=dict(os.environ))
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
