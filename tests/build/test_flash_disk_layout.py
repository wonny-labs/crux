# SPDX-License-Identifier: Apache-2.0
"""The build-time layout checks of a crux,flash-disk device.

The device holds the image slots, the metadata partitions of the update agent and the partition of a file
system volume on one eMMC. No two partitions may share a byte, and no FAT volume of the devicetree may be on
the disk below the device, because FAT takes the disk and not a partition. These cases run on the host
without Zephyr. They compile the range check of zephyr/drivers/flash/flash_disk_layout.h, and run the FAT
check of zephyr/drivers/flash/fat_volume_check.cmake against stand-ins of Zephyr's devicetree functions. The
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
class FatVolumeTest(unittest.TestCase):
    """nodes: path -> (compatible, enabled, properties)."""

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
"""

    def check(self, nodes, fat=True):
        lines = [self.STAND_INS]
        by_compatible = {}
        for path, (compatible, enabled, properties) in nodes.items():
            by_compatible.setdefault(compatible, []).append(path)
            lines.append(f'set("enabled_{path}" {"TRUE" if enabled else "FALSE"})')
            lines += [f'set("value_{path}_{name}" "{value}")' for name, value in properties.items()]
        lines += [f'set("paths_{name}" "{";".join(paths)}")' for name, paths in by_compatible.items()]
        lines.append(f"set(CONFIG_FAT_FILESYSTEM_ELM {'y' if fat else ''})")
        lines.append(f'include("{DRIVER}/fat_volume_check.cmake")')
        with tempfile.TemporaryDirectory() as folder:
            script = Path(folder) / "check.cmake"
            script.write_text("\n".join(lines) + "\n")
            result = subprocess.run([CMAKE, "-P", str(script)], capture_output=True, text=True, check=False)
        return result.returncode, " ".join((result.stdout + result.stderr).split())

    def fat(self, mount_point, enabled=True):
        return {**self.FLASH, "/fstab/data": ("zephyr,fstab,fatfs", enabled, {"mount-point": mount_point})}

    def test_a_fat_volume_on_the_disk_of_the_slots_is_refused(self):
        # FatFs finds a volume by its name in any case, and by its number.
        for mount_point in ("/MMC:", "/mmc:", "/0:"):
            with self.subTest(mount_point=mount_point):
                code, output = self.check(self.fat(mount_point))
                self.assertNotEqual(0, code)
                self.assertIn("FAT volume /fstab/data", output)
                self.assertIn("/flash", output)

    def test_a_fat_volume_on_another_disk_passes(self):
        for mount_point in ("/SD:", "/RAM:", "/MMC2:"):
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


class WiringTest(unittest.TestCase):
    def test_the_driver_runs_both_checks(self):
        driver = (DRIVER / "flash_disk.c").read_text()
        self.assertIn('#include "flash_disk_layout.h"', driver)
        self.assertIn("FLASH_DISK_PARTITIONS_APART(", driver)
        self.assertIn("fat_volume_check.cmake", (DRIVER / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
