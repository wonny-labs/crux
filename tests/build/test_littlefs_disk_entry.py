# SPDX-License-Identifier: Apache-2.0
"""The devicetree entry crux,fstab,littlefs-disk (zephyr/fs/littlefs_disk), on the host.

The mount object is compiled against stand-ins of the Zephyr headers, and the build check runs in CMake
on a stand-in devicetree. The real file system runs in the native_sim scenario
crux.framework.native_sim.network_settings.disk.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

import test_flash_disk_layout as flash_disk

REPO = Path(__file__).resolve().parents[2]
SOURCE = REPO / "zephyr/fs/littlefs_disk"
FIXTURE = Path(__file__).resolve().parent / "fixtures/littlefs_disk_entry"
CC = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")


@unittest.skipUnless(shutil.which("cmake"), "cmake is needed")
class EntryCheckTest(flash_disk.DevicetreeCheck):
    """volume_check.cmake: an entry that cannot work, or that could cover image slots, stops the build."""

    DRIVER = SOURCE
    SCRIPT = "volume_check.cmake"
    ENTRY = "/fstab/volume"
    DISK = "/soc/usdhc/sdmmc"

    def entry(self, enabled=True, **properties):
        return ("crux,fstab,littlefs-disk", enabled,
                {"mount-point": "/lfs", "automount": "False", "disk": self.DISK, **properties})

    def result(self, entries, provider="y", disk_enabled=True):
        return self.check({self.DISK: ("zephyr,sdmmc-disk", disk_enabled, {"disk-name": "SD"}), **entries},
                          settings={"CONFIG_CRUX_FILE_LITTLEFS_BLK_DEV": provider})

    def assert_refused(self, text, *arguments, **keywords):
        code, output = self.result(*arguments, **keywords)
        self.assertNotEqual(0, code)
        self.assertIn(text, output)
        self.assertIn(self.ENTRY, output)

    def test_an_entry_on_an_enabled_disk_passes(self):
        self.assertEqual((0, ""), self.result({self.ENTRY: self.entry()}))

    def test_a_second_entry_is_refused(self):
        self.assert_refused("one volume", {self.ENTRY: self.entry(), "/other": self.entry()})
        self.assertEqual((0, ""), self.result({self.ENTRY: self.entry(), "/other": self.entry(enabled=False)}))

    def test_an_image_without_the_file_provider_is_refused(self):
        """The provider refuses FatFs, and an eMMC disk whose cache is not flushed."""
        self.assert_refused("CONFIG_CRUX_FILE_LITTLEFS_BLK_DEV", {self.ENTRY: self.entry()}, provider="")

    def test_a_disabled_disk_is_refused(self):
        self.assert_refused("is not enabled", {self.ENTRY: self.entry()}, disk_enabled=False)

    def test_an_automatic_mount_is_refused(self):
        self.assert_refused("automount", {self.ENTRY: self.entry(automount="True")})

    def test_the_disk_of_a_flash_disk_device_is_refused(self):
        """That device has partitions, such as the image slots, and the volume is the whole disk."""
        def flash(name, enabled=True):
            return {"/flash": ("crux,flash-disk", enabled, {"disk-name": name})}
        self.assert_refused("/flash", {self.ENTRY: self.entry(), **flash("SD")})
        for other in (flash("MMC"), flash("SD", enabled=False)):
            self.assertEqual((0, ""), self.result({self.ENTRY: self.entry(), **other}))


@unittest.skipUnless(CC, "a C compiler is needed")
class MountObjectTest(unittest.TestCase):
    def test_the_mount_names_the_disk_and_never_formats(self):
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "test"
            built = subprocess.run(
                [CC, "-std=c17", "-Wall", "-Wextra", "-Werror", f"-I{FIXTURE / 'stand_in'}",
                 str(FIXTURE / "test_fstab.c"), str(SOURCE / "fstab.c"), "-o", str(program)],
                capture_output=True, text=True, check=False)
            self.assertEqual(0, built.returncode, built.stderr)
            result = subprocess.run([str(program)], capture_output=True, text=True, check=False)
        self.assertEqual(0, result.returncode, result.stdout)


if __name__ == "__main__":
    unittest.main()
