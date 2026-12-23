# SPDX-License-Identifier: Apache-2.0
"""The build-time layout checks of a crux,flash-disk device.

The device holds the image slots, the metadata partitions of the update agent and the partition of a file
system volume on one eMMC. No two partitions may share a byte, and no FAT volume of the devicetree may be on
the disk below the device, because FAT takes the disk and not a partition. The same holds for ext2. Two devices on one disk would each
check only their own partitions. These cases run on the host without Zephyr. They compile the range check of
zephyr/drivers/flash/flash_disk_layout.h, and run the CMake checks of that
folder against stand-ins of Zephyr's devicetree functions. The
devicetree wiring is built by the native_sim images that have the device.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
DRIVER = REPO / "zephyr/drivers/flash"
CC = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
CMAKE = shutil.which("cmake")
MESSAGE = "partitions /flash/slot and /flash/volume overlap"


@unittest.skipUnless(CC, "a C compiler is needed")
class PartitionsApartTest(unittest.TestCase):
    def check(self, first, second, checked_elsewhere=0):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "layout.c"
            source.write_text(
                "#define BUILD_ASSERT(expr, msg) _Static_assert(expr, msg)\n"
                '#include "flash_disk_layout.h"\n'
                f'FLASH_DISK_PARTITIONS_APART({checked_elsewhere}, "/flash/slot", {first[0]}, {first[1]}, '
                f'"/flash/volume", {second[0]}, {second[1]})\n')
            return subprocess.run([CC, "-std=c11", "-fsyntax-only", "-Wall", "-Wextra", "-Werror",
                                   f"-I{DRIVER}", str(source)], capture_output=True, text=True, check=False)

    def assert_passes(self, *arguments):
        result = self.check(*arguments)
        self.assertEqual(0, result.returncode, result.stderr)

    def assert_overlap(self, *arguments):
        result = self.check(*arguments)
        self.assertNotEqual(0, result.returncode)
        errors = [line for line in result.stderr.splitlines() if "error:" in line]
        self.assertEqual(1, len(errors), result.stderr)
        self.assertIn(MESSAGE, errors[0])

    def test_a_volume_over_a_slot_fails(self):
        slot = (0x10000, 0x10000)
        for volume in ((0x1F000, 0x10000), (0x0, 0x11000), (0x14000, 0x1000), (0x0, 0x100000), slot):
            with self.subTest(volume=volume):
                self.assert_overlap(slot, volume)

    def test_partitions_that_touch_pass(self):
        self.assert_passes((0x10000, 0x10000), (0x20000, 0x10000))
        self.assert_passes((0x10000, 0x10000), (0x0, 0x10000))

    def test_a_partition_that_ends_at_4_gib_is_not_taken_for_an_empty_one(self):
        # In 32 bits the end of the volume wraps to 0, and the overlap would pass.
        self.assert_overlap((0xFFFF0000, 0x1000), (0xFFFE0000, 0x20000))

    def test_a_pair_that_is_checked_in_the_other_order_is_not_checked_twice(self):
        self.assert_passes((0x10000, 0x10000), (0x10000, 0x10000), 1)


@unittest.skipUnless(CMAKE, "cmake is needed")
class DevicetreeCheck(unittest.TestCase):
    """nodes: path -> (compatible, enabled, properties)."""

    DRIVER = DRIVER
    SCRIPT = None
    FLASH = {"/flash": ("crux,flash-disk", True, {"disk-name": "MMC"})}
    STAND_INS = """
function(dt_comp_path var)
  set(${var} ${paths_${ARGV2}} PARENT_SCOPE)
endfunction()
function(dt_node_has_status var)
  set(${var} "${enabled_${ARGV2}}" PARENT_SCOPE)
endfunction()
function(dt_prop var)
  set(${var} "${value_${ARGV2}_${ARGV4}}" PARENT_SCOPE)
endfunction()
function(dt_nodelabel var)
  set(${var} "${nodelabel_${ARGV2}}" PARENT_SCOPE)
endfunction()
function(dt_chosen var)
  set(${var} "${chosen_${ARGV2}}" PARENT_SCOPE)
endfunction()
function(dt_reg_addr var)
  list(GET "value_${ARGV2}_reg" 0 value)
  set(${var} "${value}" PARENT_SCOPE)
endfunction()
function(dt_reg_size var)
  list(GET "value_${ARGV2}_reg" 1 value)
  set(${var} "${value}" PARENT_SCOPE)
endfunction()
"""

    def check(self, nodes, fat=True, ext2=True, settings=None):
        lines = [self.STAND_INS]
        by_compatible = {}
        for path, (compatible, enabled, properties) in nodes.items():
            by_compatible.setdefault(compatible, []).append(path)
            lines.append(f'set("enabled_{path}" {"TRUE" if enabled else "FALSE"})')
            if "reg" in properties:
                properties = {**properties, "reg": ";".join(map(hex, properties["reg"]))}
            lines += [f'set("value_{path}_{name}" "{value}")' for name, value in properties.items()]
        lines += [f'set("paths_{name}" "{";".join(paths)}")' for name, paths in by_compatible.items()]
        lines.append(f"set(CONFIG_FAT_FILESYSTEM_ELM {'y' if fat else ''})")
        lines.append(f"set(CONFIG_FILE_SYSTEM_EXT2 {'y' if ext2 else ''})")
        lines += [f"set({name} {value})" for name, value in (settings or {}).items()]
        lines.append(f'include("{self.DRIVER}/{self.SCRIPT}")')
        with tempfile.TemporaryDirectory() as folder:
            script = Path(folder) / "check.cmake"
            script.write_text("\n".join(lines) + "\n")
            result = subprocess.run([CMAKE, "-P", str(script)], capture_output=True, text=True, check=False)
        return result.returncode, " ".join((result.stdout + result.stderr).split())


class FatVolumeTest(DevicetreeCheck):
    SCRIPT = "fat_volume_check.cmake"

    def fat(self, mount_point, enabled=True):
        return {**self.FLASH, "/fstab/data": ("zephyr,fstab,fatfs", enabled, {"mount-point": mount_point})}

    def test_a_fat_volume_on_the_disk_of_the_slots_is_refused(self):
        # FatFs finds a volume by the name before the first colon in any case, or by its number, and takes
        # volume 0 for a mount point without a colon.
        for mount_point in ("/MMC:", "/mmc:", "/MMC:/sub", "/mmc:/sub:x", "/0:", "/0:/sub", "/data", "/MMC"):
            with self.subTest(mount_point=mount_point):
                code, output = self.check(self.fat(mount_point))
                self.assertNotEqual(0, code)
                self.assertIn("FAT volume /fstab/data", output)
                self.assertIn("/flash", output)

    def test_a_fat_volume_on_another_disk_passes(self):
        for mount_point in ("/SD:", "/SD:/sub", "/SD:/MMC:", "/RAM:", "/MMC2:"):
            with self.subTest(mount_point=mount_point):
                code, output = self.check(self.fat(mount_point))
                self.assertEqual(0, code, output)

    def test_every_device_and_every_volume_is_checked(self):
        nodes = {"/flash": ("crux,flash-disk", True, {"disk-name": "MMC"}),
                 "/other": ("crux,flash-disk", True, {"disk-name": "SD2"}),
                 "/fstab/card": ("zephyr,fstab,fatfs", True, {"mount-point": "/SD:"}),
                 "/fstab/data": ("zephyr,fstab,fatfs", True, {"mount-point": "/SD2:"})}
        code, output = self.check(nodes)
        self.assertNotEqual(0, code)
        self.assertIn("FAT volume /fstab/data", output)
        self.assertIn("/other", output)

    def test_a_disabled_node_does_not_count(self):
        code, output = self.check(self.fat("/MMC:", enabled=False))
        self.assertEqual(0, code, output)
        nodes = self.fat("/MMC:")
        nodes["/flash"] = ("crux,flash-disk", False, {"disk-name": "MMC"})
        code, output = self.check(nodes)
        self.assertEqual(0, code, output)

    def test_an_image_without_fat_or_without_a_volume_passes(self):
        self.assertEqual(0, self.check(self.fat("/MMC:"), fat=False)[0])
        self.assertEqual(0, self.check(self.FLASH)[0])


class Ext2VolumeTest(DevicetreeCheck):
    SCRIPT = "ext2_volume_check.cmake"

    def ext2(self, disk, enabled=True):
        return {**self.FLASH, "/fstab/data": ("zephyr,fstab,ext2", enabled, {"disk-name": disk})}

    def test_an_ext2_volume_on_the_disk_of_the_slots_is_refused(self):
        code, output = self.check(self.ext2("MMC"))
        self.assertNotEqual(0, code)
        self.assertIn("ext2 volume /fstab/data is on the disk MMC of the flash device /flash", output)

    def test_other_images_pass(self):
        for nodes, ext2 in ((self.ext2("SD"), True), (self.ext2("MMC", enabled=False), True),
                            (self.FLASH, True), (self.ext2("MMC"), False)):
            with self.subTest(nodes=nodes, ext2=ext2):
                code, output = self.check(nodes, ext2=ext2)
                self.assertEqual(0, code, output)


class OneDevicePerDiskTest(DevicetreeCheck):
    SCRIPT = "one_device_per_disk.cmake"

    def second(self, disk, enabled=True):
        return {**self.FLASH, "/second": ("crux,flash-disk", enabled, {"disk-name": disk})}

    def test_two_devices_on_one_disk_are_refused(self):
        code, output = self.check(self.second("MMC"), fat=False)
        self.assertNotEqual(0, code)
        self.assertIn("/flash and /second are on the same disk, MMC", output)

    def test_devices_on_their_own_disks_pass(self):
        for nodes in (self.FLASH, self.second("SD"), self.second("MMC", enabled=False), {}):
            with self.subTest(nodes=list(nodes)):
                code, output = self.check(nodes, fat=False)
                self.assertEqual(0, code, output)


class WiringTest(unittest.TestCase):
    def test_the_driver_runs_the_checks(self):
        driver = (DRIVER / "flash_disk.c").read_text()
        self.assertIn('#include "flash_disk_layout.h"', driver)
        self.assertIn("FLASH_DISK_PARTITIONS_APART(", driver)
        cmake = (DRIVER / "CMakeLists.txt").read_text()
        for script in (FatVolumeTest.SCRIPT, Ext2VolumeTest.SCRIPT, OneDevicePerDiskTest.SCRIPT):
            self.assertIn(f'include("${{CMAKE_CURRENT_LIST_DIR}}/{script}")', cmake)


if __name__ == "__main__":
    unittest.main()
