# SPDX-License-Identifier: Apache-2.0
"""Check scripts/ci/jenkins/cache-dir.sh, the agent's cache folder for the job containers.

The rules held here (docs/ci.md#jenkins):

- the script creates the folder as the agent's user and prints its absolute path, so the job
  container, which runs as that user, can write the Zephyr SDK there whatever user the image has,
- the folder is $HOME/.cache/crux-ci unless CRUX_CI_AGENT_CACHE names another absolute path,
- a relative path, an extra argument or an unwritable folder stops it with the action and the link.

The script runs in a temporary HOME; no Jenkins or Docker is used.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/ci/jenkins/cache-dir.sh"


class CacheDirTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.home = Path(folder.name).resolve()

    def run_script(self, *args, **env):
        base = {key: value for key, value in os.environ.items() if key != "CRUX_CI_AGENT_CACHE"}
        base.update(HOME=str(self.home))
        base.update(env)
        return subprocess.run(["bash", str(SCRIPT), *args], capture_output=True, text=True, env=base,
                              cwd=self.home, timeout=30)

    def test_the_default_folder_is_created_under_home_and_printed(self):
        result = self.run_script()
        self.assertEqual(0, result.returncode, result.stderr)
        expected = self.home / ".cache/crux-ci"
        self.assertEqual(f"{expected}\n", result.stdout)
        self.assertTrue(expected.is_dir())
        self.assertEqual(os.getuid(), expected.stat().st_uid)

    def test_an_existing_folder_is_reused(self):
        self.assertEqual(0, self.run_script().returncode)
        result = self.run_script()
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(f"{self.home / '.cache/crux-ci'}\n", result.stdout)

    def test_the_folder_is_a_setting(self):
        chosen = self.home / "agent" / "crux-cache"
        result = self.run_script(CRUX_CI_AGENT_CACHE=str(chosen))
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(f"{chosen}\n", result.stdout)
        self.assertTrue(chosen.is_dir())

    def test_a_relative_folder_is_a_usage_error(self):
        result = self.run_script(CRUX_CI_AGENT_CACHE="cache")
        self.assertEqual(2, result.returncode)
        self.assertEqual("", result.stdout)
        self.assertIn("error: CRUX_CI_AGENT_CACHE is cache; give an absolute path. See docs/ci.md#jenkins.",
                      result.stderr)

    def test_an_unwritable_folder_fails_with_the_action(self):
        locked = self.home / "locked"
        locked.mkdir()
        locked.chmod(0o555)
        self.addCleanup(locked.chmod, 0o755)
        if os.access(locked, os.W_OK):
            self.skipTest("running as a user that can write any folder")
        result = self.run_script(CRUX_CI_AGENT_CACHE=str(locked / "crux-ci"))
        self.assertEqual(1, result.returncode)
        self.assertEqual("", result.stdout)
        self.assertIn(f"error: the agent's user cannot create or write {locked / 'crux-ci'}. Give that user the "
                      "folder, or set CRUX_CI_AGENT_CACHE to a folder it owns. See docs/ci.md#jenkins.",
                      result.stderr)

    def test_an_argument_is_a_usage_error(self):
        result = self.run_script("extra")
        self.assertEqual(2, result.returncode)
        self.assertIn("Usage:", result.stderr)


if __name__ == "__main__":
    unittest.main()
