# SPDX-License-Identifier: Apache-2.0
"""The repository rules state the licence identifier policy and protect every file that defines a check.

CONTRIBUTING.md asks for the SPDX licence identifier line in each first-party file that a pull request
adds or changes, in the forms that scripts/framework/check_spdx.py requires. AGENTS.md lists the root
Jenkinsfile among the protected paths, because it defines the Jenkins checks.
"""

import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts" / "framework"))

import check_spdx  # noqa: E402


def section(path, heading):
    text = (ROOT / path).read_text(encoding="utf-8")
    match = re.search(rf"^## {re.escape(heading)}\n(.*?)(?=^## |\Z)", text, re.M | re.S)
    return " ".join(match.group(1).split()) if match else ""


class LicenceIdentifierPolicy(unittest.TestCase):
    def setUp(self):
        self.body = section("CONTRIBUTING.md", "Security and licence")

    def test_added_and_changed_files_need_the_line(self):
        self.assertIn("that a pull request adds or changes", self.body)
        self.assertIn("first-party C, header, CMake, Kconfig, Python and shell file", self.body)

    def test_untouched_files_are_not_swept(self):
        self.assertIn("Do not change a file only to add the line", self.body)

    def test_third_party_files_keep_their_headers(self):
        self.assertIn("Third-party, vendored and generated files keep their upstream headers", self.body)

    def test_the_forms_are_the_ones_the_check_requires(self):
        self.assertIn(f"`{check_spdx.C_HEADER}`", self.body)
        self.assertIn(f"`{check_spdx.HASH_HEADER}`", self.body)
        self.assertIn("second line after a shebang", self.body)

    def test_it_says_where_a_check_enforces_it(self):
        self.assertIn("`scripts/framework/check_spdx.py`", self.body)
        self.assertIn("the reviewer checks the rest", self.body)


class ProtectedPaths(unittest.TestCase):
    def test_the_root_jenkinsfile_is_protected(self):
        self.assertTrue((ROOT / "Jenkinsfile").is_file())
        body = section("AGENTS.md", "Protected paths")
        self.assertRegex(body, r"- `\.github/`, `Jenkinsfile`, `scripts/`(?:(?! - ).)*which define the checks")


if __name__ == "__main__":
    unittest.main()
