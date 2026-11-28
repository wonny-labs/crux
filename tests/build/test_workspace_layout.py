#!/usr/bin/env python3
"""Keep the Dev Container layout and the pages that describe it in step.

The container mounts the parent folder of the repository at /workspace, so the
west workspace is /workspace and the repository is /workspace/<repo folder>.
Recorded evidence and history pages keep the old path on purpose and are not
checked.
"""

import json
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OLD = "/workspaces/crux"
HISTORICAL = {"docs/baseline.md", "docs/implementation-status.md"}


def project_files(root):
    """Tracked files and new files Git does not ignore: a developer's local files, such as the
    certificates in .devcontainer/certs/ or the J-Link packages, are not part of the project."""
    raw = subprocess.check_output(
        ["git", "-C", str(root), "ls-files", "-z", "--cached", "--others", "--exclude-standard"])
    return sorted({entry.decode() for entry in raw.split(b"\0") if entry})


def described_files(root=ROOT):
    for name in project_files(root):
        path = root / name
        described = (name.startswith(".devcontainer/") or name == "README.md"
                     or (name.startswith("samples/") and name.endswith(".md"))
                     or (name.startswith("docs/") and name.count("/") == 1 and name.endswith(".md")))
        if described and name not in HISTORICAL and path.is_file():
            yield path


KNOWN = {"README.md", ".devcontainer/devcontainer.json"}


def checked_files(test, root=ROOT):
    """The described files, after checking that known project files are among them: Git lists
    nothing in a copy that a parent repository ignores, and a scan of nothing proves nothing."""
    files = list(described_files(root))
    test.assertLessEqual(KNOWN, {path.relative_to(root).as_posix() for path in files})
    return files


def old_mount_hits(files, root=ROOT):
    return [
        path.relative_to(root).as_posix()
        for path in files
        if OLD in path.read_text(encoding="utf-8")
    ]


class WorkspaceLayoutTest(unittest.TestCase):
    def test_an_empty_file_list_fails_instead_of_checking_nothing(self):
        # A copy ignored by a parent repository makes git ls-files list nothing.
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q", str(root)], check=True)
            (root / ".gitignore").write_text("*\n", encoding="utf-8")
            (root / ".devcontainer").mkdir()
            (root / ".devcontainer/devcontainer.json").write_text("{}\n", encoding="utf-8")
            (root / "README.md").write_text("Read me.\n", encoding="utf-8")
            with self.assertRaises(AssertionError):
                checked_files(self, root)

    def test_no_page_or_container_file_names_the_old_mount(self):
        self.assertEqual([], old_mount_hits(checked_files(self)))

    def test_ignored_local_files_are_skipped_and_project_files_are_scanned(self):
        # A developer's DER certificate in the ignored certs folder is binary and not part of the
        # project; a tracked or new (untracked, not ignored) container file is.
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q", str(root)], check=True)
            (root / ".gitignore").write_text(".devcontainer/certs/*\n", encoding="utf-8")
            (root / ".devcontainer/certs").mkdir(parents=True)
            (root / ".devcontainer/certs/org-root-ca.cer").write_bytes(b"\x30\x82\x05\x8d\x30\x82\xff")
            (root / ".devcontainer/Dockerfile").write_text(f"WORKDIR {OLD}\n", encoding="utf-8")
            (root / ".devcontainer/new-step.sh").write_text(f"cd {OLD}\n", encoding="utf-8")
            (root / "README.md").write_text("Read me.\n", encoding="utf-8")
            subprocess.run(["git", "-C", str(root), "add", ".gitignore", ".devcontainer/Dockerfile", "README.md"],
                           check=True)
            self.assertEqual([".devcontainer/Dockerfile", ".devcontainer/new-step.sh"], sorted(old_mount_hits(described_files(root), root)))

    def test_devcontainers_mount_the_parent_folder_at_workspace(self):
        configs = list((ROOT / ".devcontainer").rglob("devcontainer.json"))
        self.assertTrue(configs)
        for config in configs:
            data = json.loads(config.read_text(encoding="utf-8"))
            self.assertIn("target=/workspace,", data["workspaceMount"], config)
            self.assertTrue(data["workspaceFolder"].startswith("/workspace/"), config)
            self.assertEqual("/workspace", data["containerEnv"]["CRUX_WORKSPACE"], config)
            self.assertEqual(data["workspaceFolder"], data["containerEnv"]["CRUX_REPO"], config)
            self.assertNotIn("/workspaces/", json.dumps(data), config)

    def test_the_tutorial_replaced_the_first_hour_page(self):
        self.assertTrue((ROOT / "docs/tutorial.md").is_file())
        self.assertFalse((ROOT / "docs/first-hour.md").exists())
        hits = [
            path.relative_to(ROOT).as_posix()
            for path in checked_files(self)
            if path.suffix == ".md" and "first-hour" in path.read_text(encoding="utf-8")
        ]
        self.assertEqual([], hits)

    def test_the_examples_use_one_parent_folder_name(self):
        text = (ROOT / "docs/getting-started.md").read_text(encoding="utf-8")
        self.assertIn("~/crux-workspace", text)
        self.assertNotIn("crux-ws", text)


if __name__ == "__main__":
    unittest.main()
