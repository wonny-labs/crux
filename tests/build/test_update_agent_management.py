# SPDX-License-Identifier: Apache-2.0
"""The update commands exist only in a Host build with the update agent.

Configures the Crux Host tree without its tests, once with the update agent and once without, and
reads the build's target list. Linux only: the Host tree configures only on a supported platform.
"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
TARGET = "crux_update_agent_management"


def targets(directory, *options):
    configure = subprocess.run(
        ["cmake", "-S", str(ROOT), "-B", directory, "-DCRUX_BUILD_TESTS=OFF", *options],
        capture_output=True, text=True, timeout=300)
    if configure.returncode != 0:
        raise AssertionError(configure.stdout + configure.stderr)
    listing = subprocess.run(["cmake", "--build", directory, "--target", "help"],
                             capture_output=True, text=True, timeout=60)
    if listing.returncode != 0:
        raise AssertionError(listing.stdout + listing.stderr)
    return listing.stdout


@unittest.skipUnless(shutil.which("cmake") and sys.platform.startswith("linux"),
                     "CMake on Linux is required")
class UpdateAgentManagementBuild(unittest.TestCase):
    def test_present_with_the_update_agent(self):
        with tempfile.TemporaryDirectory() as directory:
            self.assertIn(TARGET, targets(directory, "-DCRUX_BUILD_UPDATE_AGENT=ON"))

    def test_absent_without_the_update_agent(self):
        with tempfile.TemporaryDirectory() as directory:
            self.assertNotIn(TARGET, targets(directory, "-DCRUX_BUILD_UPDATE_AGENT=OFF"))


if __name__ == "__main__":
    unittest.main()
