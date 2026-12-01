# SPDX-License-Identifier: Apache-2.0
"""Check the ignore file of the secret scan (scripts/framework/ci/secret-scan.sh).

Gitleaks skips a finding whose fingerprint (file:rule:line for a scan of a folder) is in
.gitleaksignore at the repository root (Gitleaks README, section .gitleaksignore). The file is a
reviewed allowlist: it holds only the entries listed here, and each entry must still point at the
line it was written for, so that a moved line fails this test instead of hiding another finding.
"""

import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
IGNORE = ROOT / ".gitleaksignore"

# Fingerprint -> text that the named line must contain. crux.boardKey is the name that Crux's VS Code
# tasks read, so it cannot be renamed, and its value is the board's build folder, not a secret.
ALLOWED = {
    "scripts/framework/pending/vscode/settings.json:generic-api-key:3": '"crux.boardKey": "',
}


def entries():
    lines = (line.strip() for line in IGNORE.read_text().splitlines())
    return [line for line in lines if line and not line.startswith("#")]


class GitleaksIgnore(unittest.TestCase):
    def test_the_ignore_file_holds_only_the_reviewed_entries(self):
        self.assertEqual(sorted(ALLOWED), sorted(entries()))

    def test_each_entry_still_points_at_its_line(self):
        for fingerprint, text in ALLOWED.items():
            with self.subTest(fingerprint):
                path, _rule, line = fingerprint.rsplit(":", 2)
                lines = (ROOT / path).read_text().splitlines()
                self.assertIn(text, lines[int(line) - 1])

    def test_the_scan_script_names_the_ignore_file(self):
        self.assertIn(".gitleaksignore", (ROOT / "scripts/framework/ci/secret-scan.sh").read_text())


class ScanScope(unittest.TestCase):
    """The framework is part of Crux (ADR-0032). The scan covers the framework's paths, as it
    covered the framework's own repository before; Crux's own files are outside its scope."""

    def setUp(self):
        self.script = (ROOT / "scripts/framework/ci/secret-scan.sh").read_text()

    def test_the_scan_runs_over_the_copy_of_the_framework_files(self):
        copy = self.script.index("framework_trees.py --copy")
        scan = self.script.index('gitleaks" dir .')
        self.assertLess(copy, scan)
        self.assertIn('cd "$root"', self.script[copy:scan])

    def test_the_scan_starts_in_the_copy_and_not_in_the_checkout(self):
        lines = [line.strip() for line in self.script.splitlines()]
        scan = next(i for i, line in enumerate(lines) if line.startswith('"$tool/gitleaks" dir'))
        self.assertEqual('cd "$root"', lines[scan - 1])


if __name__ == "__main__":
    unittest.main()
