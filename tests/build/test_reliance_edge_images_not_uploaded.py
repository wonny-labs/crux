# SPDX-License-Identifier: Apache-2.0
"""Images that link the GPLv2 Reliance Edge source are test images: no CI artifact holds one.

The two runners that build such images write below build/zephyr. This compares every image and library name
in every folder of theirs with the upload paths of the Zephyr workflow and with the files that its evidence
step copies. The project's licence rule is in docs/emmc-reliance-composition.md.
"""

import re
import unittest
from fnmatch import fnmatch
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WORKFLOW = (ROOT / ".github/workflows/zephyr.yml").read_text()
RUNNERS = ("scripts/test-storage-emmc.sh", "scripts/test-file-emmc-compile.sh")
IMAGES = ("zephyr.exe", "zephyr.elf", "zephyr.bin", "zephyr.hex", "zephyr_pre0.elf", "zephyr.signed.bin",
          "libzephyr.a", "libcrux_fs_reliance_edge.a")
# Where a build puts them: a plain build folder, and a scenario folder of Twister.
BELOW = ("zephyr/", "zephyr/fs/reliance_edge/", "native_sim_native_64/host/tests/native/x/crux.x/zephyr/",
         "mimxrt1060_evk_B/zephyr/tests/zephyr/x/crux.x/zephyr/")


def pattern(glob):
    """A path pattern of actions/upload-artifact, where * stays in one folder and ** does not."""
    # The names that scripts/lib/board.sh makes from the board target start with the board.
    glob = re.sub(r"\$\{\{ env\.CRUX_BOARD_\w+ \}\}", "mimxrt1060*", glob)
    glob = re.sub(r"\$\{\{.*?\}\}", "*", glob)
    parts = re.split(r"(\*\*/|\*\*|\*)", glob.rstrip("/"))
    regex = "".join({"**/": "(?:.*/)?", "**": ".*", "*": "[^/]*"}.get(part, re.escape(part)) for part in parts)
    # A pattern that names a folder takes everything below it.
    return re.compile(regex + "(?:/.*)?")


def uploads(text):
    block = re.search(r"uses: actions/upload-artifact.*?\n( +)path: \|\n(.*?)(?=\n\1\S|\Z)", text, re.S)
    lines = [line.strip() for line in block.group(2).splitlines()]
    return [line.removeprefix("crux/") for line in lines if line and not line.startswith("#")]


def folders():
    names = set()
    for runner in RUNNERS:
        names |= set(re.findall(r"build/zephyr/([A-Za-z0-9_.-]+)", (ROOT / runner).read_text()))
    return sorted(names)


def uploaded(patterns, paths):
    compiled = [(text, pattern(text)) for text in patterns]
    return [(path, text) for path in paths for text, regex in compiled if regex.fullmatch(path)]


class ImagesNotUploaded(unittest.TestCase):
    def setUp(self):
        self.paths = [f"build/zephyr/{folder}/{below}{image}"
                      for folder in folders() for below in BELOW for image in IMAGES]

    def test_the_folders_are_found(self):
        for folder in ("twister-framework-reliance", "framework-reliance-entry", "framework-reliance-link",
                       "file-emmc-link", "twister-file-reliance"):
            self.assertIn(folder, folders())

    def test_no_upload_path_holds_an_image(self):
        self.assertGreater(len(uploads(WORKFLOW)), 20)
        self.assertEqual(uploaded(uploads(WORKFLOW), self.paths), [])

    def test_the_evidence_step_copies_no_image(self):
        step = WORKFLOW[WORKFLOW.index("name: Collect Twister evidence"):]
        step = step[:step.index("- name: ", 10)]
        names = re.findall(r"-name '([^']+)'", step)
        self.assertGreater(len(names), 5)
        self.assertEqual([(image, name) for image in IMAGES for name in names if fnmatch(image, name)], [])
        self.assertEqual([path for path in self.paths for glob in re.findall(r"-path '([^']+)'", step)
                          if fnmatch(path, glob)], [])

    def test_a_wider_upload_path_is_found(self):
        for wide in ("build/zephyr/", "build/zephyr/*/zephyr/zephyr.elf", "build/zephyr/twister-*/**/*.exe",
                     "build/zephyr/framework-*", "build/**"):
            with self.subTest(wide):
                self.assertNotEqual(uploaded([wide], self.paths), [])


if __name__ == "__main__":
    unittest.main()
