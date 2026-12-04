# SPDX-License-Identifier: Apache-2.0
"""Public files must not point at planning documents that readers cannot see."""

import pathlib
import re
import tempfile
import unittest
import ci_map  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[3]
# The framework's files at their paths in the Crux repository. The rest of the repository is Crux's own.
PUBLIC = (
    "scripts/framework", "tests/framework/fixture/image", "docs/framework", "framework",
    "templates/product/app",
    # The tooling tests name the private terms to refuse them, so they stay out.
    *sorted(str(d.relative_to(ROOT)) for d in (ROOT / "tests" / "framework").iterdir()
            if d.is_dir() and d.name != "tooling"),
    *sorted(str(p.relative_to(ROOT)) for p in (ROOT / ".github" / "workflows").glob("framework*.yml")),
)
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

    @ci_map.needs_workflows
    def test_the_contribution_guide_is_scanned_and_exists(self):
        self.assertIn("docs/framework", PUBLIC)
        self.assertTrue((ROOT / "docs" / "framework" / "contributing.md").is_file())
        self.assertIn(".github/workflows/framework.yml", PUBLIC)

    def test_a_private_reference_in_the_contribution_guide_is_found(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            phrase = "see the " + "work" + " package"
            (root / "CONTRIBUTING.md").write_text(f"fine line\n{phrase}\n")
            found = scan(root, ("CONTRIBUTING.md",))
        self.assertEqual([f"CONTRIBUTING.md:2: {phrase}"], found)


if __name__ == "__main__":
    unittest.main()
