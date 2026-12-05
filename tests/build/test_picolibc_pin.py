"""Check that the networking tests' Picolibc checkout takes its revision from west.yml.

west.yml pins Picolibc once. scripts/ci/west-framework.yml lists it again, and west crux-pins and
tests/framework/tooling/test_manifest.py keep that entry equal. scripts/bootstrap-networking-tests.sh
fetches its own checkout for the networking tests; it reads the revision from west.yml, so a pin
change cannot leave it behind. Only the standard library is used because host.yml runs this
directory without PyYAML.
"""
from pathlib import Path
import re
import subprocess
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/bootstrap-networking-tests.sh"


def west_revision():
    text = (REPO / "west.yml").read_text()
    match = re.search(r"- name: picolibc\n(?:\s+\w[\w-]*:.*\n)*?\s+revision: ([0-9a-f]{40})", text)
    assert match, "west.yml has no picolibc revision"
    return match.group(1)


class PicolibcPinTest(unittest.TestCase):
    def test_the_script_holds_no_revision_of_its_own(self):
        self.assertIsNone(re.search(r"\b[0-9a-f]{40}\b", SCRIPT.read_text()))

    def test_the_script_uses_the_revision_of_west_yml(self):
        result = subprocess.run(["bash", str(SCRIPT), "--revision"], capture_output=True, text=True,
                                env={"PATH": "/usr/bin:/bin", "CRUX_CACHE_DIR": "/nonexistent"})
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(west_revision(), result.stdout.strip())


if __name__ == "__main__":
    unittest.main()
