# SPDX-License-Identifier: Apache-2.0
"""Checks of the update commands in a framework image, CRUX_FRAMEWORK_UPDATE of framework/Kconfig.

The switch starts Crux's update agent, grants the permissions of its commands and holds the interlock
with a restart. Kconfig only warns about an option whose dependency is missing, so the switch has none,
and framework/cmake/update.cmake stops the build. The host tests test_update_start.c and
test_update_interlock.c run the framework's part, test_check_update_callers.py the check of product
code, and scripts/framework/check-update-image.sh builds and runs an image.
"""

import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

from test_framework_file_area import KCONFIGLIB, STUBS, BASE, AREA
from test_framework_ssh import ROOT, c_code, cmake_code, depends, function_body, kconfig_entry, read

SWITCH = "CRUX_FRAMEWORK_UPDATE"
HEADER = "CRUX_FRAMEWORK_UPDATE_HEADER_SIZE"
LOAD = "CRUX_FRAMEWORK_UPDATE_LOAD_ADDRESS"
STALL = "CRUX_FRAMEWORK_UPDATE_STALL_S"
CHECK = ROOT / "framework/cmake/update.cmake"


@unittest.skipUnless(KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class KconfigEvaluation(unittest.TestCase):
    """framework/Kconfig itself, evaluated, with stand-ins of Zephyr's option and devicetree function."""

    FUNCTIONS = """
def address(kconf, name, chosen):
    return "0x80000000" if chosen == "zephyr,sram" else "0x0"
functions = {"dt_chosen_reg_addr_hex": (address, 1, 1)}
"""

    def kconf(self, *enabled, **values):
        with tempfile.TemporaryDirectory() as directory:
            folder = pathlib.Path(directory)
            (folder / "stub_kconfig_functions.py").write_text(self.FUNCTIONS)
            (folder / "Kconfig").write_text(
                "".join(f'config {name}\n\tbool "{name}"\n' for name in STUBS) +
                'config ROM_START_OFFSET\n\thex "offset"\n\tdefault 0\n'
                f'source "{ROOT / "framework/Kconfig"}"\n')
            sys.modules.pop("stub_kconfig_functions", None)
            with mock.patch.dict(os.environ, KCONFIG_FUNCTIONS="stub_kconfig_functions"), \
                    mock.patch.object(sys, "path", [directory, *sys.path]):
                kconf = KCONFIGLIB.Kconfig(str(folder / "Kconfig"), warn=False)
        for name in BASE + enabled:
            kconf.syms[name].set_value("y")
        for name, value in values.items():
            kconf.syms[name].set_value(value)
        return {name: symbol.str_value for name, symbol in kconf.syms.items()}

    def test_the_switch_is_off_until_a_product_asks(self):
        values = self.kconf("CRUX_FILE_SERVICE")
        self.assertEqual("n", values[SWITCH])
        self.assertEqual("n", values[AREA])
        for name in (HEADER, LOAD, STALL):
            self.assertEqual("", values[name], name)

    def test_the_switch_stays_on_without_what_it_needs(self):
        # Only an option that stays on lets the build say what is missing.
        self.assertEqual("y", self.kconf(SWITCH)[SWITCH])
        self.assertEqual("y", self.kconf(SWITCH, CRUX_FRAMEWORK_ACCESS="n")[SWITCH])
        self.assertEqual("", depends(kconfig_entry(SWITCH)))

    def test_the_switch_turns_the_file_area_on(self):
        for more in ((), ("CRUX_SSH",), ("CRUX_SSH", "CRUX_SSH_SFTP")):
            with self.subTest(more=more):
                self.assertEqual("y", self.kconf("CRUX_FILE_SERVICE", SWITCH, *more, **{AREA: "n"})[AREA])

    def test_the_image_description_defaults_to_what_zephyr_gives_imgtool(self):
        values = self.kconf(SWITCH, ROM_START_OFFSET="0x400")
        self.assertEqual(0x400, int(values[HEADER], 16))
        self.assertEqual(0x80000000, int(values[LOAD], 16))
        self.assertEqual("60", values[STALL])


@unittest.skipUnless(shutil.which("cmake"), "cmake is needed")
class Refusals(unittest.TestCase):
    """framework/cmake/update.cmake, run by CMake itself, with stand-ins of Zephyr's devicetree functions."""

    NEEDED = ("CRUX_FRAMEWORK_ACCESS", "CRUX_FILE_SERVICE", "CRUX_CLI_CONSOLE", "CRUX_FRAMEWORK_CLI_SERIAL",
              "CRUX_FRAMEWORK_SUPERVISION", "CRUX_FRAMEWORK_REBOOT", "CRUX_UPDATE_AGENT",
              "CRUX_UPDATE_AGENT_MANAGEMENT")
    GOOD = {**{name: "y" for name in (SWITCH, AREA, *NEEDED)}, HEADER: "0x200"}
    # The slots, the record and a volume's partition of an eMMC, and a disk of its own for the volume.
    EMMC = "/soc/mmc/disk/flash"
    LABELS = {"slot1_partition": f"{EMMC}/partitions/partition@200000",
              "crux_update_record_partition": f"{EMMC}/partitions/partition@1200000"}
    STAND_INS = """
function(dt_nodelabel var)
  set(${var} "${label_${ARGV2}}" PARENT_SCOPE)
endfunction()
function(dt_comp_path var)
  set(${var} ${paths_${ARGV2}} PARENT_SCOPE)
endfunction()
function(dt_node_has_status var)
  set(${var} "${enabled_${ARGV2}}" PARENT_SCOPE)
endfunction()
function(dt_prop var)
  set(${var} "${value_${ARGV2}_${ARGV4}}" PARENT_SCOPE)
endfunction()
"""

    def run_check(self, volumes=(), labels=None, flash_enabled=True, volume_enabled=True, disk="MMC", **changed):
        lines = [self.STAND_INS]
        lines += [f'set(CONFIG_{name} "{value}")' for name, value in {**self.GOOD, **changed}.items()
                  if value is not None]
        for name, path in (self.LABELS if labels is None else labels).items():
            lines.append(f'set("label_{name}" "{path}")')
        lines += [f'set("paths_crux,flash-disk" "{self.EMMC}")',
                  f'set("enabled_{self.EMMC}" {"TRUE" if flash_enabled else "FALSE"})',
                  f'set("value_{self.EMMC}_disk-name" "{disk}")']
        paths = [f"/fstab/volume{index}" for index in range(len(volumes))]
        lines.append(f'set("paths_zephyr,fstab,fatfs" "{";".join(paths)}")')
        for path, mount in zip(paths, volumes):
            lines += [f'set("enabled_{path}" {"TRUE" if volume_enabled else "FALSE"})',
                      f'set("value_{path}_mount-point" "{mount}")']
        lines += [f'include("{CHECK.as_posix()}")', "crux_framework_update_check()"]
        with tempfile.TemporaryDirectory() as folder:
            script = pathlib.Path(folder) / "check.cmake"
            script.write_text("\n".join(lines) + "\n")
            done = subprocess.run(["cmake", "-P", str(script)], capture_output=True, text=True, check=False)
        return done.returncode, " ".join(done.stderr.split())

    def refused(self, *texts, **changed):
        code, output = self.run_check(**changed)
        self.assertNotEqual(0, code)
        for text in texts:
            self.assertIn(text, output)
        return output

    def test_a_complete_image_builds(self):
        self.assertEqual((0, ""), self.run_check())

    def test_an_image_without_updates_builds(self):
        nothing = {name: None for name in self.GOOD}
        self.assertEqual((0, ""), self.run_check(**nothing))
        # The agent alone is for the check of the callers, not for this one.
        self.assertEqual((0, ""), self.run_check(**{**nothing, "CRUX_UPDATE_AGENT": "y"}))

    def test_each_missing_option_is_named(self):
        for name in self.NEEDED:
            with self.subTest(missing=name):
                self.refused(f"CONFIG_{SWITCH} needs", f"CONFIG_{name} ", **{name: None})

    def test_the_root_of_a_chain_is_named(self):
        # Kconfig drops the update commands too when the File service is missing.
        output = self.refused("CONFIG_CRUX_FILE_SERVICE ", CRUX_FILE_SERVICE=None,
                              CRUX_UPDATE_AGENT_MANAGEMENT=None, **{AREA: None})
        self.assertNotIn("CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT ", output)

    def test_the_commands_without_the_switch_are_refused(self):
        self.refused("CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT", f"CONFIG_{SWITCH}=y", **{SWITCH: None})

    def test_a_header_size_of_0_is_refused(self):
        for zero in ("0", "0x0", "0x0000"):
            with self.subTest(size=zero):
                self.refused(f"CONFIG_{HEADER}", "CONFIG_BOOTLOADER_MCUBOOT", **{HEADER: zero})

    def test_a_fat_volume_on_the_disk_of_an_update_partition_is_refused(self):
        # FatFs takes the text before the first colon, in any case, as a disk name or a volume number, and
        # volume 0 for a mount point without a colon.
        for mount in ("/MMC:", "/mmc:/sub", "/0:", "/data"):
            with self.subTest(mount=mount):
                self.refused("/fstab/volume1", mount, "slot1_partition", volumes=("/RAM:", mount))
        for label, path in self.LABELS.items():
            with self.subTest(label=label):
                self.refused(label, volumes=("/MMC:",), labels={label: path})

    def test_a_fat_volume_elsewhere_passes(self):
        self.assertEqual((0, ""), self.run_check(volumes=("/SD:", "/RAM:/MMC:", "/MMC2:")))
        self.assertEqual((0, ""), self.run_check(volumes=("/MMC:",), volume_enabled=False))
        self.assertEqual((0, ""), self.run_check(volumes=("/MMC:",), flash_enabled=False))
        # The slots are on another device, whose path only begins with the same text.
        self.assertEqual((0, ""), self.run_check(
            volumes=("/MMC:",), labels={"slot1_partition": f"{self.EMMC}2/partitions/partition@0"}))

    def test_the_framework_always_runs_the_check(self):
        text = cmake_code(read("framework/CMakeLists.txt"))
        call = text.index("crux_framework_update_check()")
        self.assertEqual("\nif(CONFIG_CRUX_FRAMEWORK)", text[text.rindex("\nif(", 0, call):].split("\n    ", 1)[0]
                         .rstrip())
        # Before any other part, so that a missing option is not reported as a missing target.
        self.assertNotIn("add_library", text[text.rindex("\nif(", 0, call):call])


class Start(unittest.TestCase):
    def setUp(self):
        self.code = c_code(read("framework/src/framework.c"))

    def test_the_agent_starts_after_the_events_and_refuses_nothing(self):
        hook = function_body(self.code, "static int start_after_events(void)")
        self.assertLess(hook.index("crux_framework_compose_reboot_start()"),
                        hook.index("crux_framework_update_start("))
        self.assertIn(f"CONFIG_{HEADER}", hook)
        self.assertIn(f"CONFIG_{LOAD}", hook)
        self.assertIn(f"CONFIG_{STALL} * 1000u", hook)
        # A failure of the agent stays in its own module: the call gives nothing back.
        self.assertIn("\nvoid crux_framework_update_start(", read("framework/src/update_start.h"))

    def test_no_other_source_reserves_a_reset(self):
        users = {path.name for path in sorted((ROOT / "framework").rglob("*.c"))
                 if re.search(r"crux_update_reset_(prepare|abandon)\(", c_code(path.read_text()))}
        self.assertEqual({"update_start.c"}, users)

    def test_an_image_with_sftp_starts_the_area_before_the_command_line(self):
        choice = re.search(r"#ifdef CONFIG_CRUX_FRAMEWORK_FILE_AREA\n.*?\n#endif\n#endif", self.code, re.DOTALL)
        program = choice.group(0).replace('"file_area_port.h"', f'"{ROOT / "framework/src/file_area_port.h"}"')
        program += "\nFILE_AREA_STEP FILE_AREA_BEFORE_SSH\n"

        def steps(*symbols):
            done = subprocess.run(["cc", "-E", "-P", *(f"-DCONFIG_{name}=1" for name in symbols), "-"],
                                  input=program, capture_output=True, text=True, check=True)
            return done.stdout.split()[-2:]

        sftp = ("CRUX_FRAMEWORK_SSH", "CRUX_SSH_SFTP")
        self.assertEqual(["1", "FILE_AREA_BEFORE_SSH"], steps(AREA, SWITCH))
        self.assertEqual(["1", "1"], steps(AREA, SWITCH, *sftp))
        self.assertEqual(["FILE_AREA_STEP", "FILE_AREA_BEFORE_SSH"], steps(AREA, *sftp))
        phase = function_body(self.code, "static int phase_ssh(void)")
        self.assertLess(phase.index("!file_area_started"), phase.index("crux_framework_ssh_port_start()"))

    def test_a_factory_reset_asks_the_interlock_before_it_stops_anything(self):
        reset = function_body(self.code, "static management_port_status_t factory_reset(void)")
        asked = reset.index("crux_framework_update_refuses_erase()")
        for later in ("application_present()", "crux_framework_ssh_port_stop()",
                      "crux_framework_mgmt_port_factory_reset()"):
            self.assertLess(asked, reset.index(later), later)


class BoardBuild(unittest.TestCase):
    """The build of the base image with the commands (scripts/framework/check-update-image.sh board)."""

    MODULE = ROOT / "tests/board_images/framework_update"

    def test_it_is_the_base_image_with_the_products_part_added_last(self):
        script = read(ROOT / "scripts/framework/check-update-image.sh")
        for name, base in (("EXTRA_CONF_FILE", "conf/base.conf"),
                           ("EXTRA_DTC_OVERLAY_FILE",
                            "boards/net.overlay;boards/management.overlay;boards/retained.overlay")):
            with self.subTest(name=name):
                self.assertIn(base, read(ROOT / "scripts/ci/checks.toml"))
                added = "update.conf" if name == "EXTRA_CONF_FILE" else "update.overlay"
                self.assertIn(f'"-D{name}={base};$image/{added}"', script)

    def test_its_key_is_one_that_everybody_can_sign_for(self):
        # The base point of P-256 (SP 800-186, 3.2.1.3): no real key may enter the repository.
        text = "".join(re.findall(r"0x([0-9a-f]{2}),", read(self.MODULE / "src/public_keys.c")))
        self.assertEqual("04"
                         "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
                         "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5", text)
        self.assertIn("Never program", read(self.MODULE / "README.md"))


if __name__ == "__main__":
    unittest.main()
