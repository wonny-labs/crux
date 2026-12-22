"""The build-time layout check of the update agent's counter and record partitions.

No file system volume and no other partition may cover crux_update_counter_partition or
crux_update_record_partition. The check is a set of BUILD_ASSERTs in
components/update_agent/ports/zephyr/update_agent_layout.h. These cases run on the host without
Zephyr: they compile the header's range checks with the C compiler, with the Kconfig values that a
Zephyr build would define, and expect one clear error for a layout that overlaps. Adjacent ranges
(one ends where the other starts) pass. The devicetree wiring is built by the update agent's
native_sim configurations (scripts/test-update-agent-native.sh).
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

import test_board_neutral_zephyr as neutral

REPO = Path(__file__).resolve().parents[2]
PORT = REPO / "components/update_agent/ports/zephyr"
HEADER = PORT / "update_agent_layout.h"
CC = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
OPTION = "CRUX_UPDATE_AGENT_DISK_VOLUME_CHECK"
SECTOR = 512

# The counter partition of the eMMC test layout: 16 KiB at 0x20000, sectors 256 to 287.
COUNTER = ("crux_update_counter_partition", 0x20000, 0x4000)
RELIANCE_MESSAGE = ("crux_update_counter_partition overlaps the Reliance Edge volume: set "
                    "CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET and _SECTOR_COUNT outside it")
LITTLEFS_MESSAGE = ("crux_update_counter_partition is on a disk that LittleFS on a block device "
                    "(CONFIG_FS_LITTLEFS_BLK_DEV) uses from its first sector to its last")
SIBLING_MESSAGE = "crux_update_counter_partition overlaps another partition"


def reliance(offset, count):
    return {"CONFIG_CRUX_FS_RELIANCE_EDGE": 1, "CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET": offset,
            "CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT": count}


@unittest.skipUnless(CC, "a C compiler is needed")
class RangeCheckTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.dir = Path(folder.name)

    def compile(self, body, configs, check=True):
        """Compile one translation unit; Kconfig values as Zephyr's autoconf.h defines them."""
        defines = {f"CONFIG_{OPTION}": 1, **configs} if check else dict(configs)
        lines = [f"#define {name} {value}" for name, value in defines.items()]
        lines += ["#define BUILD_ASSERT(expr, msg) _Static_assert(expr, msg)",
                  '#include "update_agent_layout.h"', body, ""]
        source = self.dir / "layout.c"
        source.write_text("\n".join(lines))
        return subprocess.run([CC, "-std=c11", "-fsyntax-only", "-Wall", "-Wextra", "-Werror",
                               f"-I{PORT}", str(source)], capture_output=True, text=True, check=False)

    def volumes(self, configs, partition=COUNTER, check=True):
        name, start, size = partition
        return self.compile(f'CRUX_UPDATE_LAYOUT_CHECK_DISK_VOLUMES("{name}", {start}, {size})',
                            configs, check)

    def sibling(self, same, other_start, other_size):
        name, start, size = COUNTER
        return self.compile(f'CRUX_UPDATE_LAYOUT_CHECK_SIBLING("{name}", {same}, {start}, {size}, '
                            f'{other_start}, {other_size})', {})

    def assert_passes(self, result):
        self.assertEqual(0, result.returncode, result.stderr)

    def assert_fails_with(self, result, message):
        self.assertNotEqual(0, result.returncode)
        errors = [line for line in result.stderr.splitlines() if "error:" in line]
        self.assertEqual(1, len(errors), result.stderr)
        self.assertIn(message, errors[0])

    def test_reliance_edge_on_the_whole_disk_fails(self):
        self.assert_fails_with(self.volumes(reliance(0, 0)), RELIANCE_MESSAGE)

    def test_reliance_edge_from_inside_the_partition_fails(self):
        self.assert_fails_with(self.volumes(reliance(0x24000 // SECTOR - 1, 0)), RELIANCE_MESSAGE)

    def test_reliance_edge_ending_inside_the_partition_fails(self):
        self.assert_fails_with(self.volumes(reliance(0, 0x20000 // SECTOR + 1)), RELIANCE_MESSAGE)

    def test_reliance_edge_starting_where_the_partition_ends_passes(self):
        self.assert_passes(self.volumes(reliance(0x24000 // SECTOR, 0)))

    def test_reliance_edge_ending_where_the_partition_starts_passes(self):
        self.assert_passes(self.volumes(reliance(0, 0x20000 // SECTOR)))

    def test_reliance_edge_far_out_on_a_large_disk_passes(self):
        self.assert_passes(self.volumes(reliance(0x7FFFFFFF, 0x7FFFFFFF)))

    def test_reliance_edge_at_4_gib_passes(self):
        # The volume starts at byte 0x100000000. In 32 bits that start wraps to 0, and the volume,
        # 0x24000 bytes long, would cover the counter partition: only 64-bit arithmetic passes.
        self.assert_passes(self.volumes(reliance(0x800000, 0x24000 // SECTOR)))

    def test_littlefs_on_the_disk_fails(self):
        self.assert_fails_with(self.volumes({"CONFIG_FS_LITTLEFS_BLK_DEV": 1}), LITTLEFS_MESSAGE)

    def test_no_disk_file_system_passes(self):
        self.assert_passes(self.volumes({}))

    def test_with_the_check_off_a_volume_on_another_disk_passes(self):
        configs = {**reliance(0, 0), "CONFIG_FS_LITTLEFS_BLK_DEV": 1}
        self.assert_passes(self.volumes(configs, check=False))

    def test_an_overlapping_partition_fails(self):
        self.assert_fails_with(self.sibling(0, 0x23000, 0x2000), SIBLING_MESSAGE)
        self.assert_fails_with(self.sibling(0, 0x1F000, 0x2000), SIBLING_MESSAGE)
        self.assert_fails_with(self.sibling(0, 0x0, 0x40000), SIBLING_MESSAGE)

    def test_adjacent_partitions_pass(self):
        self.assert_passes(self.sibling(0, 0x24000, 0x4000))
        self.assert_passes(self.sibling(0, 0x10000, 0x10000))

    def test_the_partition_itself_passes(self):
        self.assert_passes(self.sibling(1, COUNTER[1], COUNTER[2]))


class WiringTest(unittest.TestCase):
    def test_each_partition_provider_runs_the_check(self):
        for name, label in (("update_agent_counter_flash.c", "crux_update_counter_partition"),
                            ("update_agent_record_flash.c", "crux_update_record_partition"),
                            ("update_agent_nvs.c", "crux_update_record_partition")):
            with self.subTest(provider=name):
                text = (PORT / name).read_text()
                self.assertIn('#include "update_agent_layout.h"', text)
                self.assertRegex(text, rf"(?m)^CRUX_UPDATE_LAYOUT_CHECK_PARTITION\({label}\)$")

    def test_the_option_is_on_by_default_and_needs_a_partition_provider(self):
        block = neutral.kconfig_block(OPTION)
        self.assertIsNotNone(block, f"config {OPTION} is missing")
        self.assertRegex(block, r'(?m)^\s+bool "')
        self.assertRegex(block, r"(?m)^\s+default y$")
        self.assertRegex(block, r"CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH")
        self.assertRegex(block, r"CRUX_UPDATE_AGENT_RECORD_FLASH")
        self.assertRegex(block, r"CRUX_UPDATE_AGENT_RECORD_NVS")
        self.assertIn("CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET", block)
        self.assertIn("FS_LITTLEFS_BLK_DEV", block)
        # The block holds one prompt: the option's own, not the next symbol's.
        self.assertEqual(1, len(re.findall(r'(?m)^\s+bool "', block)), block)


if __name__ == "__main__":
    unittest.main()
