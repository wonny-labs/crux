# SPDX-License-Identifier: Apache-2.0
"""A unit whose MCUboot finds no image keeps trying (CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE).

The runs build MCUboot's real main.c, io.c, loader and serial recovery with the hook zephyr/boot/hooks/boot_go.c on the
host (fixtures/boot_go_hook), and follow a unit from one start to the next, also through uploads that are cut, damaged
or signed by a stranger. They need the MCUboot of the west group crux-boot, or the path of an MCUboot checkout in
CRUX_MCUBOOT, and are skipped without one. The other checks run the CMake file of the hooks as a script and evaluate
its Kconfig.
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

import test_board_neutral_zephyr as neutral
import test_mcuboot_ram_load_patch as patch

REPO = Path(__file__).resolve().parents[2]
HOOKS = REPO / "zephyr/boot/hooks"
HOOK = HOOKS / "boot_go.c"
FIXTURE = Path(__file__).resolve().parent / "fixtures/boot_go_hook"
MCUBOOT = patch.MCUBOOT
OPTION = "CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE"
TO_THE_SLOT = "boot_set_image_data_in_nvm();"

ZEPHYR_HEADERS = ("soc.h", "zephyr/devicetree.h", "zephyr/drivers/flash.h", "zephyr/drivers/gpio.h",
                  "zephyr/drivers/hwinfo.h", "zephyr/drivers/timer/system_timer.h", "zephyr/kernel.h",
                  "zephyr/linker/linker-defs.h", "zephyr/logging/log.h", "zephyr/retention/bootmode.h",
                  "zephyr/sys/__assert.h", "zephyr/sys/base64.h", "zephyr/sys/byteorder.h", "zephyr/sys/crc.h",
                  "zephyr/sys/reboot.h")
FLASH_HEADERS = ("flash_map_backend/flash_map_backend.h", "sysflash/sysflash.h")
BASE = ("CONFIG_MCUBOOT", "CONFIG_BOOT_RAM_LOAD", "CONFIG_BOOT_RAM_LOAD_REVERT", "CONFIG_BOOT_GO_HOOKS",
        "CONFIG_BOOT_IMG_HASH_ALG_SHA256", "CONFIG_BOOT_USE_TINYCRYPT", "CONFIG_BOOT_MAX_IMG_SECTORS=16",
        "CONFIG_MCUBOOT_STORAGE_WITH_ERASE", "CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START=0",
        "CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE=0", "CONFIG_MCUBOOT_LOGICAL_SECTOR_SIZE=0",
        "CONFIG_MCUBOOT_BOOT_MAX_ALIGN=8")
# The raw protocol keeps base64 and the CRC of the text frames out of the test. The commands are the same.
SERIAL = ("CONFIG_MCUBOOT_SERIAL", "CONFIG_BOOT_SERIAL_RAW_PROTOCOL", "CONFIG_BOOT_SERIAL_IMG_GRP_IMAGE_STATE",
          "CONFIG_BOOT_SERIAL_IMG_GRP_HASH", "CONFIG_BOOT_SERIAL_MAX_RECEIVE_SIZE=1024",
          "CONFIG_BOOT_SERIAL_UNALIGNED_BUFFER_SIZE=512",
          "CONFIG_BOOT_SERIAL_BOOT_MODE", "CONFIG_BOOT_SERIAL_NO_APPLICATION")
LIMIT = ("CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT=600000",)
PROGRESSIVE = ("CONFIG_BOOT_ERASE_PROGRESSIVELY",)
SIGNED = ("CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256",)
WINDOW = ("CONFIG_BOOT_SERIAL_WAIT_FOR_DFU", "CONFIG_BOOT_SERIAL_WAIT_FOR_DFU_TIMEOUT=500")

RECOVERY_SCENARIOS = (
    "a_good_image_starts",
    "the_first_failure_restarts_after_a_second",
    "the_next_failure_opens_a_session_with_a_limit",
    "a_session_installs_a_good_image",
    "a_session_does_not_make_a_damaged_image_start",
    "a_request_opens_a_session_and_keeps_the_trial",
    "an_unreadable_request_is_no_request",
    "a_boot_mode_that_cannot_be_set_opens_a_session_without_a_limit",
    "an_unknown_reset_cause_opens_a_session_at_once",
    "an_image_number_that_is_too_high_is_refused",
)
UPLOAD_SCENARIOS = (
    "a_session_installs_a_good_image",
    "a_damaged_image_cannot_be_confirmed_by_its_hash",
    "a_cut_upload_leaves_the_other_slot_to_start",
    "a_cut_upload_without_another_image_can_be_repeated",
)


@unittest.skipUnless(patch.CC and shutil.which("git"), "a C compiler and git are needed")
@unittest.skipUnless((MCUBOOT / patch.RAM_LOAD).is_file(), "the workspace has no MCUboot (west group crux-boot)")
class BootGoHookTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.folder = Path(folder.name)
        headers = {header: "stand_in.h" for header in ZEPHYR_HEADERS}
        headers.update({header: patch.FIXTURE / "include" / header for header in FLASH_HEADERS})
        for header, source in headers.items():
            path = cls.folder / "headers" / header
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(f'#include "{source}"\n')
        cls.ram_load = cls.folder / patch.RAM_LOAD
        cls.ram_load.parent.mkdir(parents=True)
        shutil.copy(MCUBOOT / patch.RAM_LOAD, cls.ram_load)
        for entry in patch.listed_patches():
            subprocess.run(["git", "apply", str(patch.PATCHES / entry["path"])], cwd=cls.folder, check=True)

    def build(self, level, options, hook=HOOK):
        boot = MCUBOOT / "boot"
        bootutil = boot / "bootutil"
        serial = boot / "boot_serial"
        tinycrypt = MCUBOOT / "ext/tinycrypt/lib"
        includes = (FIXTURE / "include", self.folder / "headers", boot / "zephyr/include", bootutil,
                    bootutil / "include", bootutil / "src", serial / "include", serial / "src",
                    boot / "zcbor/include", tinycrypt / "include")
        sources = [self.ram_load, *(bootutil / f"src/{name}.c" for name in patch.SOURCES),
                   *(tinycrypt / f"source/{name}.c" for name in ("sha256", "utils")),
                   *(boot / f"zcbor/src/zcbor_{name}.c" for name in ("common", "decode", "encode")),
                   patch.FIXTURE / "fault_injection.c", FIXTURE / "mcuboot_main.c", FIXTURE / "test_boot_go.c", hook]
        if "CONFIG_MCUBOOT_SERIAL" in options:
            sources += [boot / "zephyr/io.c", serial / "src/boot_serial.c", serial / "src/zcbor_bulk.c"]
        if set(SIGNED) <= set(options):
            asn1 = MCUBOOT / "ext/mbedtls-asn1"
            includes += (asn1 / "include",)
            sources += [bootutil / "src/image_ecdsa.c", FIXTURE / "sign.c",
                        *(tinycrypt / f"source/{name}.c" for name in ("ecc", "ecc_dsa")),
                        *(asn1 / f"src/{name}.c" for name in ("asn1parse", "platform_util"))]
        program = self.folder / "test"
        built = subprocess.run(
            [patch.CC, "-std=gnu11", "-O1", "-Wall", "-Werror", "-Wno-pointer-sign", "-Wno-unused-variable",
             "-DNDEBUG", "-D__BOOTSIM__", "-D__ZEPHYR__", f"-DCONFIG_BOOT_FIH_PROFILE_{level}",
             '-DMCUBOOT_TARGET_CONFIG="stand_in.h"', f'-DMCUBOOT_MAIN_C="{boot / "zephyr/main.c"}"',
             *(f"-D{option}" if "=" in option else f"-D{option}=1" for option in options),
             *(f"-I{folder}" for folder in includes), *map(str, sources), "-o", str(program)],
            capture_output=True, text=True, check=False)
        return program, built

    def program(self, level, options, hook=HOOK):
        program, built = self.build(level, options, hook)
        self.assertEqual(0, built.returncode, built.stderr)
        return program

    def run_scenario(self, program, scenario):
        result = subprocess.run([str(program), scenario], capture_output=True, text=True, check=False, timeout=60)
        return result.returncode, result.stdout

    def check(self, options, *scenarios):
        for level in patch.LEVELS:
            program = self.program(level, options)
            for scenario in scenarios:
                with self.subTest(level=level, scenario=scenario):
                    self.assertEqual((0, ""), self.run_scenario(program, scenario))

    def test_with_serial_recovery(self):
        self.check(BASE + SERIAL + LIMIT, *RECOVERY_SCENARIOS)

    def test_an_upload_that_is_cut_or_damaged(self):
        """With one erase of the whole slot at the first command, and with an erase before each piece."""
        for erase in ((), PROGRESSIVE):
            with self.subTest(erase=erase):
                self.check(BASE + SERIAL + LIMIT + erase, *UPLOAD_SCENARIOS)

    def test_with_signatures_only_an_image_of_the_product_is_accepted(self):
        self.check(BASE + SERIAL + LIMIT + SIGNED, "an_image_that_the_product_did_not_sign_is_refused",
                   "a_damaged_image_cannot_be_confirmed_by_its_hash", "an_older_image_is_accepted")

    def test_with_threads_the_wait_is_the_same(self):
        self.check(BASE + SERIAL + LIMIT + ("CONFIG_MULTITHREADING",), "the_first_failure_restarts_after_a_second")

    def test_without_serial_recovery(self):
        self.check(BASE, "a_good_image_starts", "without_recovery_the_unit_restarts_every_10_seconds")

    def test_a_window_at_every_start_with_and_without_a_limit(self):
        """The build refuses the hook without a limit. The images are judged in the slots there as well."""
        for limit in (LIMIT, ()):
            with self.subTest(limit=limit):
                self.check(BASE + SERIAL + WINDOW + limit, "a_window_after_a_good_start_judges_the_slot")

    def test_a_boot_mode_without_a_prefix_or_a_checksum_stops_the_build(self):
        """Zephyr then takes the byte that a power-on leaves in the RAM for a boot mode, and 1 opens recovery."""
        for missing in ("BOOT_MODE_PREFIX_SIZE=0", "BOOT_MODE_CHECKSUM_SIZE=0"):
            with self.subTest(missing=missing):
                _, built = self.build("OFF", BASE + SERIAL + LIMIT + (missing,))
                self.assertNotEqual(0, built.returncode)
                self.assertIn("zephyr,boot-mode needs a prefix and a checksum", built.stderr)
        _, built = self.build("OFF", BASE + ("BOOT_MODE_PREFIX_SIZE=0", "BOOT_MODE_CHECKSUM_SIZE=0"))
        self.assertEqual(0, built.returncode, built.stderr)

    def test_without_the_call_for_the_slot_a_session_judges_the_ram(self):
        """MCUboot makes the call only for a session without a limit. When this fails, the hook does not need it."""
        text = HOOK.read_text()
        self.assertIn(TO_THE_SLOT, text)
        hook = self.folder / "boot_go_without_the_call.c"
        hook.write_text(text.replace(TO_THE_SLOT, ""))
        for options, scenario in ((SERIAL + LIMIT, "a_session_installs_a_good_image"),
                                  (SERIAL + LIMIT + WINDOW, "a_window_after_a_good_start_judges_the_slot"),
                                  (SERIAL + WINDOW, "a_window_after_a_good_start_judges_the_slot")):
            with self.subTest(options=options):
                returncode, output = self.run_scenario(self.program("MEDIUM", BASE + options, hook), scenario)
                self.assertEqual(1, returncode, output)
                self.assertIn("lists(", output)


@unittest.skipUnless(neutral.CMAKE, "cmake is needed")
class BuildRefusalTest(unittest.TestCase):
    BASE = ("CONFIG_IS_BOOTLOADER", "CONFIG_BOOT_RAM_LOAD", "CONFIG_BOOT_GO_HOOKS", "CONFIG_REBOOT")
    RECOVERY = ("CONFIG_HWINFO", "CONFIG_BOOT_SERIAL_BOOT_MODE", "CONFIG_BOOT_SERIAL_NO_APPLICATION")
    SERIAL = "CONFIG_MCUBOOT_SERIAL"
    LIMIT = "CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT"

    def configure(self, *settings):
        """Runs the CMake file of the hooks and returns its exit code, its output and the sources that it adds."""
        with tempfile.TemporaryDirectory() as folder:
            script = Path(folder) / "hooks.cmake"
            script.write_text("function(zephyr_library_named)\nendfunction()\n"
                              'function(zephyr_library_sources)\nmessage(STATUS "sources: ${ARGN}")\nendfunction()\n'
                              "function(zephyr_library_include_directories)\nendfunction()\n"
                              "function(zephyr_library_link_libraries)\nendfunction()\n"
                              f'include("{HOOKS / "CMakeLists.txt"}")\n')
            defines = [f"-D{setting}" if "=" in setting else f"-D{setting}=y" for setting in settings]
            result = subprocess.run([neutral.CMAKE, *defines, "-P", str(script)],
                                    capture_output=True, text=True, check=False)
        output = " ".join((result.stdout + result.stderr).split())
        return result.returncode, output, re.findall(r"sources: (\S+)", output)

    def test_each_option_adds_its_own_hook(self):
        erase = "CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY"
        for options, sources in (((erase,), ["boot_status.c"]), ((OPTION, *self.BASE), ["boot_go.c"]),
                                 ((erase, OPTION, *self.BASE), ["boot_status.c", "boot_go.c"])):
            with self.subTest(options=options):
                returncode, output, added = self.configure(*options)
                self.assertEqual(0, returncode, output)
                self.assertEqual(sources, added)

    def test_it_configures_with_serial_recovery(self):
        returncode, output, _ = self.configure(OPTION, *self.BASE, self.SERIAL, *self.RECOVERY, f"{self.LIMIT}=600000")
        self.assertEqual(0, returncode, output)

    def test_each_missing_need_stops_the_build(self):
        without = (OPTION, *self.BASE)
        with_recovery = (*without, self.SERIAL, *self.RECOVERY, f"{self.LIMIT}=600000")
        for settings, needs in ((without, self.BASE), (with_recovery, self.BASE + self.RECOVERY)):
            for missing in needs:
                with self.subTest(settings=settings, missing=missing):
                    returncode, output, _ = self.configure(*(name for name in settings if name != missing))
                    self.assertNotEqual(0, returncode)
                    self.assertIn(f"{OPTION} needs {missing}=y", output)

    def test_a_session_without_a_limit_stops_the_build(self):
        """The unit would then wait in recovery and never try its images again."""
        for limit in ((), (f"{self.LIMIT}=0",)):
            with self.subTest(limit=limit):
                returncode, output, _ = self.configure(OPTION, *self.BASE, self.SERIAL, *self.RECOVERY, *limit)
                self.assertNotEqual(0, returncode)
                self.assertIn(f"{OPTION} needs {self.LIMIT} above 0", output)


@unittest.skipUnless(neutral.KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class OptionTest(unittest.TestCase):
    def values(self, *settings):
        stub = "".join(f"config {name}\n    bool {name}\n"
                       for name in ("CRUX_MODULE", "IS_BOOTLOADER", "MCUBOOT_SERIAL", "REBOOT", "HWINFO"))
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "Kconfig"
            path.write_text(stub + f'source "{HOOKS / "Kconfig"}"\n')
            kconf = neutral.KCONFIGLIB.Kconfig(str(path), warn=False)
        for name in ("CRUX_MODULE", "IS_BOOTLOADER", *settings):
            kconf.syms[name].set_value("y")
        return {name: symbol.str_value for name, symbol in kconf.syms.items()}

    def test_it_is_off_unless_an_image_sets_it(self):
        name = OPTION[len("CONFIG_"):]
        self.assertEqual("n", self.values()[name])
        self.assertEqual("n", self.values("MCUBOOT_SERIAL")[name])

    def test_it_takes_the_drivers_that_it_uses(self):
        name = OPTION[len("CONFIG_"):]
        values = self.values(name)
        self.assertEqual(("y", "y", "n"), (values[name], values["REBOOT"], values["HWINFO"]))
        self.assertEqual("y", self.values(name, "MCUBOOT_SERIAL")["HWINFO"])

    def test_the_module_reads_the_options(self):
        self.assertIn('rsource "boot/hooks/Kconfig"', (REPO / "zephyr/Kconfig").read_text())


if __name__ == "__main__":
    unittest.main()
