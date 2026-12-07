"""Checks that every west pin and every current statement of the west version match one pin.

The Dev Container's Dockerfile holds the pin. Every `west==<version>` in a tracked file and every
"west <version>" in a current document must name the same version. Recorded results keep the
version that ran, so the evidence records, the baseline, the history pages and the run records
listed in HISTORICAL are not checked. Nothing is installed or run.
"""
from pathlib import Path
import re
import subprocess
import unittest

REPO = Path(__file__).resolve().parents[2]
SOURCE = ".devcontainer/Dockerfile"
PIN = re.compile(r"\bwest==([0-9][0-9A-Za-z.+!-]*[0-9A-Za-z])")
# "west 1.5.0", "west v1.5.0", "`west` 1.5.0" and the `west --version` output "West version: v1.5.0".
PROSE = re.compile(r"\bwest`? (?:version: )?v?([0-9]+\.[0-9]+\.[0-9]+)\b", re.IGNORECASE)
# Recorded results: they state the version that ran, which a later pin does not change.
RECORDS = ("docs/evidence/", "docs/baseline.md", "docs/implementation-status.md")
# Lines of current documents that record a past run or a source read at a stated version.
HISTORICAL = {
    "docs/product-composition.md": ("A throwaway proof of concept built one small application",),
    "docs/rt1170-evk-a1-feasibility.md": ("| Toolchain and tools |",),
    "docs/messaging-validation.md": ("EVKB target: `mimxrt1060_evk@B//qspi`",),
    "docs/vendor-kits.md": ("read in source",),
    "docs/decisions/0004-product-composition-of-management-services.md": ("by the Controller session",),
}


def source_pin():
    found = PIN.findall((REPO / SOURCE).read_text(encoding="utf-8"))
    if len(found) != 1:
        raise AssertionError(f"{SOURCE} must pin west exactly once, found {found}")
    return found[0]


def tracked_text_files():
    names = subprocess.run(["git", "ls-files", "-z"], cwd=REPO, check=True, capture_output=True).stdout
    for name in names.decode().split("\0"):
        if not name or name.startswith(RECORDS) or "/history/" in name:
            continue
        path = REPO / name
        if not path.is_file():
            continue
        try:
            yield name, path.read_text(encoding="utf-8")
        except UnicodeDecodeError:
            continue


def is_historical(name, line):
    return any(marker in line for marker in HISTORICAL.get(name, ()))


class WestPinTest(unittest.TestCase):
    maxDiff = None

    def test_every_install_pins_the_version_of_the_dev_container(self):
        pin = source_pin()
        stale = [f"{name}:{number}: west=={version}"
                 for name, text in tracked_text_files()
                 for number, line in enumerate(text.splitlines(), 1)
                 for version in PIN.findall(line)
                 if version != pin and not is_historical(name, line)]
        self.assertEqual([], stale, f"west pins that differ from {SOURCE} (west=={pin})")

    def test_every_current_statement_names_the_version_of_the_dev_container(self):
        pin = source_pin()
        stale = [f"{name}:{number}: west {version}"
                 for name, text in tracked_text_files()
                 for number, line in enumerate(text.splitlines(), 1)
                 for version in PROSE.findall(line)
                 if version != pin and not is_historical(name, line)]
        self.assertEqual([], stale, f"statements of the west version that differ from {SOURCE} (west {pin})")

    def test_each_historical_marker_still_matches_a_line(self):
        # A marker that no longer matches would hide nothing, so the list stays accurate.
        for name, markers in HISTORICAL.items():
            text = (REPO / name).read_text(encoding="utf-8")
            for marker in markers:
                with self.subTest(name=name, marker=marker):
                    self.assertIn(marker, text)


if __name__ == "__main__":
    unittest.main()
