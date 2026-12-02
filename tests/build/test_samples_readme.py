#!/usr/bin/env python3
"""Keep the classification table of samples/README.md in step with the samples/ tree."""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SAMPLES = ROOT / "samples"


def listed_folders(text):
    """Folders named in the first column of the table under "## Classification"."""
    folders = set()
    body = text.split("\n## Classification\n", 1)[1]
    table = body.lstrip("\n").split("\n\n", 1)[0]  # the table right after the heading
    for line in table.splitlines():
        cells = line.split("|")
        if len(cells) < 3 or not line.startswith("| `"):
            continue
        for name in re.findall(r"`([^`]+/)`", cells[1]):
            folders.add(name.rstrip("/"))
    return folders


def application_folders():
    """Every folder under samples/ with its own sample.yaml or testcase.yaml."""
    found = set()
    for pattern in ("sample.yaml", "testcase.yaml"):
        for path in SAMPLES.rglob(pattern):
            found.add(path.parent.relative_to(SAMPLES).as_posix())
    return found


class SamplesReadme(unittest.TestCase):
    def setUp(self):
        self.listed = listed_folders((SAMPLES / "README.md").read_text(encoding="utf-8"))

    def test_every_listed_folder_exists(self):
        missing = sorted(f for f in self.listed if not (SAMPLES / f).is_dir())
        self.assertEqual([], missing)

    def test_every_application_is_listed(self):
        unlisted = sorted(f for f in application_folders()
                          if f not in self.listed and f.split("/")[0] not in self.listed)
        self.assertEqual([], unlisted)

    def test_test_only_scenarios_and_board_images_live_in_the_test_guide(self):
        # One home: the test guide lists them, the samples overview links there.
        samples = (SAMPLES / "README.md").read_text(encoding="utf-8")
        guide = (ROOT / "tests" / "suites.md").read_text(encoding="utf-8")
        self.assertNotIn("tests/board_images/", samples)
        # Approved change (one documentation set, 2026-12-02): the per-suite text moved to tests/suites.md.
        self.assertIn("../tests/suites.md#test-only-scenarios-and-board-test-images", samples)
        self.assertIn("\n## Test-only scenarios and board test images\n", guide)
        for image in sorted(p.name for p in (ROOT / "tests" / "board_images").iterdir() if p.is_dir()):
            with self.subTest(image=image):
                self.assertIn(f"`tests/board_images/{image}/`", guide)

    def test_every_web_example_has_a_readme(self):
        examples = [p for p in (SAMPLES / "web").iterdir() if p.is_dir()]
        self.assertTrue(examples)
        missing = sorted(p.name for p in examples if not (p / "README.md").is_file())
        self.assertEqual([], missing)


if __name__ == "__main__":
    unittest.main()
