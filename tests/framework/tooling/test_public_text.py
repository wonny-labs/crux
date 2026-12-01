# SPDX-License-Identifier: Apache-2.0
"""Public files must not point at planning documents that readers cannot see."""

import pathlib
import re
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts" / "framework"))

import framework_trees  # noqa: E402
# The framework's paths (framework_trees.py); Crux's own pages have Crux's own checks.
# As before the move, the tooling tests and the template check, which spell the markers, are not.
PUBLIC = tuple(t for t in framework_trees.TREES if t != "tests/framework") + tuple(
    p.relative_to(ROOT).as_posix() for p in sorted((ROOT / "tests" / "framework").iterdir())
    if p.is_dir() and p.name not in ("tooling", "template")) + tuple(
    p.relative_to(ROOT).as_posix() for p in sorted((ROOT / ".github" / "workflows").glob("framework-*.yml")))
PRIVATE_REFERENCE = re.compile(r"\b(?:OD|WD)[0-9]+\b|skeleton plan|work package", re.IGNORECASE)


def scan(root, names):
    offenders = []
    for name in names:
        path = root / name
        files = [path] if path.is_file() else sorted(p for p in path.rglob("*") if p.is_file())
        for file in files:
            for number, line in enumerate(file.read_text(errors="replace").splitlines(), 1):
                if PRIVATE_REFERENCE.search(line):
                    offenders.append(f"{file.relative_to(root)}:{number}: {line.strip()}")
    return offenders


class PublicText(unittest.TestCase):
    def test_no_reference_to_a_private_planning_document(self):
        self.assertEqual([], scan(ROOT, PUBLIC))

    def test_the_contribution_guide_is_scanned_and_exists(self):
        self.assertIn("docs/framework", PUBLIC)
        self.assertTrue((ROOT / "docs" / "framework" / "contributing.md").is_file())

    def test_a_private_reference_in_the_contribution_guide_is_found(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            phrase = "see the " + "work" + " package"
            (root / "CONTRIBUTING.md").write_text(f"fine line\n{phrase}\n")
            found = scan(root, ("CONTRIBUTING.md",))
        self.assertEqual([f"CONTRIBUTING.md:2: {phrase}"], found)


if __name__ == "__main__":
    unittest.main()
