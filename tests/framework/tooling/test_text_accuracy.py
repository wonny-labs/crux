# SPDX-License-Identifier: Apache-2.0
"""Statements in the documents and comments that a file of this repository can disprove."""

import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]


def scripts_row():
    for line in (ROOT / "docs" / "framework" / "architecture.md").read_text().splitlines():
        if line.startswith("| `scripts/framework/` |"):
            return line
    raise AssertionError("docs/framework/architecture.md has no row for scripts/framework/")


class ScriptsRow(unittest.TestCase):
    def test_the_row_names_every_file_in_scripts(self):
        row = scripts_row()
        files = sorted(p.name for p in (ROOT / "scripts" / "framework").iterdir() if p.is_file())
        self.assertTrue(files, "scripts/framework/ is empty")
        missing = [name for name in files if f"`{name}`" not in row]
        self.assertEqual([], missing, "docs/framework/architecture.md does not name these scripts")

    def test_the_row_names_no_script_that_does_not_exist(self):
        named = re.findall(r"`([A-Za-z0-9_.-]+\.(?:py|sh))`", scripts_row())
        for name in named:
            self.assertTrue((ROOT / "scripts" / "framework" / name).is_file(), f"{name} is not in scripts/framework/")


class ModuleSwitchComment(unittest.TestCase):
    """No file of the application sets CONFIG_CRUX_MODULE: it defaults to y when the module is present."""

    def test_no_file_of_the_application_sets_it(self):
        # The comment says that no file of this repository sets the switch. Comments do not count.
        files = [p for pattern in ("*.conf", "*.overlay", "*.cmake", "CMakeLists.txt")
                 for p in (ROOT / "tests" / "framework" / "fixture" / "image").rglob(pattern)]
        files += [p for p in (ROOT / "tests" / "framework").rglob("prj.conf")]
        setters = []
        for path in files:
            for line in path.read_text().splitlines():
                if line.lstrip().startswith("#"):
                    continue
                if re.search(r"\bCONFIG_CRUX_MODULE\b|\bCRUX_MODULE\b", line):
                    setters.append(f"{path.relative_to(ROOT)}: {line.strip()}")
        self.assertEqual([], setters)


if __name__ == "__main__":
    unittest.main()
