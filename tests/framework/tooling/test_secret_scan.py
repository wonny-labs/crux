# SPDX-License-Identifier: Apache-2.0
"""Check the secret scan (scripts/ci/secret-scan.sh) and its ignore file.

Gitleaks skips a finding whose fingerprint (file:rule:line for a scan of a folder) is in
.gitleaksignore at the repository root (Gitleaks README, section .gitleaksignore). The file is a
reviewed allowlist: it holds only the entries listed here, and each entry must still point at the
line it was written for, so that a moved line fails this test instead of hiding another finding.

The scan tests run the script on a small temporary Git repository with a fake token that the test
builds at run time, so no file holds one. They need the pinned Gitleaks release: CRUX_GITLEAKS names
its binary. The secret-scan check sets it to the binary it downloaded; elsewhere they skip.
"""

import os
import secrets
import shutil
import stat
import string
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
IGNORE = ROOT / ".gitleaksignore"
SCRIPT = "scripts/ci/secret-scan.sh"
GITLEAKS = os.environ.get("CRUX_GITLEAKS")

# Fingerprint -> text that the named line must contain. Each is a reviewed generic-api-key finding of
# the scan of all tracked files, and none is a credential: a board build-folder name, a function name
# that follows a function named like a secret in a static stack chain, a test board ID, a counter
# name, and the SHA-256 of the public native test password.
EVIDENCE = "docs/evidence/rt1060-management-image-feasibility/"
VEHICLE = EVIDENCE + "integrated-vehicle/static-stack-chains-2.json"
AFTER = EVIDENCE + "trim-rsa-c9/build/after/static-stack-chains.json"
BASE = EVIDENCE + "trim-rsa-c9/build/base/static-stack-chains.json"
RULE = ":generic-api-key:"
ALLOWED = {
    ".vscode/settings.json" + RULE + "13": '"crux.boardKey"',
    VEHICLE + RULE + "5": '"wc_curve25519_shared_secret_ex"',
    VEHICLE + RULE + "106": '"DeriveMasterSecret"',
    AFTER + RULE + "412": '"DeriveMasterSecret"',
    AFTER + RULE + "984": '"wc_curve25519_shared_secret_ex"',
    BASE + RULE + "414": '"DeriveMasterSecret"',
    BASE + RULE + "990": '"wc_curve25519_shared_secret_ex"',
    "tests/build/test_m5_supervisor_order.py" + RULE + "92": "cap.Supervisor(token,",
    "tests/build/test_m5_supervisor_order.py" + RULE + "119": "cap.Supervisor(token,",
    "tests/build/test_vscode_workspace.py" + RULE + "52": '"crux.boardKey"',
    "tests/build/test_vscode_workspace.py" + RULE + "55": '"crux.boardKey"',
    "tests/native/emmc_powercut/run_replay.py" + RULE + "436": "if intact else",
    "tests/zephyr/management_rt1060_compile/bench_first_account_file.py" + RULE + "42":
        "PUBLIC_TEST_PASSWORD_SHA256",
}


def entries():
    lines = (line.strip() for line in IGNORE.read_text().splitlines())
    return [line for line in lines if line and not line.startswith("#")]


def fake_token():
    """A token in the format of a GitHub personal access token (Gitleaks rule github-pat), random and
    built from parts, so that neither this file nor any repository file holds one."""
    body = "".join(secrets.choice(string.ascii_letters + string.digits) for _ in range(36))
    return "gh" + "p_" + body


class GitleaksIgnore(unittest.TestCase):
    def test_the_ignore_file_holds_only_the_reviewed_entries(self):
        self.assertEqual(sorted(ALLOWED), sorted(entries()))

    def test_each_entry_still_points_at_its_line(self):
        for fingerprint, text in ALLOWED.items():
            with self.subTest(fingerprint):
                path, _rule, line = fingerprint.rsplit(":", 2)
                lines = (ROOT / path).read_text().splitlines()
                self.assertIn(text, lines[int(line) - 1])

    def test_each_entry_has_a_comment_line_above_it(self):
        lines = [line.strip() for line in IGNORE.read_text().splitlines()]
        for index, line in enumerate(lines):
            if line and not line.startswith("#"):
                with self.subTest(line):
                    self.assertTrue(lines[index - 1].startswith("# "))

    def test_the_scan_script_names_the_ignore_file(self):
        self.assertIn(".gitleaksignore", (ROOT / SCRIPT).read_text())


class ScanScope(unittest.TestCase):
    """The framework is part of Crux (ADR-0032). The scan covers a copy of the framework's paths, as
    it covered the framework's own repository before, and then an export of every tracked file."""

    def setUp(self):
        self.script = (ROOT / SCRIPT).read_text()

    def test_the_scan_runs_over_the_copy_of_the_framework_files(self):
        copy = self.script.index("framework_trees.py --copy")
        scan = self.script.index('gitleaks" dir .')
        self.assertLess(copy, scan)
        self.assertIn('cd "$root"', self.script[copy:scan])

    def test_the_scan_starts_in_the_copy_and_not_in_the_checkout(self):
        lines = [line.strip() for line in self.script.splitlines()]
        scan = next(i for i, line in enumerate(lines) if line.startswith('"$tool/gitleaks" dir'))
        self.assertEqual('cd "$root"', lines[scan - 1])

    def test_a_second_scan_runs_over_an_export_of_every_tracked_file(self):
        lines = [line.strip() for line in self.script.splitlines()]
        scans = [i for i, line in enumerate(lines) if line.startswith('"$tool/gitleaks" dir')]
        self.assertEqual(2, len(scans))
        self.assertEqual(lines[scans[0]], lines[scans[1]])
        self.assertIn('git checkout-index --all --ignore-skip-worktree-bits --prefix="$tool/all/"',
                      lines[:scans[1]])
        self.assertEqual('cd "$tool/all"', lines[scans[1] - 1])

    def test_the_check_runs_the_scan_tests_with_the_downloaded_binary(self):
        self.assertIn('CRUX_GITLEAKS="$tool/gitleaks" python3 -m unittest', self.script)
        self.assertIn("test_secret_scan.py", self.script)


class LocalBinary(unittest.TestCase):
    def test_a_binary_of_another_release_is_refused(self):
        with tempfile.TemporaryDirectory() as directory:
            fake = Path(directory) / "gitleaks"
            fake.write_text("#!/bin/sh\necho 8.0.0\n")
            fake.chmod(fake.stat().st_mode | stat.S_IXUSR)
            result = subprocess.run(["bash", str(ROOT / SCRIPT)], cwd=ROOT, capture_output=True,
                                    text=True, env={**os.environ, "CRUX_GITLEAKS": str(fake)})
        self.assertNotEqual(0, result.returncode)
        self.assertIn("8.30.1", result.stderr)


@unittest.skipUnless(GITLEAKS, "CRUX_GITLEAKS names no Gitleaks binary (the secret-scan check sets it)")
class Scan(unittest.TestCase):
    """The script fails on a finding anywhere in the tracked files, and only there."""

    def run_scan(self, files, untracked=None, ignore=()):
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory)
            for name in (SCRIPT, "scripts/framework/framework_trees.py"):
                (repo / name).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(ROOT / name, repo / name)
            files = {".gitleaksignore": "".join(f"# Test entry\n{line}\n" for line in ignore), **files}
            for name, text in files.items():
                (repo / name).parent.mkdir(parents=True, exist_ok=True)
                (repo / name).write_text(text)
            subprocess.run(["git", "init", "-q"], cwd=repo, check=True)
            subprocess.run(["git", "add", "-A"], cwd=repo, check=True)
            for name, text in (untracked or {}).items():
                (repo / name).parent.mkdir(parents=True, exist_ok=True)
                (repo / name).write_text(text)
            env = {key: value for key, value in os.environ.items() if key != "CRUX_GITLEAKS"}
            env["CRUX_GITLEAKS"] = GITLEAKS
            return subprocess.run(["bash", SCRIPT], cwd=repo, capture_output=True, text=True, env=env)

    def clean_files(self):
        return {"framework/a.c": "int a;\n", "tests/native/probe/run.py": "x = 1\n"}

    def test_a_clean_tree_passes(self):
        result = self.run_scan(self.clean_files())
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def test_the_log_says_that_the_local_binary_is_used(self):
        result = self.run_scan(self.clean_files())
        self.assertIn("Using the local Gitleaks binary of CRUX_GITLEAKS", result.stderr)

    def test_a_token_in_a_framework_path_fails_the_scan(self):
        token = fake_token()
        result = self.run_scan({**self.clean_files(), "framework/a.c": f'const char *t = "{token}";\n'})
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        self.assertIn("framework/a.c", result.stdout)
        self.assertNotIn(token, result.stdout + result.stderr)

    def test_a_token_in_a_crux_path_fails_the_scan(self):
        token = fake_token()
        result = self.run_scan({**self.clean_files(), "tests/native/probe/run.py": f'T = "{token}"\n'})
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        self.assertIn("tests/native/probe/run.py", result.stdout)
        self.assertNotIn(token, result.stdout + result.stderr)

    def test_an_untracked_file_is_not_scanned(self):
        token = fake_token()
        result = self.run_scan(self.clean_files(), untracked={"tests/native/probe/out.txt": token + "\n"})
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def test_a_fingerprint_in_the_ignore_file_skips_its_finding_in_both_scans(self):
        files = {"framework/a.c": f'const char *t = "{fake_token()}";\n',
                 "tests/native/probe/run.py": f'T = "{fake_token()}"\n'}
        ignore = ("framework/a.c:github-pat:1", "tests/native/probe/run.py:github-pat:1")
        result = self.run_scan(files, ignore=ignore)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
