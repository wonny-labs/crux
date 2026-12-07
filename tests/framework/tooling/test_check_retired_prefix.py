# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/framework/check_retired_prefix.py, boundary check B-4.

The framework's names left the crux-controller prefix crux_fwk_ (owner decision of 2026-12-01: no
internal exception). The check fails on any old spelling in the repository, except in the retained
records and in the rename tool, which spell the old names on purpose.
"""

import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "scripts" / "framework" / "check_retired_prefix.py"
sys.path.insert(0, str(SCRIPT.parent))

import check_retired_prefix  # noqa: E402


def run(repo):
    return subprocess.run([sys.executable, str(SCRIPT), "--repo", str(repo)], capture_output=True, text=True)


def git_repo(files):
    tmp = tempfile.TemporaryDirectory()
    root = pathlib.Path(tmp.name)
    subprocess.run(["git", "init", "-q", str(root)], check=True)
    for name, data in files.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(data, bytes):
            path.write_bytes(data)
        else:
            path.write_text(data)
    return tmp, root


class Tokens(unittest.TestCase):
    def test_every_old_spelling_is_found(self):
        text = ("crux_fwk_start(); CRUX_FWK_OK; CONFIG_CRUX_FWK=y; target crux::fwk;\n"
                "#include <crux/fwk/framework.h>\ncrux-fwk-storage tag crux_fwk\n")
        self.assertEqual(
            ["crux_fwk_start", "CRUX_FWK_OK", "CRUX_FWK", "crux::fwk", "crux/fwk/", "crux-fwk-storage",
             "crux_fwk"],
            check_retired_prefix.tokens(text))

    def test_new_names_and_other_words_are_not_found(self):
        text = ("crux_framework_start(); CRUX_FRAMEWORK_OK; crux::framework; <crux/framework.h>\n"
                "fwk is short for framework; my_crux_fwk_thing; xCRUX_FWK\n")
        self.assertEqual([], check_retired_prefix.tokens(text))


class Repository(unittest.TestCase):
    def test_an_old_name_fails_with_its_place(self):
        tmp, root = git_repo({"framework/src/a.c": "int x;\nint y = crux_fwk_start();\n"})
        with tmp:
            result = run(root)
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        self.assertIn("framework/src/a.c:2: crux_fwk_start", result.stdout)

    def test_a_clean_tree_passes(self):
        tmp, root = git_repo({"framework/src/a.c": "int y = crux_framework_start();\n"})
        with tmp:
            result = run(root)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def test_retained_records_and_the_rename_tool_are_left_out(self):
        old = "crux_fwk_start CONFIG_CRUX_FWK <crux/fwk/framework.h>\n"
        tmp, root = git_repo({
            "docs/evidence/m5/run.md": old,
            "docs/history/old.md": old,
            "docs/framework/changelog.md": old,
            "CHANGELOG.md": old,
            "scripts/framework/migrate_names.py": old,
            "scripts/framework/rename-map.tsv": old,
            "tests/framework/tooling/test_migrate_names.py": old,
            "tests/framework/tooling/fixtures/migrate_names/product/before/app/prj.conf": old,
            "scripts/framework/check_retired_prefix.py": old,
            "tests/framework/tooling/test_check_retired_prefix.py": old,
        })
        with tmp:
            result = run(root)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def test_the_removed_framework_record_folders_are_no_longer_left_out(self):
        # The framework's findings notes and setup-check history are deleted, so a file that comes back under
        # either folder is read like any other.
        old = "crux_fwk_start\n"
        tmp, root = git_repo({"docs/framework/findings/f.md": old, "docs/framework/history/h.md": old})
        with tmp:
            result = run(root)
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        self.assertIn("docs/framework/findings/f.md:1: crux_fwk_start", result.stdout)
        self.assertIn("docs/framework/history/h.md:1: crux_fwk_start", result.stdout)

    def test_the_decision_record_and_its_test_are_left_out_and_other_records_are_not(self):
        # ADR-0032 is accepted and not rewritten; it names the retired prefix in check B-4, and its
        # test checks that the record keeps no such prefix. Another record is still read.
        old = "a `crux_fwk_` token\n"
        tmp, root = git_repo({
            "docs/decisions/0032-one-repository-for-crux-and-its-framework.md": old,
            "tests/build/test_decision_records.py": old,
            "docs/decisions/0033-next.md": old,
        })
        with tmp:
            result = run(root)
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        self.assertEqual("docs/decisions/0033-next.md:1: crux_fwk_", result.stdout.splitlines()[0])
        self.assertEqual(2, len(result.stdout.splitlines()), result.stdout)

    def test_a_binary_file_is_skipped(self):
        tmp, root = git_repo({"a.bin": b"\x00crux_fwk_start\xff"})
        with tmp:
            result = run(root)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def test_an_ignored_file_is_skipped(self):
        tmp, root = git_repo({".gitignore": "build/\n", "build/out.txt": "crux_fwk_start\n"})
        with tmp:
            result = run(root)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def test_a_directory_that_is_not_a_repository_cannot_be_checked(self):
        with tempfile.TemporaryDirectory() as tmp:
            result = run(tmp)
        self.assertEqual(2, result.returncode, result.stdout + result.stderr)


class ThisRepository(unittest.TestCase):
    def test_the_tree_has_no_old_framework_name(self):
        result = run(ROOT)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
