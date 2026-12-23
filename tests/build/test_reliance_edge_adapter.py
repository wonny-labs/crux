# SPDX-License-Identifier: Apache-2.0
"""The Reliance Edge adapter of zephyr/fs/reliance_edge, on the host.

The sources of the adapter are compiled against stand-ins of the Zephyr and file system headers
(fixtures/reliance_edge_adapter/stand_in), because the file system is an optional GPLv2 source that an
ordinary workspace does not have. The real file system runs in tests/native/file_reliance.
"""
import importlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import test_board_neutral_zephyr as neutral
import test_flash_disk_layout as flash_disk

REPO = Path(__file__).resolve().parents[2]
ADAPTER = REPO / "zephyr/fs/reliance_edge"
FIXTURE = Path(__file__).resolve().parent / "fixtures/reliance_edge_adapter"
CC = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")


def volume(offset, count):
    return (f"CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET={offset}", f"CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT={count}")


@unittest.skipUnless(CC, "a C compiler is needed")
class AdapterTest(unittest.TestCase):
    def compile(self, defines, *arguments):
        return subprocess.run(
            [CC, "-std=c17", "-D_DEFAULT_SOURCE", "-Wall", "-Wextra", "-Werror", f"-I{FIXTURE / 'stand_in'}",
             f"-I{ADAPTER}", *(f"-D{define}" for define in defines), *map(str, arguments)],
            capture_output=True, text=True, check=False)

    def run_program(self, source, *defines):
        """Build the adapter's file with its test program, and run it."""
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "test"
            built = self.compile(defines, FIXTURE / f"test_{source}", ADAPTER / source, "-o", program)
            self.assertEqual(0, built.returncode, built.stderr)
            result = subprocess.run([str(program)], capture_output=True, text=True, check=False)
        self.assertEqual(0, result.returncode, result.stdout)


class BlockDeviceTest(AdapterTest):
    def test_every_request_stays_inside_the_volume(self):
        for name, window in (("a fixed range", volume(128, 4096)), ("from the start", volume(0, 4096)),
                             ("to the end of the disk", volume(128, 0)), ("the whole disk", volume(0, 0))):
            with self.subTest(name):
                self.run_program("os_bdev.c", *window)

    def test_a_volume_with_an_entry_is_on_the_disk_of_its_flash_device_only(self):
        self.run_program("os_bdev.c", *volume(128, 4096), "STAND_IN_ENTRY", "STAND_IN_FLASH_DISK")

    def test_a_volume_with_an_entry_never_runs_to_the_end_of_the_disk(self):
        """Without an entry, the sector count 0 means the rest of the disk. After a partition that is more than
        the volume: the image slots and the other partitions."""
        arguments = (*volume(128, 0), "STAND_IN_ENTRY", "STAND_IN_FLASH_DISK")
        result = self.compile(arguments, "-fsyntax-only", ADAPTER / "os_bdev.c")
        self.assertNotEqual(0, result.returncode)
        self.assertRegex(result.stderr, "error: .*partition of the Reliance Edge volume is empty")

    def test_a_volume_on_another_disk_is_not_mounted_from_the_disk_of_a_flash_device(self):
        self.run_program("os_bdev.c", *volume(0, 0), "STAND_IN_FLASH_DISK",
                         "CONFIG_CRUX_FS_RELIANCE_EDGE_OTHER_DISK=1")


class FileSystemTest(AdapterTest):
    CONFIGURATION = ("CONFIG_CRUX_FS_RELIANCE_EDGE_HANDLE_COUNT=3", "CONFIG_CRUX_FS_RELIANCE_EDGE_FORMAT=1",
                     "CONFIG_FILE_SYSTEM_INIT_PRIORITY=99")

    def test_a_failed_close_and_a_refused_disk(self):
        self.run_program("fs_reliance_edge.c", *self.CONFIGURATION)

    def test_a_configuration_that_loses_data_without_a_message_does_not_build(self):
        """The checks also apply to a replaced configuration folder (CRUX_RELIANCE_EDGE_CONFIG_DIR)."""
        entry = ("STAND_IN_ENTRY", "STAND_IN_FLASH_DISK", "STAND_IN_erase_block_size=8192")
        wrong = {
            "REDCONF_API_POSIX_RENAME": ("REDCONF_API_POSIX_RENAME=0",),
            "REDCONF_RENAME_ATOMIC": ("REDCONF_RENAME_ATOMIC=0",),
            "at least 4096": ("REDCONF_BLOCK_SIZE=512U",),
            "erase-block-size": ("REDCONF_BLOCK_SIZE=4096U", *entry),
        }
        for commit in ("CREAT", "MKDIR", "RENAME", "UNLINK", "FSYNC", "CLOSE"):
            wrong[f"RED_TRANSACT_{commit}"] = (f"STAND_IN_TRANSACT_WITHOUT=RED_TRANSACT_{commit}",)
        source = ADAPTER / "fs_reliance_edge.c"
        for defines in ((), ("REDCONF_BLOCK_SIZE=8192U", *entry)):
            result = self.compile(self.CONFIGURATION + defines, "-fsyntax-only", source)
            self.assertEqual(0, result.returncode, result.stderr)
        for text, defines in wrong.items():
            with self.subTest(text):
                result = self.compile(self.CONFIGURATION + defines, "-fsyntax-only", source)
                self.assertNotEqual(0, result.returncode)
                self.assertRegex(result.stderr, rf"error: .*{text}")


@unittest.skipUnless(shutil.which("cmake"), "cmake is needed")
class EntryCheckTest(flash_disk.DevicetreeCheck):
    """volume_entry_check.cmake: a devicetree entry that the framework cannot use stops the build."""

    DRIVER = ADAPTER
    SCRIPT = "volume_entry_check.cmake"
    ENTRY = "/crux-framework-storage"
    PARTITION = "/flash/partitions/partition@3000000"
    SETTINGS = {"CONFIG_CRUX_FLASH_DISK": "y", "CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET": 0x3000000 // 512,
                "CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT": 0x8000000 // 512}

    def entry(self, partition=None, enabled=True, **properties):
        properties = {"mount-point": "/data", "automount": "False", "partition": partition or self.PARTITION,
                      **properties}
        return ("crux,fstab,reliance-edge", enabled, properties)

    def result(self, entries, settings=None, flash=("crux,flash-disk", True, {"disk-name": "MMC"}),
               partition=("", True, {"reg": (0x3000000, 0x8000000)})):
        return self.check({"/flash": flash, self.PARTITION: partition, **entries},
                          settings={**self.SETTINGS, **(settings or {})})

    def assert_refused(self, text, *arguments, **keywords):
        code, output = self.result(*arguments, **keywords)
        self.assertNotEqual(0, code)
        self.assertIn(text, output)
        self.assertIn(self.ENTRY, output)

    def test_an_entry_on_a_partition_of_the_flash_disk_passes(self):
        self.assertEqual((0, ""), self.result({self.ENTRY: self.entry()}))

    def test_an_image_without_an_enabled_entry_is_not_checked_here(self):
        nothing = {"CONFIG_CRUX_FLASH_DISK": "", "CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT": 0}
        self.assertEqual((0, ""), self.result({}, nothing))
        self.assertEqual((0, ""), self.result({self.ENTRY: self.entry(enabled=False)}, nothing))

    def test_a_second_entry_is_refused(self):
        self.assert_refused("one volume", {self.ENTRY: self.entry(), "/other": self.entry()})
        self.assertEqual((0, ""), self.result({self.ENTRY: self.entry(), "/other": self.entry(enabled=False)}))

    def test_an_image_without_the_flash_disk_driver_is_refused(self):
        self.assert_refused("CONFIG_CRUX_FLASH_DISK", {self.ENTRY: self.entry()}, {"CONFIG_CRUX_FLASH_DISK": ""})

    def test_a_partition_outside_an_enabled_flash_disk_is_refused(self):
        """The check that no two partitions share a byte covers the enabled children of its partitions node."""
        text = "is not a partition of an enabled crux,flash-disk device"
        for partition in ("/soc/flash/partitions/partition@0", "/flash/partition@3000000",
                          "/flash/partitions/partition@3000000/partition@0"):
            with self.subTest(partition):
                self.assert_refused(text, {self.ENTRY: self.entry(partition),
                                           partition: ("", True, {"reg": (0x3000000, 0x8000000)})})
        self.assert_refused(text, {self.ENTRY: self.entry()}, flash=("crux,flash-disk", False, {"disk-name": "MMC"}))
        self.assert_refused(text, {self.ENTRY: self.entry()}, partition=("", False, {"reg": (0x3000000, 0x8000000)}))

    def test_an_automatic_mount_is_refused(self):
        self.assert_refused("automount", {self.ENTRY: self.entry(automount="True")})

    def test_kconfig_values_that_are_not_the_partition_are_refused(self):
        """The update agent checks its partitions against the two values, so they have to be the volume."""
        for name, value in (("OFFSET", 0), ("OFFSET", 0x3000000 // 512 + 1), ("COUNT", 0), ("COUNT", 8192)):
            with self.subTest(f"{name}={value}"):
                self.assert_refused("98304 and 262144", {self.ENTRY: self.entry()},
                                    {f"CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_{name}": value})

    def test_an_empty_partition_is_refused(self):
        """The defaults follow the partition, so the sector count is 0 too, which means the rest of the disk:
        here the image slot after the partition."""
        slot = "/flash/partitions/partition@3001000"
        for size in (0, 511):
            with self.subTest(size=size):
                self.assert_refused("smaller than one sector", {
                    self.ENTRY: self.entry(), slot: ("", True, {"reg": (0x3001000, 0x800000)})},
                    {"CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT": 0},
                    partition=("", True, {"reg": (0x3000000, size)}))

    def test_a_partition_of_the_bootloader_or_of_the_update_agent_is_refused(self):
        """An overlap check does not see this: the volume is exactly the slot. Zephyr, MCUboot and the update
        agent find their partitions by node label, and the image that runs is the chosen code partition."""
        names = [f"slot{number}_partition" for number in range(16)] + [
            "slot0_ns_partition", "slot1_ns_partition", "boot_partition", "scratch_partition",
            "crux_update_counter_partition", "crux_update_record_partition"]
        for name in (*(f"nodelabel_{name}" for name in names), "chosen_zephyr,code-partition"):
            with self.subTest(name):
                self.assert_refused("is not for a file system", {self.ENTRY: self.entry()}, {name: self.PARTITION})
                self.assertEqual((0, ""), self.result({self.ENTRY: self.entry()}, {name: "/flash/partitions/other"}))

    def test_a_partition_with_the_text_label_of_an_image_is_refused(self):
        """For a slot whose node label is the product's own, as emmc_slot0 in this repository."""
        def labelled(text):
            return {"partition": ("", True, {"reg": (0x3000000, 0x8000000), "label": text})}
        for text in ("image-0", "image-1-nonsecure", "image_def", "Image", "emmc-slot-0", "slot0", "mcuboot",
                     "crux-update-counter", "crux-update-record"):
            with self.subTest(text):
                self.assert_refused("is not for a file system", {self.ENTRY: self.entry()}, **labelled(text))
        for text in ("crux-framework-storage", "storage", "data", "images", "timeslots"):
            with self.subTest(text):
                self.assertEqual((0, ""), self.result({self.ENTRY: self.entry()}, **labelled(text)))

    def test_a_littlefs_entry_on_the_partition_of_the_volume_is_refused(self):
        """Its mount formats a partition that holds no LittleFS, and the volume of an image is none."""
        def littlefs(partition, enabled=True, no_format="False"):
            return {self.ENTRY: self.entry(), "/fstab/lfs": (
                "zephyr,fstab,littlefs", enabled, {"partition": partition, "no-format": no_format})}
        for no_format in ("False", "True"):
            with self.subTest(no_format=no_format):
                self.assert_refused("/fstab/lfs", littlefs(self.PARTITION, no_format=no_format))
        self.assertEqual((0, ""), self.result(littlefs("/flash/partitions/other")))
        self.assertEqual((0, ""), self.result(littlefs(self.PARTITION, enabled=False)))
        both = {**littlefs("/flash/partitions/other"),
                "/fstab/second": ("zephyr,fstab,littlefs", True, {"partition": self.PARTITION})}
        self.assert_refused("/fstab/second", both)

    def test_littlefs_on_the_whole_disk_is_refused(self):
        self.assert_refused("CONFIG_FS_LITTLEFS_BLK_DEV", {self.ENTRY: self.entry()},
                            {"CONFIG_FS_LITTLEFS_BLK_DEV": "y"})


class MountObjectTest(AdapterTest):
    """fstab.c: the mount object of an entry, and the layout of an image that has none."""

    def test_an_entry_defines_the_mount_object(self):
        self.run_program("fstab.c", *volume(0x3000000 // 512, 2048), "STAND_IN_ENTRY", "STAND_IN_FLASH_DISK")

    def layout(self, *defines):
        return self.compile(defines, "-fsyntax-only", ADAPTER / "fstab.c")

    def test_a_volume_without_an_entry_stays_outside_the_partitions(self):
        """The partitions of the stand-in are the sectors 2048 to 4095 and 8192 to 10239."""
        for first, count in ((0, 2048), (4096, 4096), (10240, 1), (2147483647, 2147483647)):
            with self.subTest(f"apart: {first}, {count}"):
                result = self.layout(*volume(first, count), "STAND_IN_FLASH_DISK")
                self.assertEqual(0, result.returncode, result.stderr)
        for first, count in ((0, 2049), (4095, 1), (4096, 4097), (10239, 8), (0, 2147483647)):
            with self.subTest(f"over: {first}, {count}"):
                result = self.layout(*volume(first, count), "STAND_IN_FLASH_DISK")
                self.assertNotEqual(0, result.returncode)
                self.assertRegex(result.stderr, r"error: .*Reliance Edge volume.*overlap")

    def test_a_volume_to_the_end_of_the_disk_needs_an_entry_or_the_statement_of_another_disk(self):
        for first in (0, 10240):
            result = self.layout(*volume(first, 0), "STAND_IN_FLASH_DISK")
            self.assertNotEqual(0, result.returncode)
            self.assertRegex(result.stderr, "error: .*CONFIG_CRUX_FS_RELIANCE_EDGE_OTHER_DISK")
            for passes in (("STAND_IN_FLASH_DISK", "CONFIG_CRUX_FS_RELIANCE_EDGE_OTHER_DISK=1"), ()):
                result = self.layout(*volume(first, 0), *passes)
                self.assertEqual(0, result.returncode, result.stderr)


@unittest.skipUnless(CC, "a C compiler is needed")
class OptionBitsTest(unittest.TestCase):
    """tests/native/file_reliance: how many option bits of the stored format the tested source checks."""

    SUITE = REPO / "tests/native/file_reliance"

    def bits(self, *defines):
        """The value in main.c, as the C preprocessor sees it."""
        lines = re.search(r"^#ifndef MASTER_OPTIONS_USED\n.*?^#endif$", (self.SUITE / "main.c").read_text(),
                          re.DOTALL | re.MULTILINE)
        self.assertIsNotNone(lines, "main.c gives MASTER_OPTIONS_USED a default that the build can replace")
        done = subprocess.run([CC, "-E", "-P", *(f"-D{define}" for define in defines), "-"], text=True, check=True,
                              input=f"{lines.group(0)}\nMASTER_OPTIONS_USED\n", capture_output=True)
        return done.stdout.strip()

    def test_the_default_is_the_six_bits_of_the_west_group_source(self):
        self.assertEqual("6U", self.bits())

    def test_the_build_can_set_another_number(self):
        self.assertEqual("8", self.bits("MASTER_OPTIONS_USED=8"))

    @unittest.skipUnless(shutil.which("cmake"), "cmake is needed")
    def test_the_cmake_option_reaches_the_program_and_is_a_number_of_bits(self):
        """The block of the suite's CMakeLists.txt itself, with the command that takes the result replaced."""
        block = re.search(r"^if\(DEFINED CRUX_RELIANCE_OPTION_BITS\)\n.*?^endif\(\)$",
                          (self.SUITE / "CMakeLists.txt").read_text(), re.DOTALL | re.MULTILINE)
        self.assertIsNotNone(block, "CMakeLists.txt takes CRUX_RELIANCE_OPTION_BITS")
        with tempfile.TemporaryDirectory() as folder:
            script = Path(folder) / "block.cmake"
            script.write_text("function(target_compile_definitions)\n  message(STATUS \"${ARGN}\")\nendfunction()\n"
                              + block.group(0) + "\n")

            def run(*arguments):
                return subprocess.run(["cmake", *arguments, "-P", str(script)], capture_output=True, text=True,
                                      check=False)
            self.assertEqual((0, ""), (run().returncode, run().stdout))
            for bits in ("1", "6", "8"):
                self.assertIn(f"MASTER_OPTIONS_USED={bits}U", run(f"-DCRUX_RELIANCE_OPTION_BITS={bits}").stdout)
            for bits in ("0", "9", "-1", "0x8", "", "all"):
                with self.subTest(bits=bits):
                    result = run(f"-DCRUX_RELIANCE_OPTION_BITS={bits}")
                    self.assertNotEqual(0, result.returncode)
                    self.assertIn("CRUX_RELIANCE_OPTION_BITS", result.stderr)


DEVICETREE = """/dts-v1/;
/ {{
    #address-cells = <1>;
    #size-cells = <1>;
    flash {{
        compatible = "crux,flash-disk";
        disk-name = "MMC";
        partitions {{
            compatible = "fixed-partitions";
            #address-cells = <1>;
            #size-cells = <1>;
            volume_partition: partition@3000000 {{ reg = <0x3000000 0x8000000>; }};
        }};
    }};
    {label}volume {{
        compatible = "crux,fstab,reliance-edge";
        mount-point = "/data";
        partition = <&volume_partition>;
    }};
}};
"""
# Bindings of the nodes above: the two of this repository, and what they need from Zephyr.
FIXED_PARTITIONS = """description: partitions
compatible: "fixed-partitions"
properties:
  compatible: {type: string-array}
  "#address-cells": {type: int}
  "#size-cells": {type: int}
child-binding:
  description: a partition
  properties:
    reg: {type: array}
"""


@unittest.skipUnless(neutral.KCONFIGLIB, "Kconfiglib is not available (ZEPHYR_BASE)")
@unittest.skipIf(sys.version_info < (3, 12), "Zephyr's devicetree library needs Python 3.12")
class KconfigDefaultsTest(unittest.TestCase):
    """The adapter's own Kconfig file, with Zephyr's devicetree functions over a real devicetree."""

    FACTS = ("CRUX_MODULE", "FILE_SYSTEM", "FILE_SYSTEM_MKFS", "DISK_ACCESS", "CRUX_FRAMEWORK",
             "CRUX_FRAMEWORK_STORAGE_KEEP", "BOARD_NATIVE_SIM", "DT_HAS_CRUX_FSTAB_RELIANCE_EDGE_ENABLED")

    def values(self, label="crux_framework_storage: ", entry=True, enabled=()):
        functions = importlib.import_module("kconfigfunctions")
        edtlib = importlib.import_module("devicetree.edtlib")
        bindings = Path(neutral.KCONFIGLIB.__file__).resolve().parents[2] / "dts/bindings"
        with tempfile.TemporaryDirectory() as folder:
            tree = Path(folder) / "tree.dts"
            tree.write_text(DEVICETREE.format(label=label))
            (Path(folder) / "fixed-partitions.yaml").write_text(FIXED_PARTITIONS)
            for name in ("base/base.yaml", "base/pm.yaml", "fs/zephyr,fstab-common.yaml"):
                shutil.copy(bindings / name, folder)
            for name in ("fs/crux,fstab,reliance-edge.yaml", "flash/crux,flash-disk.yaml"):
                shutil.copy(REPO / "zephyr/dts/bindings" / name, folder)
            stub = Path(folder) / "Kconfig"
            stub.write_text(f'source "{ADAPTER}/Kconfig"\n'
                            + "".join(f'config {name}\n    bool "{name}"\n' for name in self.FACTS))
            with mock.patch.multiple(functions, edtlib=edtlib, edt=edtlib.EDT(str(tree), [folder])), \
                    mock.patch.dict(os.environ, {"srctree": folder}):
                kconf = neutral.KCONFIGLIB.Kconfig(str(stub), warn=False)
        facts = self.FACTS[:4] + (self.FACTS[-1:] if entry else ())
        for name in (*facts, "CRUX_FS_RELIANCE_EDGE", *enabled):
            kconf.syms[name].set_value("y")
        return {name: kconf.syms[f"CRUX_FS_RELIANCE_EDGE_{name}"].str_value
                for name in ("SECTOR_OFFSET", "SECTOR_COUNT", "TASK_COUNT", "HANDLE_COUNT", "OTHER_DISK", "FORMAT")}

    def test_the_entry_of_the_framework_gives_the_volume(self):
        values = self.values()
        self.assertEqual(("98304", "262144"), (values["SECTOR_OFFSET"], values["SECTOR_COUNT"]))

    def test_without_that_entry_the_volume_is_the_whole_disk_as_before(self):
        for arguments in (("other: ",), ("crux_framework_storage: ", False)):
            values = self.values(*arguments)
            self.assertEqual(("0", "0", "8", "8"), tuple(values[name] for name in (
                "SECTOR_OFFSET", "SECTOR_COUNT", "TASK_COUNT", "HANDLE_COUNT")))

    def test_a_framework_image_has_room_for_its_threads_and_files(self):
        values = self.values(enabled=("CRUX_FRAMEWORK",))
        self.assertEqual(("16", "12"), (values["TASK_COUNT"], values["HANDLE_COUNT"]))

    def test_an_image_with_an_entry_cannot_say_that_the_volume_is_on_another_disk(self):
        option = "CRUX_FS_RELIANCE_EDGE_OTHER_DISK"
        self.assertEqual("n", self.values("other: ", False)["OTHER_DISK"])
        self.assertEqual("y", self.values("other: ", False, (option,))["OTHER_DISK"])
        self.assertEqual("n", self.values("other: ", True, (option,))["OTHER_DISK"])

    def test_an_image_that_keeps_its_volume_has_no_formatter(self):
        """Zephyr stops a build whose configuration sets an option that its dependencies turn off."""
        formatter, keep = "CRUX_FS_RELIANCE_EDGE_FORMAT", "CRUX_FRAMEWORK_STORAGE_KEEP"
        self.assertEqual("y", self.values(enabled=(formatter,))["FORMAT"])
        self.assertEqual("n", self.values(enabled=(formatter, keep))["FORMAT"])
        # The simulated device of a test prepares its own volume.
        self.assertEqual("y", self.values(enabled=(formatter, keep, "BOARD_NATIVE_SIM"))["FORMAT"])


if __name__ == "__main__":
    unittest.main()
