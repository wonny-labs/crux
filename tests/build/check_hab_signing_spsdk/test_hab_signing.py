#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Run scripts/check-hab-signing.py end to end with the pinned SPSDK on images in the build layouts.

The file is named test_hab_signing.py so that the hab-signing CI check, which runs
`unittest discover -s tests/build -p test_hab_signing.py` with the pinned SPSDK on PATH and
CRUX_REQUIRE_SPSDK=1, selects it. The build-tests check finds it too and skips it there, because that
job installs no SPSDK.

The images are the synthetic NOR and eMMC images of tests/build/test_hab_sign_image.py, laid out as
the repository's MCUboot builds. The script itself creates and deletes its throwaway keys. Nothing here
says what a boot ROM accepts.
"""
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BUILD = Path(__file__).resolve().parents[1]


def _load(name, path):
    """Import a file as a module without writing __pycache__ beside it."""
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


shared = _load("test_hab_sign_image_shared_for_check_spsdk", BUILD / "test_hab_sign_image.py")
SCRIPT = shared.REPO / "scripts/check-hab-signing.py"


@unittest.skipUnless(shared.HAVE_SPSDK or shared.REQUIRED,
                     "SPSDK (nxpimage, nxpcrypto) is not installed; see tests/target/hab-requirements.txt")
class CheckHabSigning(unittest.TestCase):
    def setUp(self):
        if not shared.HAVE_SPSDK:
            raise AssertionError("CRUX_REQUIRE_SPSDK=1 but nxpimage or nxpcrypto is not on PATH")
        folder = tempfile.TemporaryDirectory(prefix="crux-hab-check-spsdk-")
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name).resolve()

    def run_check(self, medium, *extra):
        image = self.folder / f"{medium}.bin"
        image.write_bytes(shared.zephyr_image(medium))
        result = subprocess.run([sys.executable, "-B", str(SCRIPT), str(image), "--medium", medium, *extra],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=1800,
                                check=False)
        return result.returncode, result.stdout

    def test_the_image_passes_and_both_controls_are_refused(self):
        for medium in ("nor", "emmc"):
            with self.subTest(medium=medium):
                code, output = self.run_check(medium)
                self.assertEqual(0, code, output)
                for step in ("sign", "verify", "control-wrong-root", "control-changed-image"):
                    self.assertIn(f"ok step={step} ", output)
                self.assertTrue(output.splitlines()[-1].startswith("result=pass "), output)

    def test_the_ram_limit_of_the_configuration_reaches_the_signing_step(self):
        config = self.folder / ".config"
        config.write_text("CONFIG_SRAM_SIZE=1\n")
        code, output = self.run_check("emmc", "--mcuboot-config", str(config))
        self.assertEqual(1, code, output)
        self.assertIn("FAILED step=sign", output)

    def test_no_key_file_stays_behind(self):
        before = set(Path(tempfile.gettempdir()).glob("crux-hab-check-*"))
        code, output = self.run_check("nor")
        self.assertEqual(0, code, output)
        self.assertEqual(before, set(Path(tempfile.gettempdir()).glob("crux-hab-check-*")))


if __name__ == "__main__":
    unittest.main()
