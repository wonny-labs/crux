# SPDX-License-Identifier: Apache-2.0
"""Checks of scripts/check-devcontainer-parent.sh, the host-side check of the Dev Container.

The Dev Container mounts the parent folder of the clone (${localWorkspaceFolder}/..) at /workspace.
Before the container is created, devcontainer.json runs the check as its initializeCommand. The check
refuses a parent folder that is the root directory, the home directory or a folder that holds the
home directory, and a parent folder that holds home-directory files such as .ssh or .gnupg.

The tests run the real script with the host's bash (bash 3.2 on macOS) and the coreutils only, in
temporary folders, with HOME pointing at a temporary home directory. They start no container.
"""

import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "check-devcontainer-parent.sh"
CONFIG = ROOT / ".devcontainer" / "devcontainer.json"
LINK = "docs/getting-started.md#2-folder-layout"
MARKERS = (".ssh", ".gnupg", ".aws", ".kube", ".docker", ".netrc", ".git-credentials", ".gitconfig",
           ".bashrc", ".bash_profile", ".profile", ".zshrc", ".zprofile", "AppData", "NTUSER.DAT")


class Layout:
    """A temporary host: <base>/home is the home directory, <base>/ws/crux is the clone."""

    def __init__(self):
        self.directory = tempfile.TemporaryDirectory()
        # Resolved, so that /var -> /private/var on macOS is not a link the test did not mean.
        self.base = Path(self.directory.name).resolve()
        self.home = self.base / "home"
        self.workspace = self.base / "ws"
        self.repo = self.workspace / "crux"
        self.home.mkdir()
        self.repo.mkdir(parents=True)

    def close(self):
        self.directory.cleanup()

    def check(self, *args, home=None, script=SCRIPT):
        env = {"PATH": "/usr/bin:/bin", "HOME": str(self.home if home is None else home)}
        return subprocess.run(["bash", str(script), *[str(arg) for arg in args]],
                              env=env, capture_output=True, text=True, timeout=30)


class CheckDevcontainerParent(unittest.TestCase):
    def setUp(self):
        self.layout = Layout()
        self.addCleanup(self.layout.close)

    def assertRefused(self, result, problem):
        self.assertEqual(1, result.returncode, result.stderr)
        self.assertEqual("", result.stdout)
        self.assertIn(problem, result.stderr)
        # What failed, one action, one link: three lines.
        lines = result.stderr.splitlines()
        self.assertEqual(3, len(lines), result.stderr)
        self.assertIn("move the clone into a folder that holds only Crux", lines[1])
        self.assertIn(LINK, lines[2])

    def test_the_documented_layout_passes_without_a_word(self):
        for name in (".west", "zephyr", "modules", "bootloader"):
            (self.layout.workspace / name).mkdir()
        result = self.layout.check(self.layout.repo)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual("", result.stdout + result.stderr)

    def test_a_clone_with_a_trailing_slash_passes(self):
        result = self.layout.check(f"{self.layout.repo}/")
        self.assertEqual(0, result.returncode, result.stderr)

    def test_the_root_directory_as_the_parent_folder_is_refused(self):
        # A clone cannot be made in / by a test; /usr is a folder whose parent is / on every host.
        result = self.layout.check("/usr")
        self.assertRefused(result, "the parent folder / is the root directory")

    def test_the_home_directory_as_the_parent_folder_is_refused(self):
        result = self.layout.check(self.layout.repo, home=self.layout.workspace)
        self.assertRefused(result, "is your home directory")

    def test_a_home_directory_reached_through_a_symbolic_link_is_refused(self):
        link = self.layout.base / "link-to-ws"
        link.symlink_to(self.layout.workspace)
        result = self.layout.check(self.layout.repo, home=link)
        self.assertRefused(result, "is your home directory")

    def test_a_parent_folder_that_holds_the_home_directory_is_refused(self):
        # As a clone in /home or /Users would: the mount would show the home directory.
        home = self.layout.workspace / "someone"
        home.mkdir()
        result = self.layout.check(self.layout.repo, home=home)
        self.assertRefused(result, "holds your home directory")

    def test_a_clone_link_in_the_home_directory_is_refused(self):
        # ~/crux -> <base>/ws/crux: the logical parent is the home directory, and a mount of
        # <folder>/.. may resolve to either parent.
        link = self.layout.home / "crux"
        link.symlink_to(self.layout.repo)
        result = self.layout.check(link)
        self.assertRefused(result, "is your home directory")

    def test_a_clone_link_to_a_clone_in_the_home_directory_is_refused(self):
        # <base>/other/crux -> ~/crux: the physical parent is the home directory.
        real = self.layout.home / "crux"
        real.mkdir()
        other = self.layout.base / "other"
        other.mkdir()
        (other / "crux").symlink_to(real)
        result = self.layout.check(other / "crux")
        self.assertRefused(result, "is your home directory")

    def test_each_home_directory_file_in_the_parent_folder_is_refused(self):
        for marker in MARKERS:
            with self.subTest(marker=marker):
                path = self.layout.workspace / marker
                path.mkdir()
                result = self.layout.check(self.layout.repo)
                self.assertRefused(result, f"holds home-directory files ({marker})")
                path.rmdir()

    def test_a_dangling_link_named_like_a_home_directory_file_is_refused(self):
        (self.layout.workspace / ".ssh").symlink_to(self.layout.base / "missing")
        result = self.layout.check(self.layout.repo)
        self.assertRefused(result, "holds home-directory files (.ssh)")

    def test_each_home_directory_file_one_level_down_is_refused(self):
        # As /home holds other users' home directories, and /mnt/c/Users holds Windows ones.
        for marker in MARKERS:
            with self.subTest(marker=marker):
                path = self.layout.workspace / "alice" / marker
                path.mkdir(parents=True)
                result = self.layout.check(self.layout.repo)
                self.assertRefused(result, f"holds home-directory files (alice/{marker})")
                shutil.rmtree(self.layout.workspace / "alice")

    def test_a_skeleton_home_directory_one_level_down_is_refused(self):
        # A new Linux account has .bashrc and .profile from /etc/skel, and no .ssh yet.
        (self.layout.workspace / "alice").mkdir()
        (self.layout.workspace / "alice" / ".bashrc").write_text("# bashrc\n", encoding="utf-8")
        result = self.layout.check(self.layout.repo)
        self.assertRefused(result, "holds home-directory files (alice/.bashrc)")

    def test_a_windows_users_folder_as_the_parent_folder_is_refused(self):
        # A clone at /mnt/c/Users/crux: Windows has a Default profile with NTUSER.DAT and no .ssh.
        (self.layout.workspace / "Default").mkdir()
        (self.layout.workspace / "Default" / "NTUSER.DAT").write_bytes(b"regf")
        result = self.layout.check(self.layout.repo)
        self.assertRefused(result, "holds home-directory files (Default/NTUSER.DAT)")

    def test_a_windows_drive_root_as_the_parent_folder_is_refused(self):
        # A clone at /mnt/c/crux, or under another WSL automount root: the drive holds Users/<name>/.
        (self.layout.workspace / "Users" / "Default").mkdir(parents=True)
        (self.layout.workspace / "Users" / "Default" / "NTUSER.DAT").write_bytes(b"regf")
        (self.layout.workspace / "Windows").mkdir()
        result = self.layout.check(self.layout.repo)
        self.assertRefused(result, "holds home-directory files (Users/Default/NTUSER.DAT)")

    @unittest.skipIf(os.geteuid() == 0, "root can search every folder")
    def test_a_folder_in_the_parent_folder_that_cannot_be_searched_is_refused(self):
        # As another user's home directory with mode 750: what it holds cannot be checked.
        closed = self.layout.workspace / "bob"
        closed.mkdir()
        closed.chmod(0o600)
        self.addCleanup(closed.chmod, 0o700)
        result = self.layout.check(self.layout.repo)
        self.assertRefused(result, "holds a folder that cannot be searched (bob)")

    def test_a_home_directory_of_two_slashes_ends(self):
        # POSIX leaves dirname // to the implementation; the walk up from the home directory must end.
        result = self.layout.check(self.layout.repo, home="//")
        self.assertEqual(0, result.returncode, result.stderr)

    def test_the_repository_top_level_holds_no_home_directory_file(self):
        # The clone is a folder of the parent folder, so a marker in it would refuse every layout.
        self.assertEqual([], [marker for marker in MARKERS if os.path.lexists(ROOT / marker)])

    def test_without_an_argument_it_checks_the_clone_it_is_in(self):
        (self.layout.repo / "scripts").mkdir()
        copy = self.layout.repo / "scripts" / SCRIPT.name
        shutil.copy(SCRIPT, copy)
        self.assertEqual(0, self.layout.check(script=copy).returncode)
        self.assertRefused(self.layout.check(script=copy, home=self.layout.workspace), "is your home directory")

    def test_a_folder_that_does_not_exist_is_an_error(self):
        result = self.layout.check(self.layout.base / "missing")
        self.assertEqual(2, result.returncode)
        self.assertIn("is not a folder", result.stderr)


class ScriptAndConfig(unittest.TestCase):
    def test_the_script_is_a_bash_script_with_the_spdx_line_second(self):
        lines = SCRIPT.read_text(encoding="utf-8").splitlines()
        self.assertEqual("#!/usr/bin/env bash", lines[0])
        self.assertEqual("# SPDX-License-Identifier: Apache-2.0", lines[1])
        self.assertIn("set -euo pipefail", lines)
        self.assertTrue(os.access(SCRIPT, os.X_OK))

    def test_it_needs_no_tool_beyond_bash_and_the_coreutils(self):
        # A bare WSL distribution and macOS (bash 3.2, BSD tools) must both run it.
        # A word not after a dot or a hyphen: the marker names .docker and .git-credentials are not tools.
        text = SCRIPT.read_text(encoding="utf-8")
        tools = re.findall(r"(?<![.\w-])(docker|git|python3?|realpath|readlink|find|mapfile|declare -A)\b", text)
        self.assertEqual([], tools)

    def test_the_dev_container_runs_it_before_the_container_is_created(self):
        config = json.loads(CONFIG.read_text(encoding="utf-8"))
        # The array form runs without a shell, so a folder name with spaces stays one argument.
        self.assertEqual(
            ["bash", "${localWorkspaceFolder}/scripts/check-devcontainer-parent.sh", "${localWorkspaceFolder}"],
            config["initializeCommand"])
        self.assertEqual("source=${localWorkspaceFolder}/..,target=/workspace,type=bind", config["workspaceMount"])


if __name__ == "__main__":
    unittest.main()
