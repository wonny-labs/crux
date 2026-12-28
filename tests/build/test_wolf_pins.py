"""Check that every current copy of the wolf pins equals west.yml.

west.yml pins wolfSSL, wolfSSH and wolfPSA. The bench image profile and the upstream reuse table repeat the pins, and
default CI never fetches the wolf stacks, so a copy that a pin move leaves behind would go unseen. The bench image takes
its wolf modules from the same west workspace, so its wolf pins move with west.yml. Its Mbed pins follow its own Zephyr
line and are not compared here. tests/build/test_bench_image_profile.py compares the profile with the table of its plan.
Only the standard library is used because host.yml runs this directory without PyYAML.
"""
from pathlib import Path
import re
import sys
import unittest

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tests/target"))
import bench_image  # noqa: E402  (needs the path above)

PROJECTS = ("wolfssl", "wolfssh", "wolfpsa")


def west_pin(project):
    text = (REPO / "west.yml").read_text(encoding="utf-8")
    match = re.search(rf"- name: {project}\n(?:\s+(?!- name:)\S+:.*\n)*?\s+revision: ([0-9a-f]{{40}}) # (v\S+)\n", text)
    assert match, f"west.yml has no revision with a version comment for {project}"
    return match.groups()


class WolfPins(unittest.TestCase):
    def test_the_bench_image_profile_has_the_wolf_revisions_of_west_yml(self):
        for project in PROJECTS:
            with self.subTest(project=project):
                self.assertEqual(west_pin(project)[0], bench_image.PINNED[project])

    def test_the_upstream_reuse_table_has_the_revision_and_the_version_of_west_yml(self):
        table = (REPO / "docs/upstream-reuse.md").read_text(encoding="utf-8")
        for name in ("wolfSSL", "wolfPSA"):
            with self.subTest(project=name):
                row = re.search(rf"^\| {name} \| `([0-9a-f]{{40}})`, (v\S+) \|", table, re.M)
                self.assertIsNotNone(row, f"no row for {name}")
                self.assertEqual(west_pin(name.lower()), row.groups())


if __name__ == "__main__":
    unittest.main()
