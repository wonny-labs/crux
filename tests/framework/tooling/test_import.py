# SPDX-License-Identifier: Apache-2.0
"""The framework is part of the crux module and stays optional (ADR-0032 M1, M7, F1).

The controller repository's history is imported with a merge, so its last main commit is an
ancestor of this tree. One Zephyr module, crux, carries the framework: the crux module's Kconfig
and CMake reach framework/, and the framework is off unless a product turns it on, so a Core-only
product builds what it built before the import.
"""

import pathlib
import re
import subprocess
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
CONTROLLER_MAIN = "c1dbd2e6200ec09b6c9c6ef0c4ba9e6ef18efde8"


def git(*args):
    return subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True, text=True)


def kconfig_block(text, symbol):
    """The lines of one menuconfig or config entry, up to the next entry or if/endif."""
    match = re.search(rf"^(?:menu)?config {symbol}\n(.*?)(?=^\S)", text, re.M | re.S)
    return match.group(1) if match else None


class HistoryImport(unittest.TestCase):
    def test_the_last_controller_main_commit_is_an_ancestor(self):
        if git("rev-parse", "--is-shallow-repository").stdout.strip() == "true":
            self.skipTest("shallow clone: the ancestry needs the full history (fetch-depth: 0)")
        result = git("merge-base", "--is-ancestor", CONTROLLER_MAIN, "HEAD")
        self.assertEqual(result.returncode, 0, f"{CONTROLLER_MAIN} is not an ancestor of HEAD")


class OneModule(unittest.TestCase):
    def test_one_zephyr_module_named_crux(self):
        named_crux = [n for n in git("ls-files", "*zephyr/module.yml").stdout.split()
                      if re.search(r"(?m)^name: crux$", (ROOT / n).read_text(encoding="utf-8"))]
        self.assertEqual(named_crux, ["zephyr/module.yml"])
        text = (ROOT / "zephyr/module.yml").read_text(encoding="utf-8")
        self.assertRegex(text, r"(?m)^name: crux$")
        self.assertNotIn("depends", text)

    def test_the_crux_kconfig_sources_the_framework(self):
        text = (ROOT / "zephyr/Kconfig").read_text(encoding="utf-8")
        self.assertRegex(text, r'(?m)^rsource "\.\./framework/Kconfig"$')

    def test_the_crux_cmake_adds_the_framework(self):
        text = (ROOT / "zephyr/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertRegex(text, r"add_subdirectory\(\s*\"\$\{CMAKE_CURRENT_LIST_DIR\}/\.\./framework\"")

    def test_no_file_names_the_old_module_symbol(self):
        found = git("grep", "-l", "ZEPHYR_CRUX_CONTROLLER_MODULE", "--", ".",
                    ":!docs/evidence", ":!docs/history", ":!docs/framework/findings",
                    ":!docs/framework/history", ":!docs/framework/changelog.md",
                    ":!tests/framework/tooling/test_import.py",
                    ":!tests/framework/tooling/test_framework_names.py").stdout.split()
        self.assertEqual(found, [])


class Optional(unittest.TestCase):
    def test_the_framework_symbol_defaults_to_off(self):
        block = kconfig_block((ROOT / "framework/Kconfig").read_text(encoding="utf-8"), "CRUX_FRAMEWORK")
        self.assertIsNotNone(block, "framework/Kconfig has no CRUX_FRAMEWORK entry")
        self.assertRegex(block, r"\bbool\b")
        self.assertNotRegex(block, r"(?m)^\s*default\s+y\b")
        self.assertNotRegex(block, r"(?m)^\s*(?:select|imply)\b")

    def test_only_the_starter_image_turns_the_framework_on_and_the_core_sample_does_not(self):
        # ADR-0032 M2: the starter image is framework based; the Core product sample stays Core only.
        self.assertIn("CONFIG_CRUX_FRAMEWORK=y", (ROOT / "templates/product/app/prj.conf").read_text().splitlines())
        found = git("grep", "-l", "CRUX_FRAMEWORK", "--", "samples/core_product").stdout.split()
        self.assertEqual(found, [])

    def test_no_crux_kconfig_selects_the_framework(self):
        found = git("grep", "-n", "-E", r"(select|imply)\s+CRUX_FRAMEWORK\b", "--", "zephyr", "components").stdout
        self.assertEqual(found, "")


class ImageIdentity(unittest.TestCase):
    def test_the_framework_cmake_reads_no_application_folder(self):
        text = (ROOT / "framework/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertNotIn("applications/", text)
        self.assertNotIn("tests/framework/fixture", text)
        self.assertNotIn("${crux_framework_root}/budgets", text)
        # The image identity uses the build helper of framework/cmake/ (ADR-0032 M2), not the budget collector.
        self.assertNotIn("scripts/framework/budgets", text)
        self.assertIn("${crux_framework_root}/framework/cmake/image_identity.cmake", text)


if __name__ == "__main__":
    unittest.main()
