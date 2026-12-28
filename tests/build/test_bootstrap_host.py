"""Checks for scripts/bootstrap-host.sh, the online configure, build and test of the Linux Host preset.

The script runs from a copy in a temporary repository with stub cmake, ctest and uname on PATH
and a stub scripts/select-clangd-database.sh. Nothing is configured, built or fetched. They prove
which commands run in which mode, not that the real build works.
"""
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts" / "bootstrap-host.sh"


class BootstrapHostTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="crux-bootstrap-host-test-")
        root = Path(self.temporary.name).resolve()
        self.repo = root / "crux"
        (self.repo / "scripts").mkdir(parents=True)
        subprocess.run(["git", "init", "-q", str(self.repo)], check=True)
        shutil.copy2(SCRIPT, self.repo / "scripts" / "bootstrap-host.sh")
        self.log = root / "calls.log"
        self.bin = root / "bin"
        self.bin.mkdir()
        self.stub(self.bin / "uname", "echo Linux\n")
        for tool in ("cmake", "ctest"):
            self.stub(self.bin / tool, f'echo "{tool} $*" >> "{self.log}"\n')
        self.stub(self.repo / "scripts" / "select-clangd-database.sh", f'echo "select $*" >> "{self.log}"\n')

    def tearDown(self):
        self.temporary.cleanup()

    @staticmethod
    def stub(path, body):
        path.write_text("#!/bin/sh\n" + body)
        path.chmod(path.stat().st_mode | stat.S_IXUSR)

    def run_script(self, *arguments):
        env = {"PATH": f"{self.bin}:/usr/bin:/bin", "HOME": self.temporary.name,
               "CRUX_CACHE_DIR": str(Path(self.temporary.name) / "cache")}
        return subprocess.run(["bash", str(self.repo / "scripts" / "bootstrap-host.sh"), *arguments],
                              cwd=self.repo, env=env, capture_output=True, text=True)

    def calls(self):
        return [line.split()[0] + (" --build" if "--build" in line.split() else "")
                for line in self.log.read_text().splitlines()]

    def test_default_configures_builds_selects_the_database_and_tests(self):
        # CI's host-build-and-test check runs it this way.
        result = self.run_script()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.calls(), ["cmake", "cmake --build", "select", "ctest"])

    def test_configure_only_fetches_and_prepares_the_editor_but_builds_nothing(self):
        # The configure fetches GoogleTest; the compilation database exists after it.
        result = self.run_script("--configure-only")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.calls(), ["cmake", "select"])
        self.assertIn("scripts/check-host.sh", result.stdout)

    def test_an_unknown_argument_is_a_usage_error(self):
        result = self.run_script("--build-only")
        self.assertEqual(result.returncode, 2)
        self.assertIn("Usage:", result.stderr)
        self.assertFalse(self.log.exists())


if __name__ == "__main__":
    unittest.main()
