# SPDX-License-Identifier: Apache-2.0
"""Checks of the composition zone of File (framework/compose) and of the findings note of the former file
configuration."""

import pathlib
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]


def code_lines(path):
    return [line.split("#", 1)[0] for line in pathlib.Path(path).read_text().splitlines()]



class FileBuildFiles(unittest.TestCase):
    def test_the_zone_library_is_the_only_target_that_links_the_composition_interface(self):
        zone = "\n".join(code_lines(ROOT / "framework" / "compose" / "CMakeLists.txt"))
        self.assertRegex(zone, r"target_link_libraries\(crux_framework_compose PRIVATE[^)]*crux::file_zephyr")
        for path in sorted(ROOT.glob("applications/managed_controller/**/CMakeLists.txt")):
            if path.parent.name == "compose":
                continue
            self.assertNotIn("crux::file_zephyr", "\n".join(code_lines(path)), str(path))

    def test_the_zone_adds_no_include_path(self):
        for line in code_lines(ROOT / "framework" / "compose" / "CMakeLists.txt"):
            for word in ("include_directories", "-include", "-I"):
                self.assertNotIn(word, line, line.strip())

    def test_the_zone_takes_sources_from_its_own_directory_only(self):
        for line in code_lines(ROOT / "framework" / "compose" / "CMakeLists.txt"):
            if "add_library" in line or "target_sources" in line:
                self.assertNotIn("..", line, line.strip())


class FileFindings(unittest.TestCase):
    NOTE = ROOT / "docs" / "framework" / "findings" / "s3-file-composition.md"

    def test_the_findings_note_exists_and_uses_both_labels(self):
        text = self.NOTE.read_text()
        self.assertIn("Measured", text)
        self.assertIn("Inferred", text)


if __name__ == "__main__":
    unittest.main()
