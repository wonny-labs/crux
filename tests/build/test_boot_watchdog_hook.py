# SPDX-License-Identifier: Apache-2.0
"""MCUboot starts the hardware watchdog (CONFIG_CRUX_BOOT_WATCHDOG).

The runs build MCUboot's real watchdog.c, Zephyr's real driver for nxp,imx-wdog and the vendor's real fsl_wdog.c with
the hook zephyr/boot/hooks/boot_watchdog.c on the host (fixtures/boot_watchdog), and read the registers. They need the
west workspace: MCUboot (the west group crux-boot, or the path of a checkout in CRUX_MCUBOOT), Zephyr and hal_nxp in
CRUX_WORKSPACE, and are skipped without one of them. The other checks run the CMake file of the hooks as a script and
evaluate its Kconfig.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

import test_board_neutral_zephyr as neutral
import test_boot_go_hook as go_hook
import test_mcuboot_ram_load_patch as patch

REPO = Path(__file__).resolve().parents[2]
HOOKS = REPO / "zephyr/boot/hooks"
HOOK = HOOKS / "boot_watchdog.c"
FIXTURE = Path(__file__).resolve().parent / "fixtures/boot_watchdog"
WORKSPACE = Path(os.environ.get("CRUX_WORKSPACE", REPO.parent))
MCUBOOT_WATCHDOG = patch.MCUBOOT / "boot/zephyr/watchdog.c"
DRIVER = WORKSPACE / "zephyr/drivers/watchdog/wdt_mcux_imx_wdog.c"
HAL = WORKSPACE / "modules/hal/nxp/mcux/mcux-sdk-ng"
VENDOR = HAL / "drivers/wdog01/fsl_wdog.c"
REGISTERS = HAL / "devices/RT/RT1060/periph/PERI_WDOG.h"
OPTION = "CONFIG_CRUX_BOOT_WATCHDOG"
TIMEOUT = "CONFIG_BOOT_WATCHDOG_TIMEOUT_MS"

HEADERS = ("MIMXRT1062_COMMON.h", "bootutil/bootutil_log.h", "fsl_common.h", "zephyr/device.h", "zephyr/devicetree.h",
           "zephyr/drivers/pinctrl.h", "zephyr/drivers/watchdog.h", "zephyr/irq.h", "zephyr/logging/log.h",
           "zephyr/sys/clock.h", "zephyr/sys/device_mmio.h", "zephyr/sys_clock.h", "zephyr/toolchain.h")
OFF = "WCR=0030"


@unittest.skipUnless(patch.CC, "a C compiler is needed")
@unittest.skipUnless(all(path.is_file() for path in (MCUBOOT_WATCHDOG, DRIVER, VENDOR, REGISTERS)),
                     "the workspace has no MCUboot (west group crux-boot), Zephyr or hal_nxp")
class WatchdogTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        for header in HEADERS:
            path = self.folder / "headers" / header
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('#include "stand_in.h"\n')

    def build(self, timeout, *defines, hook=HOOK):
        program = self.folder / "test"
        includes = (FIXTURE, self.folder / "headers", MCUBOOT_WATCHDOG.parent / "include", VENDOR.parent,
                    REGISTERS.parent)
        sources = [FIXTURE / "test_boot_watchdog.c", MCUBOOT_WATCHDOG, VENDOR, *([hook] if hook else [])]
        built = subprocess.run(
            [patch.CC, "-std=gnu11", "-Wall", "-Werror", "-DCPU_MIMXRT1062DVL6B", f'-DZEPHYR_DRIVER="{DRIVER}"',
             "-DCONFIG_WATCHDOG=1", "-DCONFIG_BOOT_WATCHDOG_SETUP_AT_BOOT=1",
             "-DCONFIG_BOOT_WATCHDOG_INSTALL_TIMEOUT_AT_BOOT=1", f"-D{TIMEOUT}={timeout}",
             *(f"-D{define}" for define in defines), *(f"-I{folder}" for folder in includes),
             *map(str, sources), "-o", str(program)], capture_output=True, text=True, check=False)
        return program, built

    def run_setup(self, timeout, *defines, hook=HOOK):
        """The registers after a start, and what MCUboot logged as an error."""
        program, built = self.build(timeout, *defines, hook=hook)
        self.assertEqual(0, built.returncode, built.stderr)
        run = subprocess.run([str(program)], capture_output=True, text=True, check=True, timeout=60)
        return run.stdout.strip(), run.stderr.strip()

    def test_it_runs_with_the_time_that_the_build_sets(self):
        """WCR: the time in half seconds less one in bits 15 to 8, then 0x36: on (0x04), paused while a debugger stops
        the processor (0x02), going on while the processor sleeps, and no reset at once (0x30). No interrupt, and the
        16 s counter that runs from the reset is off. The feed of MCUboot reaches it."""
        for timeout, value in ((120000, "ef36"), (128000, "ff36"), (64500, "8036"), (10000, "1336")):
            with self.subTest(timeout=timeout):
                self.assertEqual((f"WCR={value} WICR=0000 WMCR=0000 WSR=aaaa", ""), self.run_setup(timeout))

    def test_settings_that_the_hardware_did_not_take_are_logged(self):
        """Off, another time, and running on while a debugger stops the processor."""
        for value in ("0xef32", "0xff36", "0xef34"):
            with self.subTest(value=value):
                _, error = self.run_setup(120000, f"WCR_IN_HARDWARE={value}")
                self.assertEqual(f"The watchdog did not take its settings: WCR is {value}, not 0xef36", error)

    def test_a_watchdog_that_zephyr_could_not_start_stays_off(self):
        """MCUboot could not feed it: mcuboot_watchdog_feed() does nothing then."""
        registers, error = self.run_setup(120000, "WATCHDOG_READY=0")
        self.assertTrue(registers.startswith(OFF), registers)
        self.assertEqual("The watchdog is off: its device is not ready", error)

    def test_without_the_hook_a_time_above_64_s_leaves_it_off(self):
        """Zephyr's driver compares the time in half seconds with 128 and refuses it, and MCUboot goes on. When this
        fails, check whether the hook can use the driver, or is not needed any more."""
        registers, error = self.run_setup(120000, hook=None)
        self.assertTrue(registers.startswith(OFF), registers)
        self.assertEqual("Watchdog install timeout failed: -22", error)
        self.assertTrue(self.run_setup(64000, hook=None)[0].startswith("WCR=7f34"))

    def test_another_watchdog_stops_the_build(self):
        for define, message in (("WATCHDOG_STATUS=0", "needs the devicetree alias watchdog0"),
                                ("WATCHDOG_COMPATIBLE=0", "supports nxp,imx-wdog only")):
            with self.subTest(define=define):
                _, built = self.build(120000, define)
                self.assertNotEqual(0, built.returncode)
                self.assertIn(message, built.stderr)


@unittest.skipUnless(neutral.CMAKE, "cmake is needed")
class BuildRefusalTest(unittest.TestCase):
    NEEDS = ("CONFIG_IS_BOOTLOADER", "CONFIG_WATCHDOG", "CONFIG_BOOT_WATCHDOG_INSTALL_TIMEOUT_AT_BOOT")

    configure = go_hook.BuildRefusalTest.configure

    def refused(self, *settings):
        returncode, output, _ = self.configure(OPTION, *settings)
        self.assertNotEqual(0, returncode, output)
        return output

    def test_the_option_adds_the_hook(self):
        returncode, output, added = self.configure(OPTION, *self.NEEDS, f"{TIMEOUT}=120000")
        self.assertEqual(0, returncode, output)
        self.assertEqual(["boot_watchdog.c"], added)

    def test_more_than_128_s_stops_the_build(self):
        """The hardware cannot count further. 300000 is the default of MCUboot."""
        self.assertEqual(0, self.configure(OPTION, *self.NEEDS, f"{TIMEOUT}=128000")[0])
        for timeout in (128001, 128500, 300000):
            with self.subTest(timeout=timeout):
                self.assertIn(f"{TIMEOUT} must be 10000 to 128000 in steps of 500, not {timeout}",
                              self.refused(*self.NEEDS, f"{TIMEOUT}={timeout}"))

    def test_a_time_between_two_steps_of_the_hardware_stops_the_build(self):
        self.assertIn("in steps of 500", self.refused(*self.NEEDS, f"{TIMEOUT}=120001"))

    def test_less_than_10_s_stops_the_build(self):
        """The hook that restarts a unit without an image feeds the watchdog once a second only."""
        self.assertEqual(0, self.configure(OPTION, *self.NEEDS, f"{TIMEOUT}=10000")[0])
        for timeout in (0, 500, 1000, 9500):
            with self.subTest(timeout=timeout):
                self.assertIn(f"{TIMEOUT} must be 10000 to 128000", self.refused(*self.NEEDS, f"{TIMEOUT}={timeout}"))

    def test_each_missing_need_stops_the_build(self):
        for missing in self.NEEDS:
            with self.subTest(missing=missing):
                output = self.refused(*(name for name in self.NEEDS if name != missing), f"{TIMEOUT}=120000")
                self.assertIn(f"{OPTION} needs {missing}=y", output)

    def test_the_module_builds_the_hooks_for_this_option_alone(self):
        text = (REPO / "zephyr/CMakeLists.txt").read_text()
        condition = text[:text.index('/boot/hooks"')].rsplit("\nif(", 1)[1]
        self.assertIn(OPTION, condition)


@unittest.skipUnless(neutral.KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class OptionTest(unittest.TestCase):
    def test_it_is_off_unless_an_image_sets_it(self):
        self.assertEqual("n", go_hook.OptionTest.values(self)[OPTION[len("CONFIG_"):]])


if __name__ == "__main__":
    unittest.main()
