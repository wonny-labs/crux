# SPDX-License-Identifier: Apache-2.0
"""Checks of the reset record and the reset input, CRUX_FRAMEWORK_RESET_INPUT of framework/Kconfig.

The record follows the devicetree partition crux_framework_reset_record and has no switch, so that no image
of a device with the partition can mount or format the volume without the check. The input is a switch without
a dependency, and framework/cmake/reset_input.cmake stops the build and names what is missing. The host tests
test_reset_*.c run the rules, and the native_sim scenario reset_input runs the start of the framework.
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

from test_framework_file_area import BASE, KCONFIGLIB, STUBS
from test_framework_ssh import ROOT, c_code, cmake_code, depends, function_body, kconfig_entry, read

RECORD = "CRUX_FRAMEWORK_RESET_RECORD"
SWITCH = "CRUX_FRAMEWORK_RESET_INPUT"
HOLD = "CRUX_FRAMEWORK_RESET_INPUT_HOLD_S"
KEEP = "CRUX_FRAMEWORK_STORAGE_KEEP"
ITEMS = "CRUX_FRAMEWORK_APP_STATUS_ITEMS"
CHECK = ROOT / "framework/cmake/reset_input.cmake"
CC = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")


@unittest.skipUnless(KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class KconfigEvaluation(unittest.TestCase):
    """framework/Kconfig itself, evaluated, for a device with and without the partition."""

    FUNCTIONS = """
def nodes(kconf, name, label):
    return "y" if label in %r else "n"
def address(kconf, name, chosen):
    return "0x0"
functions = {"dt_chosen_reg_addr_hex": (address, 1, 1), "dt_nodelabel_enabled": (nodes, 1, 1)}
"""

    def kconf(self, *enabled, partition=True, **values):
        labels = ("crux_framework_reset_record",) if partition else ()
        with tempfile.TemporaryDirectory() as directory:
            folder = pathlib.Path(directory)
            (folder / "stub_kconfig_functions.py").write_text(self.FUNCTIONS % (labels,))
            (folder / "Kconfig").write_text(
                "".join(f'config {name}\n\tbool "{name}"\n' for name in STUBS + ("TASK_WDT",)) +
                f'source "{ROOT / "framework/Kconfig"}"\n')
            sys.modules.pop("stub_kconfig_functions", None)
            with mock.patch.dict(os.environ, KCONFIG_FUNCTIONS="stub_kconfig_functions"), \
                    mock.patch.object(sys, "path", [directory, *sys.path]):
                kconf = KCONFIGLIB.Kconfig(str(folder / "Kconfig"), warn=False)
        for name in BASE + ("TASK_WDT",) + enabled:
            kconf.syms[name].set_value("y")
        for name, value in values.items():
            kconf.syms[name].set_value(value)
        return {name: symbol.str_value for name, symbol in kconf.syms.items()}

    def test_the_record_follows_the_partition_and_cannot_be_turned_off(self):
        self.assertEqual("y", self.kconf()[RECORD])
        self.assertEqual("y", self.kconf(**{RECORD: "n"})[RECORD])
        # Also in the image that prepares a device.
        self.assertEqual("y", self.kconf(**{KEEP: "n"})[RECORD])
        self.assertEqual("n", self.kconf(partition=False)[RECORD])
        self.assertEqual("n", self.kconf(partition=False, **{RECORD: "y"})[RECORD])
        # An image that never mounts the volume needs no check.
        self.assertEqual("n", self.kconf(CRUX_FRAMEWORK_ACCESS="n")[RECORD])

    def test_the_input_is_off_until_a_product_asks(self):
        values = self.kconf()
        self.assertEqual("n", values[SWITCH])
        self.assertEqual("", values[HOLD])

    def test_the_input_stays_on_without_what_it_needs(self):
        # Only an option that stays on lets the build say what is missing.
        self.assertEqual("y", self.kconf(SWITCH, partition=False, CRUX_FRAMEWORK_ACCESS="n")[SWITCH])
        self.assertEqual("", depends(kconfig_entry(SWITCH)))

    def test_the_hold_time_is_5_to_30_seconds(self):
        self.assertEqual("10", self.kconf(SWITCH)[HOLD])
        for given, used in (("5", "5"), ("30", "30"), ("4", "10"), ("31", "10")):
            with self.subTest(given=given):
                self.assertEqual(used, self.kconf(SWITCH, **{HOLD: given})[HOLD])

    def test_the_status_item_of_the_record_takes_one_from_the_application(self):
        for partition, most in ((True, "14"), (False, "15")):
            with self.subTest(partition=partition):
                self.assertEqual(most, self.kconf(partition=partition, **{ITEMS: most})[ITEMS])
                self.assertEqual("8", self.kconf(partition=partition, **{ITEMS: str(int(most) + 1)})[ITEMS])


@unittest.skipUnless(shutil.which("cmake"), "cmake is needed")
class Refusals(unittest.TestCase):
    """framework/cmake/reset_input.cmake, run by CMake itself."""

    FLASH = ("FLASH_MAP", "FLASH_PAGE_LAYOUT")
    NEEDED = ("CRUX_FRAMEWORK_ACCESS", "CRUX_FRAMEWORK_SUPERVISION", KEEP, RECORD)
    GOOD = {name: "y" for name in (SWITCH, *NEEDED, *FLASH)}

    def run_check(self, **changed):
        lines = [f'set(CONFIG_{name} "{value}")' for name, value in {**self.GOOD, **changed}.items()
                 if value is not None]
        lines += [f'include("{CHECK.as_posix()}")', "crux_framework_reset_input_check()"]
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

    def test_a_complete_image_builds(self):
        self.assertEqual((0, ""), self.run_check())

    def test_images_without_the_input_build(self):
        self.assertEqual((0, ""), self.run_check(**{name: None for name in self.GOOD}))
        # The image that prepares a device with the record.
        self.assertEqual((0, ""), self.run_check(**{SWITCH: None, KEEP: None}))

    def test_each_missing_option_is_named(self):
        for name in (KEEP, "CRUX_FRAMEWORK_SUPERVISION", "CRUX_FRAMEWORK_ACCESS"):
            with self.subTest(missing=name):
                self.refused(f"CONFIG_{SWITCH} needs", f"CONFIG_{name} ", **{name: None})

    def test_the_missing_partition_is_named(self):
        self.refused(f"CONFIG_{SWITCH} needs", "crux_framework_reset_record", **{RECORD: None})

    def test_a_record_without_the_flash_map_is_refused(self):
        # Otherwise the image would mount and format the volume without the check.
        for name in self.FLASH:
            with self.subTest(missing=name):
                self.refused("crux_framework_reset_record", f"CONFIG_{name} ", **{SWITCH: None, name: None})

    def test_the_framework_always_runs_the_check(self):
        text = cmake_code(read("framework/CMakeLists.txt"))
        call = text.index("crux_framework_reset_input_check()")
        self.assertEqual("\nif(CONFIG_CRUX_FRAMEWORK)", text[text.rindex("\nif(", 0, call):].split("\n    ", 1)[0]
                         .rstrip())


@unittest.skipUnless(CC, "a C compiler is needed")
class Layout(unittest.TestCase):
    """The range checks of framework/ports/zephyr/reset_layout.h, compiled alone, and the volume's entry."""

    def compile(self, body):
        source = ("#define BUILD_ASSERT(expr, msg) _Static_assert(expr, msg)\n"
                  f'#include "{ROOT / "framework/ports/zephyr/reset_layout.h"}"\n{body}\n')
        done = subprocess.run([CC, "-std=c17", "-fsyntax-only", "-Wall", "-Wextra", "-Werror", "-xc", "-"],
                              input=source, capture_output=True, text=True, check=False)
        return done.returncode, done.stderr

    def other(self, same, start, size):
        # The record at 0x20000 with 0x2000 bytes.
        return self.compile(f"RESET_LAYOUT_CHECK_OTHER({same}, 0x20000, 0x2000, {start}, {size})")

    def test_a_partition_beside_the_record_builds(self):
        for start, size in (("0x1f000", "0x1000"), ("0x22000", "0x100000"), ("0", "0x20000")):
            with self.subTest(start=start):
                self.assertEqual((0, ""), self.other(0, start, size))

    def test_a_partition_over_the_record_is_refused(self):
        for start, size in (("0", "0x20001"), ("0x21fff", "0x1000"), ("0", "0x40000"), ("0x20800", "0x10"),
                            ("0x20000", "0x2000")):
            with self.subTest(start=start):
                code, output = self.other(0, start, size)
                self.assertNotEqual(0, code)
                self.assertIn("crux_framework_reset_record overlaps another partition", output)

    def test_the_record_itself_is_no_overlap(self):
        self.assertEqual((0, ""), self.other(1, "0x20000", "0x2000"))

    def test_the_provider_checks_the_siblings_and_the_volume(self):
        code = c_code(read("framework/ports/zephyr/reset_zephyr.c"))
        self.assertRegex(code, r"\nRESET_LAYOUT_CHECK\(\)")

    def mount(self, *settings):
        folders = (ROOT / "tests/framework/host/storage_stand_in", ROOT / "framework/src",
                   ROOT / "components/file/include", ROOT / "components/file/ports/zephyr/include")
        done = subprocess.run(
            [CC, "-std=c17", "-fsyntax-only", "-Wall", "-Wextra", "-Werror", "-DCONFIG_FILE_SYSTEM_MKFS=1",
             f"-DCONFIG_{RECORD}=1", *(f"-I{folder}" for folder in folders),
             *(f"-D{setting}" for setting in settings), str(ROOT / "framework/compose/storage_mount.c")],
            capture_output=True, text=True, check=False)
        return done.returncode, done.stderr

    def test_an_image_with_the_record_refuses_a_mount_that_the_check_cannot_stop(self):
        # The image that prepares a device formats too, but only after the check.
        for name, settings, message in (
                ("Zephyr's own mount would format", ("STAND_IN_no_format=0",), "needs the property no-format"),
                ("a second entry on the partition", ("STAND_IN_SECOND_ON=volume_partition",),
                 "/fstab/second_entry is on the partition of the volume"),
                ("the FAT mount would format", ("STAND_IN_FATFS=1", "CONFIG_FS_FATFS_MOUNT_MKFS=1"),
                 "excludes CONFIG_FS_FATFS_MOUNT_MKFS"),
                ("a mount before the check", ("STAND_IN_automount=1",), "excludes the property automount")):
            for keep in ((), (f"CONFIG_{KEEP}=1",)):
                with self.subTest(name=name, keep=keep):
                    code, output = self.mount(*settings, *keep)
                    self.assertNotEqual(0, code)
                    self.assertIn(message, output)

    def test_an_image_with_the_record_builds_with_safe_entries(self):
        for settings in ((), ("STAND_IN_SECOND_ON=other_partition",), ("STAND_IN_FATFS=1",),
                         ("STAND_IN_RELIANCE_EDGE=1",), ("STAND_IN_LITTLEFS_DISK=1",)):
            for keep in ((), (f"CONFIG_{KEEP}=1",)):
                with self.subTest(settings=settings, keep=keep):
                    self.assertEqual((0, ""), self.mount(*settings, *keep))


class Start(unittest.TestCase):
    def setUp(self):
        self.framework = c_code(read("framework/src/framework.c"))
        self.access = c_code(read("framework/compose/access_start.c"))

    def test_a_restart_by_the_input_carries_the_marker_of_an_operator(self):
        restart = function_body(self.framework, "static void reset_input_restart(void)")
        self.assertLess(restart.index("crux_framework_recovery_marker(true);"), restart.index("crux_system_reset()"))

    def test_the_command_writes_the_record_once_nothing_can_stop_it(self):
        reset = function_body(self.framework, "static management_port_status_t factory_reset(void)")
        begin = reset.index("crux_framework_reset_begin(RESET_SOURCE_COMMAND)")
        self.assertGreater(begin, reset.rindex("return MANAGEMENT_PORT_ERR_STEP_FAILED;"))
        self.assertLess(begin, reset.index("erase_kept_ram()"))
        self.assertLess(reset.index("crux_framework_mgmt_port_factory_reset()"),
                        reset.index("crux_framework_reset_end("))

    def test_the_report_comes_before_the_thread_that_also_writes_the_record(self):
        phase = function_body(self.framework, "static int phase_management(void)")
        report = phase.index("crux_framework_reset_report();")
        self.assertLess(phase.index("crux_framework_mgmt_port_services_start("), report)
        self.assertLess(report, phase.index("crux_framework_reboot_port_start()"))

    def test_the_command_and_the_input_share_one_erase(self):
        self.assertEqual(1, self.access.count("crux_framework_reset_erase("))
        erase = "crux_framework_mgmt_port_reset_erase("
        self.assertIn(erase, function_body(self.access, "crux_framework_mgmt_port_factory_reset(void)"))
        self.assertEqual(1, len(re.findall(re.escape(erase), self.framework)))
        users = {path.name for path in sorted((ROOT / "framework").rglob("*.c"))
                 if re.search(r"crux_credential_erase(_accounts)?\(", c_code(path.read_text()))}
        self.assertEqual({"access_start.c"}, users)

    def test_the_check_comes_before_the_input_and_both_before_the_volume(self):
        table = self.framework[self.framework.index("static const startup_step_t steps[]"):]
        order = [table.index(f'"{name}"') for name in ("supervisor", "reset record", "reset input", "storage access")]
        self.assertEqual(sorted(order), order)
        # Both run in safe mode too: the input is the way back for a device whose passwords are lost.
        for name in ("reset record", "reset input"):
            self.assertRegex(table, rf'\{{\{{"{name}", [a-z_]+, false\}}, DEADLINE_[A-Z_]+, NULL\}}')

    def test_the_guard_is_the_only_mount_in_an_image_with_the_record(self):
        self.assertNotIn("crux_framework_storage_port_mount(", self.access)
        self.assertEqual(1, self.access.count("crux_framework_reset_mount(STORAGE_PORT_IMAGE_POLICY)"))
        # The header chooses, so a caller cannot forget it: only an image without the record mounts at once.
        header = c_code(read("framework/src/reset_report.h"))
        self.assertRegex(header, rf"#ifdef CONFIG_{RECORD}\s+storage_port_status_t crux_framework_reset_mount\("
                                 r"storage_port_policy_t policy\);\s+#else\s+static inline")

    def test_the_reset_comes_before_saving_and_access(self):
        core = function_body(self.access, "crux_framework_mgmt_port_core_start(const management_port_config_t *config)")
        hook = core.index("config->store_started(")
        self.assertLess(core.index("crux_credential_start("), hook)
        self.assertLess(hook, core.index("crux_config_zephyr_init()"))
        self.assertLess(hook, core.index("crux_access_init("))


if __name__ == "__main__":
    unittest.main()
