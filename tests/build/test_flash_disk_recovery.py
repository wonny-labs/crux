# SPDX-License-Identifier: Apache-2.0
"""Erase in a serial recovery session only (CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY).

A bootloader whose flash-disk driver refuses erase opens the erase when MCUboot reports that serial recovery
starts, and at no other status. These checks run on the host. They compile the driver and the status hook against
stand-ins of the Zephyr headers (fixtures/flash_disk_recovery), run the driver's own CMake file as a script, and
evaluate its Kconfig. tests/native/emmc_flash_disk_recovery runs the same on Zephyr with the eMMC simulator.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

import test_board_neutral_zephyr as neutral

REPO = Path(__file__).resolve().parents[2]
DRIVER = REPO / "zephyr/drivers/flash"
HOOKS = REPO / "zephyr/boot/hooks"
FIXTURE = Path(__file__).resolve().parent / "fixtures/flash_disk_recovery"
STATUS_STAND_IN = REPO / "tests/support/mcuboot_stand_in"
MCUBOOT = Path(os.environ.get("CRUX_WORKSPACE", REPO.parent)) / "bootloader/mcuboot"
CC = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
REFUSE = "CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE"
OPTION = "CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY"


@unittest.skipUnless(CC, "a C compiler is needed")
class EraseSwitchTest(unittest.TestCase):
    def run_program(self, name, options, *sources):
        """Build the driver with the options, and run one start of the bootloader."""
        defines = [f"-D{option}=1" for option in options] + [
            "-DCONFIG_CRUX_FLASH_DISK_BUFFER_SECTORS=8", "-DCONFIG_CRUX_FLASH_DISK_DIRECT_SECTORS=128",
            "-DCONFIG_CRUX_FLASH_DISK_INIT_PRIORITY=95"]
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "test"
            built = subprocess.run(
                [CC, "-std=c17", "-D_DEFAULT_SOURCE", "-Wall", "-Wextra", "-Werror", f"-I{FIXTURE / 'stand_in'}",
                 f"-I{STATUS_STAND_IN}", f"-I{DRIVER}", *defines, str(FIXTURE / "test_recovery.c"),
                 str(DRIVER / "flash_disk.c"), *map(str, sources), "-o", str(program)],
                capture_output=True, text=True, check=False)
            self.assertEqual(0, built.returncode, built.stderr)
            result = subprocess.run([str(program), name], capture_output=True, text=True, check=False)
        self.assertEqual(0, result.returncode, result.stdout)

    def test_the_driver_refuses_erase_as_before_without_the_option(self):
        self.run_program("refused", [REFUSE])

    def test_the_start_of_serial_recovery_is_the_only_status_that_allows_erase(self):
        self.run_program("statuses", [REFUSE, OPTION], HOOKS / "boot_status.c")

    def test_the_switch_opens_one_device(self):
        self.run_program("one device", [REFUSE, OPTION], HOOKS / "boot_status.c")

    def test_a_new_start_refuses_erase_again(self):
        self.run_program("refused", [REFUSE, OPTION], HOOKS / "boot_status.c")

    def test_the_driver_alone_with_the_option_does_not_erase(self):
        """The build refuses the option without REFUSE_ERASE. If it did not, the erase would still be closed."""
        self.run_program("refused", [OPTION], HOOKS / "boot_status.c")


class StatusStandInTest(unittest.TestCase):
    HEADER = "bootutil/mcuboot_status.h"

    @unittest.skipUnless((MCUBOOT / "boot/bootutil/include" / HEADER).is_file(), "the workspace has no MCUboot")
    def test_it_has_the_statuses_of_mcuboot(self):
        def statuses(folder):
            enum = re.search(r"typedef enum\s*\{(.*?)\}", (folder / self.HEADER).read_text(), re.DOTALL)
            return enum[1].split()

        self.assertEqual(statuses(MCUBOOT / "boot/bootutil/include"), statuses(STATUS_STAND_IN))


@unittest.skipUnless(neutral.CMAKE, "cmake is needed")
class BuildRefusalTest(unittest.TestCase):
    BASE = ("CONFIG_CRUX_MMC_CACHE_FLUSH", "CONFIG_IS_BOOTLOADER", OPTION)
    NEEDED = (REFUSE, "CONFIG_MCUBOOT_SERIAL", "CONFIG_MCUBOOT_ACTION_HOOKS")
    BUFFER = "CONFIG_BOOT_SERIAL_UNALIGNED_BUFFER_SIZE"

    def configure(self, *settings):
        with tempfile.TemporaryDirectory() as folder:
            script = Path(folder) / "driver.cmake"
            script.write_text("function(zephyr_library_named)\nendfunction()\n"
                              "function(zephyr_library_sources)\nendfunction()\n"
                              "function(dt_comp_path)\nendfunction()\n"
                              f'include("{DRIVER / "CMakeLists.txt"}")\n')
            defines = [f"-D{setting}" if "=" in setting else f"-D{setting}=y" for setting in settings]
            result = subprocess.run([neutral.CMAKE, *defines, "-P", str(script)],
                                    capture_output=True, text=True, check=False)
        return result.returncode, " ".join((result.stdout + result.stderr).split())

    def test_the_option_configures_with_all_that_it_needs(self):
        for size in (512, 1024):
            with self.subTest(size=size):
                returncode, output = self.configure(*self.BASE, *self.NEEDED, f"{self.BUFFER}={size}")
                self.assertEqual(0, returncode, output)

    def test_an_upload_buffer_that_is_not_whole_blocks_stops_the_build(self):
        """MCUboot writes pieces of this size, and refuses the upload when it is below the write block of 512."""
        for size in (None, 0, 64, 768, 1000):
            with self.subTest(size=size):
                setting = () if size is None else (f"{self.BUFFER}={size}",)
                returncode, output = self.configure(*self.BASE, *self.NEEDED, *setting)
                self.assertNotEqual(0, returncode)
                self.assertIn(f"{OPTION} needs {self.BUFFER} to be a multiple of 512 and not 0", output)

    def test_each_missing_need_stops_the_build(self):
        for missing in self.NEEDED:
            with self.subTest(missing=missing):
                returncode, output = self.configure(*self.BASE, f"{self.BUFFER}=512",
                                                    *(name for name in self.NEEDED if name != missing))
                self.assertNotEqual(0, returncode)
                self.assertIn(f"{OPTION} needs {missing}=y", output)


@unittest.skipUnless(neutral.KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class OptionTest(unittest.TestCase):
    def test_it_is_off_unless_an_image_sets_it(self):
        stub = ('config CRUX_MODULE\n    def_bool y\nconfig DT_HAS_CRUX_FLASH_DISK_ENABLED\n    def_bool y\n'
                'config DISK_ACCESS\n    def_bool y\nconfig DISK_DRIVER_MMC\n    def_bool y\n'
                f'source "{DRIVER / "Kconfig"}"\n')
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "Kconfig"
            path.write_text(stub)
            kconf = neutral.KCONFIGLIB.Kconfig(str(path), warn=False)
        name = OPTION[len("CONFIG_"):]
        for enabled in ("CRUX_FLASH_DISK", "CRUX_FLASH_DISK_REFUSE_ERASE"):
            kconf.syms[enabled].set_value("y")
        self.assertTrue(name in kconf.syms, f"{name} is missing")
        self.assertEqual("n", kconf.syms[name].str_value)
        kconf.syms[name].set_value("y")
        self.assertEqual("y", kconf.syms[name].str_value)


if __name__ == "__main__":
    unittest.main()
