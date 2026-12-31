# SPDX-License-Identifier: Apache-2.0
"""Crux System takes over a watchdog that the bootloader started (CONFIG_CRUX_SYSTEM_WATCHDOG_HAND_OVER).

The runs build the real System core, its Zephyr provider and binding, Zephyr's real driver for nxp,imx-wdog and the
vendor's real fsl_wdog.c on the host (fixtures/watchdog_hand_over), over a small model of the registers. They need the
west workspace, Zephyr and hal_nxp in CRUX_WORKSPACE, and are skipped without them, except in scripts/test-system.sh.
The provider on Zephyr's kernel is tests/system/zephyr. No run is a board result.
"""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from test_system_native_sim_watchdog import kconfig_block

REPO = Path(__file__).resolve().parents[2]
SYSTEM = REPO / "components/system"
FIXTURE = Path(__file__).resolve().parent / "fixtures/watchdog_hand_over"
WORKSPACE = Path(os.environ.get("CRUX_WORKSPACE", REPO.parent))
DRIVER = WORKSPACE / "zephyr/drivers/watchdog/wdt_mcux_imx_wdog.c"
HAL = WORKSPACE / "modules/hal/nxp/mcux/mcux-sdk-ng"
VENDOR = HAL / "drivers/wdog01/fsl_wdog.c"
REGISTERS = HAL / "devices/RT/RT1060/periph/PERI_WDOG.h"
CC = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
# Set by scripts/test-system.sh, which provides the sources: the runs then fail and do not skip.
REQUIRED = os.environ.get("CRUX_SYSTEM_COMPOSITION_TESTS") == "1"
OPTION = "CRUX_SYSTEM_WATCHDOG_HAND_OVER"

HEADERS = ("MIMXRT1062_COMMON.h", "fsl_common.h", "zephyr/device.h", "zephyr/devicetree.h",
           "zephyr/drivers/hwinfo.h", "zephyr/drivers/pinctrl.h", "zephyr/drivers/watchdog.h", "zephyr/irq.h",
           "zephyr/kernel.h", "zephyr/logging/log.h", "zephyr/logging/log_ctrl.h", "zephyr/sys/clock.h",
           "zephyr/sys/device_mmio.h", "zephyr/sys/reboot.h", "zephyr/sys/util.h", "zephyr/sys_clock.h")

OK, IO, INVALID_STATE = 0, -5, -10
IDLE, ACTIVE, FAULTED = 1, 2, 3
# WCR: the time in half seconds less one in bits 15 to 8; on is 0x04, paused by a debugger 0x02, no reset at once 0x30.
BOOT_120_S = "ef36"


@unittest.skipUnless(REQUIRED or CC, "a C compiler is needed")
@unittest.skipUnless(REQUIRED or all(path.is_file() for path in (DRIVER, VENDOR, REGISTERS)),
                     "the workspace has no Zephyr or hal_nxp")
class RegisterTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for path in (DRIVER, VENDOR, REGISTERS):
            if not path.is_file():
                raise FileNotFoundError(path)
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.folder = Path(folder.name)
        for header in HEADERS:
            path = cls.folder / "headers" / header
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('#include "stand_in.h"\n')
        cls.programs = {enabled: cls.build(enabled) for enabled in (0, 1)}

    @classmethod
    def build(cls, enabled):
        program = cls.folder / f"test-{enabled}"
        includes = (FIXTURE, cls.folder / "headers", SYSTEM / "include", SYSTEM / "src", SYSTEM / "ports/zephyr",
                    REPO / "components/base/include", REPO / "components/interrupt/src", VENDOR.parent, REGISTERS.parent)
        sources = (FIXTURE / "test_hand_over.c", SYSTEM / "src/system.c", SYSTEM / "ports/zephyr/system_zephyr.c",
                   SYSTEM / "ports/zephyr/system_binding.c", VENDOR)
        built = subprocess.run(
            [CC, "-std=gnu17", "-Wall", "-Werror", "-DCPU_MIMXRT1062DVL6B", f'-DZEPHYR_DRIVER="{DRIVER}"',
             *([f"-DCONFIG_{OPTION}=1"] if enabled else []),
             *(f"-I{include}" for include in includes), *map(str, sources), "-o", str(program)],
            capture_output=True, text=True, check=False)
        if built.returncode != 0:
            raise AssertionError(built.stderr)
        return program

    def start(self, enabled, boot_wcr, timeout_ms, *more, wicr="0000"):
        """The results of a start after a bootloader that left this WCR (0: it did not start the watchdog; mcuboot: it
        ran MCUboot's own setup)."""
        run = subprocess.run([str(self.programs[enabled]), boot_wcr, wicr, str(timeout_ms), *more],
                             capture_output=True, text=True, check=True, timeout=60)
        values = dict(field.split("=") for field in run.stdout.split())
        return {name: value if name in ("boot", "WCR") else int(value) for name, value in values.items()}

    def test_a_running_watchdog_gets_the_new_time_and_a_feed_at_once(self):
        for boot, timeout, wcr, counter in ((BOOT_120_S, 2000, "0336", 3), (BOOT_120_S, 64000, "7f36", 127),
                                            ("1336", 60000, "7736", 119)):
            with self.subTest(boot=boot, timeout=timeout):
                self.assertEqual({"before": IDLE, "start": OK, "state": ACTIVE, "timeout": timeout, "token": 1,
                                  "WCR": wcr, "counter": counter, "services": 1}, self.start(1, boot, timeout))

    def test_a_watchdog_that_runs_on_under_a_debugger_is_taken_over_and_keeps_that_mode(self):
        """Only WDBG differs (0x34), and it cannot change: it is still 0 after the start asked for the pause."""
        for boot, timeout, wcr, counter in (("ef34", 2000, "0334", 3), ("7734", 64000, "7f34", 127)):
            with self.subTest(boot=boot, timeout=timeout):
                self.assertEqual({"before": IDLE, "start": OK, "state": ACTIVE, "timeout": timeout, "token": 1,
                                  "WCR": wcr, "counter": counter, "services": 1}, self.start(1, boot, timeout))

    def test_the_setup_that_mcuboot_does_by_itself_is_taken_over(self):
        """The bootloader is Zephyr's driver, called as MCUboot calls it: 60 s and wdt_setup(device, 0)."""
        self.assertEqual({"boot": "7734", "before": IDLE, "start": OK, "state": ACTIVE, "timeout": 2000, "token": 1,
                          "WCR": "0334", "counter": 3, "services": 1}, self.start(1, "mcuboot", 2000))

    def test_settings_that_cannot_change_are_refused_and_left_alone(self):
        """Paused in wait (0x80), paused in stop (0x01), the pin at a timeout (0x08), each with the pause for a debugger
        and without it. The bootloader's time goes on: no new time and no feed."""
        for boot in ("efb6", "ef37", "ef3e", "efb4", "ef35", "ef3c"):
            with self.subTest(boot=boot):
                self.assertEqual({"before": IDLE, "start": IO, "state": FAULTED, "timeout": 0, "token": 42,
                                  "WCR": boot, "counter": 0xef, "services": 0}, self.start(1, boot, 2000))

    def test_an_interrupt_before_the_timeout_is_refused(self):
        for boot in (BOOT_120_S, "ef34"):
            with self.subTest(boot=boot):
                result = self.start(1, boot, 2000, wicr="8004")
                self.assertEqual((IO, FAULTED, boot, 0),
                                 tuple(result[name] for name in ("start", "state", "WCR", "services")))

    def test_a_time_that_the_hardware_did_not_take_is_an_error(self):
        for boot in (BOOT_120_S, "ef34"):
            with self.subTest(boot=boot):
                result = self.start(1, boot, 2000, "stuck")
                self.assertEqual((IO, FAULTED, 0, 42),
                                 tuple(result[name] for name in ("start", "state", "timeout", "token")))

    def test_without_the_option_a_running_watchdog_is_refused_and_left_alone(self):
        self.assertEqual({"before": FAULTED, "start": INVALID_STATE, "state": FAULTED, "timeout": 0, "token": 42,
                          "WCR": BOOT_120_S, "counter": 0xef, "services": 0}, self.start(0, BOOT_120_S, 2000))

    def test_a_watchdog_that_is_off_starts_the_same_with_and_without_the_option(self):
        expected = {"before": IDLE, "start": OK, "state": ACTIVE, "timeout": 2000, "token": 1, "WCR": "0336",
                    "counter": 3, "services": 0}
        for enabled in (0, 1):
            with self.subTest(enabled=enabled):
                self.assertEqual(expected, self.start(enabled, "0", 2000))


class OptionTest(unittest.TestCase):
    def test_it_is_off_unless_an_image_sets_it(self):
        block = kconfig_block(OPTION)
        self.assertIsNotNone(block, f"zephyr/Kconfig has no config {OPTION}")
        self.assertRegex(block, r"(?m)^\s+depends on CRUX_SYSTEM$")
        self.assertNotRegex(block, r"(?m)^\s+(default|select|imply)\b")


if __name__ == "__main__":
    unittest.main()
