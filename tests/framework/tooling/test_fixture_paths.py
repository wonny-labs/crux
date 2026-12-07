# SPDX-License-Identifier: Apache-2.0
"""The base image is a test fixture, and templates/product/app is the one starter image.

ADR-0032 M2 allows no applications/ folder and names templates/product/app/ the one starter image.
The base image is tests/framework/fixture/image, next to the fixture application of the scenarios
(fixture.c, fixture.h), which keeps its own place. The framework's former product template fixture,
tests/framework/fixture/product_template, is gone.

A check that reads a fixed folder skips a folder that does not exist, so every folder that the
framework checks name must exist: otherwise a check passes in silence over nothing.
"""

import pathlib
import re
import subprocess
import sys
import tempfile
import tomllib
import unittest

import yaml

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts" / "framework"))

import check_board_names  # noqa: E402
import check_boundary  # noqa: E402
import check_template  # noqa: E402
import framework_trees  # noqa: E402

IMAGE = "tests/framework/fixture/image"
PRODUCT_TEMPLATE = "templates/product/app"
OLD_TEMPLATE_FIXTURE = "tests/framework/fixture/product_template"
CHECKS = ROOT / "scripts" / "ci" / "checks.toml"


def tracked(*paths):
    out = subprocess.run(["git", "-C", str(ROOT), "ls-files", "--", *paths],
                         capture_output=True, text=True, check=True).stdout
    return out.split()


class Layout(unittest.TestCase):
    def test_no_applications_folder_and_no_framework_product_template_folder(self):
        self.assertEqual(tracked("applications"), [])
        self.assertEqual(tracked("templates/framework-product"), [])
        self.assertFalse((ROOT / "applications").exists())

    def test_the_base_image_is_a_fixture(self):
        for name in ("CMakeLists.txt", "Kconfig", "prj.conf", "conf/base.conf", "src/main.c",
                     "src/composition.c", "budgets/limits.json", "boards/net.overlay"):
            with self.subTest(name=name):
                self.assertTrue((ROOT / IMAGE / name).is_file())

    def test_the_starter_image_is_templates_product_app(self):
        for name in ("CMakeLists.txt", "prj.conf", "src/main.c", "src/app.c", "testcase.yaml"):
            with self.subTest(name=name):
                self.assertTrue((ROOT / PRODUCT_TEMPLATE / name).is_file())

    def test_the_former_template_fixture_and_its_pin_script_are_gone(self):
        self.assertEqual(tracked(OLD_TEMPLATE_FIXTURE), [])
        self.assertEqual(tracked("scripts/framework/pin_template.py"), [])

    def test_the_fixture_application_keeps_its_place(self):
        self.assertEqual(sorted(tracked("tests/framework/fixture/fixture.*")),
                         ["tests/framework/fixture/fixture.c", "tests/framework/fixture/fixture.h"])


class CheckedFoldersExist(unittest.TestCase):
    def test_framework_trees(self):
        self.assertEqual(framework_trees.APPLICATION, IMAGE)
        self.assertEqual(framework_trees.TEMPLATE, PRODUCT_TEMPLATE)
        for tree in framework_trees.TREES:
            with self.subTest(tree=tree):
                self.assertTrue((ROOT / tree).exists())

    def test_boundary_rules_and_module_trees(self):
        self.assertEqual(check_boundary.TEMPLATE_ROOT, PRODUCT_TEMPLATE)
        for name in [rule.directory for rule in check_boundary.RULES] + list(check_boundary.MODULE_TREES):
            with self.subTest(tree=name):
                self.assertTrue((ROOT / name).is_dir())

    def test_board_name_check_build_file(self):
        self.assertEqual(check_board_names.APP_BUILD_FILE, f"{IMAGE}/CMakeLists.txt")
        self.assertTrue((ROOT / check_board_names.APP_BUILD_FILE).is_file())

    def test_template_check_default_folder(self):
        self.assertEqual(check_template.DEFAULT_ROOT, ROOT / PRODUCT_TEMPLATE)
        self.assertTrue(check_template.DEFAULT_ROOT.is_dir())

    def test_ci_selection_paths(self):
        data = tomllib.loads(CHECKS.read_text())
        patterns = list(data["selection"]["escalate"])
        for group in ("components", "scopes"):
            for name, values in data[group].items():
                if name.startswith("framework-"):
                    patterns += values
        for pattern in patterns:
            prefix = pattern.lstrip("!").split("*", 1)[0]
            if not prefix or (prefix.startswith(".github/") and not (ROOT / ".github").is_dir()):
                continue
            with self.subTest(pattern=pattern):
                self.assertTrue((ROOT / prefix).exists(), f"{pattern}: {prefix} does not exist")

    def test_the_moved_folders_keep_their_ci_components(self):
        components = tomllib.loads(CHECKS.read_text())["components"]
        self.assertIn(f"{IMAGE}/src/**", components["framework-product"])
        # The image belongs to no other component, as before the move, and the starter image to none.
        self.assertIn(f"!{IMAGE}/**", components["framework-scenarios"])
        for name, patterns in components.items():
            with self.subTest(component=name):
                self.assertFalse([p for p in patterns if p.lstrip("!").startswith("templates/")])


class TwisterRunsOnlyTheScenarios(unittest.TestCase):
    """The template's first test is the product's, run by the template job in the product's own workspace.

    It lives in templates/product/app, outside tests/framework, so the runs over the scenarios need no
    tag filter to leave it out."""

    def tags(self, path):
        data = yaml.safe_load(path.read_text())
        found = set((data.get("common") or {}).get("tags") or [])
        for test in (data.get("tests") or {}).values():
            found |= set(test.get("tags") or [])
        return found

    def test_only_the_template_test_carries_the_product_tag(self):
        self.assertIn("product", self.tags(ROOT / PRODUCT_TEMPLATE / "testcase.yaml"))
        for path in sorted((ROOT / "tests" / "framework").rglob("testcase.yaml")):
            with self.subTest(path=path.relative_to(ROOT).as_posix()):
                self.assertNotIn("product", self.tags(path))

    def test_no_twister_run_of_the_scenarios_needs_a_tag_filter(self):
        runs = [check["run"] for check in tomllib.loads(CHECKS.read_text())["check"]]
        calls = [m.group(0) for run in runs
                 for m in re.finditer(r"west twister(?:[^\n]*\\\n)*[^\n]*", run)
                 if re.search(r"-T crux/tests/framework(?:\s|$)", m.group(0))]
        self.assertGreaterEqual(len(calls), 3)
        for call in calls:
            with self.subTest(call=call):
                self.assertNotIn("--exclude-tag", call)


class NestedFixtureTrees(unittest.TestCase):
    """A tree inside another checked tree is checked by its own rule only."""

    def run_check(self, files):
        with tempfile.TemporaryDirectory() as directory:
            repo = pathlib.Path(directory)
            (repo / "framework" / "include" / "crux").mkdir(parents=True)
            (repo / "framework" / "include" / "crux" / "app.h").write_text("/* interface */\n")
            for name, text in files.items():
                (repo / name).parent.mkdir(parents=True, exist_ok=True)
                (repo / name).write_text(text)
            return check_boundary.check(repo)

    def test_a_violation_in_the_image_is_reported_once(self):
        found = self.run_check({
            "tests/framework/fixture/fixture.c": "#include <crux/app.h>\n",
            f"{IMAGE}/src/main.c": "#include <vendor/board.h>\n",
        })
        self.assertEqual([(v.path, v.include) for v in found], [(f"{IMAGE}/src/main.c", "vendor/board.h")])

    def test_the_image_keeps_its_own_rule(self):
        found = self.run_check({f"{IMAGE}/src/main.c": "#include <zephyr/kernel.h>\n"})
        self.assertEqual([(v.path, v.reason) for v in found], [(f"{IMAGE}/src/main.c", "Zephyr header")])

    def test_the_template_keeps_its_own_rule(self):
        found = self.run_check({f"{PRODUCT_TEMPLATE}/src/main.c": "#include <zephyr/kernel.h>\n"})
        self.assertEqual([(v.path, v.reason) for v in found],
                         [(f"{PRODUCT_TEMPLATE}/src/main.c", "Zephyr header")])

    def test_the_fixture_application_cannot_include_a_nested_tree_header(self):
        found = self.run_check({
            "tests/framework/fixture/fixture.c": '#include "image/src/composition.h"\n',
            f"{IMAGE}/src/composition.h": "/* image */\n",
        })
        self.assertEqual([(v.path, v.include) for v in found],
                         [("tests/framework/fixture/fixture.c", "image/src/composition.h")])


if __name__ == "__main__":
    unittest.main()
