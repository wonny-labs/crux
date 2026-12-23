# SPDX-License-Identifier: Apache-2.0
"""Checks of the framework's volume on a persistent medium, CRUX_FRAMEWORK_STORAGE_KEEP of framework/Kconfig.

With the option the image never formats a volume that does not mount. The host test test_storage_mount.c
runs the mount, and the native_sim scenario persistent_volume runs the start of the framework on a blank and
on a damaged volume, and cuts the power during an upload.
"""

import pathlib
import re
import sys
import tempfile
import unittest

from test_framework_ssh import ROOT, c_code, conf_values, read

sys.path.insert(0, str(ROOT / "tests" / "build"))
from test_board_neutral_zephyr import KCONFIGLIB  # noqa: E402

KEEP = "CRUX_FRAMEWORK_STORAGE_KEEP"
PROVIDER = "CRUX_FILE_LITTLEFS_FLASH_DISK"
FACTS = ("CRUX_TIME", "CRUX_LOGGING", "MULTITHREADING", "CRUX_ACCESS", "CRUX_CONFIG_SERVICE",
         "CRUX_MGMT_STATUS", "CRUX_SYSTEM", "FILE_SYSTEM")
SCENARIO = "tests/framework/persistent_volume"


@unittest.skipUnless(KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class KconfigEvaluation(unittest.TestCase):
    """framework/Kconfig itself, evaluated."""

    def value(self, **settings):
        with tempfile.TemporaryDirectory() as directory:
            stub = pathlib.Path(directory) / "Kconfig"
            stub.write_text("".join(f'config {name}\n\tbool "{name}"\n' for name in FACTS + (PROVIDER,)) +
                            f'source "{ROOT / "framework/Kconfig"}"\n')
            kconf = KCONFIGLIB.Kconfig(str(stub), warn=False)
        for name in FACTS + ("CRUX_FRAMEWORK",):
            kconf.syms[name].set_value("y")
        for name, value in settings.items():
            kconf.syms[name].set_value(value)
        return kconf.syms[KEEP].str_value

    def test_an_image_without_a_persistent_provider_formats_as_before(self):
        self.assertEqual("n", self.value())

    def test_the_flash_disk_provider_keeps_the_volume_unless_the_image_says_otherwise(self):
        self.assertEqual("y", self.value(**{PROVIDER: "y"}))
        # The image that prepares a device.
        self.assertEqual("n", self.value(**{PROVIDER: "y", KEEP: "n"}))

    def test_an_image_with_another_file_system_can_keep_its_volume(self):
        self.assertEqual("y", self.value(**{KEEP: "y"}))


class Start(unittest.TestCase):
    def test_the_option_chooses_the_policy_of_the_only_mount(self):
        self.assertRegex(c_code(read("framework/src/storage_port.h")),
                         rf"#ifdef CONFIG_{KEEP}\s+"
                         r"#define STORAGE_PORT_IMAGE_POLICY STORAGE_PORT_KEEP_VOLUME\s+#else\s+"
                         r"#define STORAGE_PORT_IMAGE_POLICY STORAGE_PORT_FORMAT_ON_FAILED_MOUNT\s+#endif")
        code = c_code(read("framework/compose/access_start.c"))
        self.assertEqual(["STORAGE_PORT_IMAGE_POLICY"],
                         re.findall(r"crux_framework_storage_port_mount\((\w+)\)", code))

    def test_the_log_gives_the_error_and_a_restart_before_the_preparation(self):
        # Preparing the device deletes the volume, and a read error may be gone after a restart.
        code = c_code(read("framework/compose/access_start.c"))
        texts = re.findall(r'"(storage volume not mounted[^;]*?)",\s*crux_framework_storage_port_mount_error\(\)', code)
        self.assertEqual(1, len(texts))
        text = re.sub(r'"\s*"', "", texts[0])
        self.assertIn("(error %d)", text)
        self.assertIn("not formatted", text)
        self.assertLess(text.index("restart first"), text.index("prepare"))
        # The longest error and the end of the text fit in the smallest log text.
        self.assertLess(len(text) - len("%d") + len("-2147483648"), 128)

    def test_the_only_format_call_is_left_out_of_an_image_that_keeps_the_volume(self):
        code = c_code(read("framework/compose/storage_mount.c"))
        guard = f"#if defined(CONFIG_FILE_SYSTEM_MKFS) && !defined(CONFIG_{KEEP})"
        self.assertEqual(1, code.count(guard))
        before, rest = code.split(guard)
        self.assertNotIn("fs_mkfs", before)
        self.assertIn("fs_mkfs", rest[:rest.index("\nstorage_port_status_t")])
        self.assertNotIn("fs_mkfs", rest[rest.index("\nstorage_port_status_t"):])
        others = [path for path in (ROOT / "framework").rglob("*.c") if "fs_mkfs" in c_code(path.read_text())]
        self.assertEqual([ROOT / "framework/compose/storage_mount.c"], others)


class Scenario(unittest.TestCase):
    def test_every_case_is_run(self):
        cases = read(f"{SCENARIO}/testcase.yaml")
        for case in ("power_cut", "blank", "damaged", "unreadable", "prepare"):
            self.assertIn(f"crux.framework.native_sim.persistent_volume.{case}:", cases)
            self.assertIn(f"CRUX_PERSISTENT_VOLUME_SCENARIO={case}\n", cases)
        # Only the image that prepares the volume may format it.
        self.assertEqual(1, cases.count(f"CONFIG_{KEEP}=n"))
        self.assertNotIn(f"CONFIG_{KEEP}", conf_values(f"{SCENARIO}/prj.conf"))

    def test_the_volume_is_beside_the_slots_and_zephyr_does_not_format_it(self):
        overlay = c_code(read(f"{SCENARIO}/app.overlay"))
        entry = overlay[overlay.index("crux_framework_storage:"):]
        self.assertRegex(entry[:entry.index("}")], r"\n\s*no-format;")
        ranges = [(int(start, 16), int(size, 16))
                  for start, size in re.findall(r"reg = <(0x\w+) (0x\w+)>;", overlay)]
        self.assertEqual(5, len(ranges))
        for (start, size), (following, _) in zip(ranges, ranges[1:]):
            self.assertEqual(start + size, following)

    def test_the_image_has_no_other_file_system(self):
        values = conf_values(f"{SCENARIO}/prj.conf")
        self.assertEqual("y", values[f"CONFIG_{PROVIDER}"])
        for name in ("CONFIG_FAT_FILESYSTEM_ELM", "CONFIG_DISK_DRIVER_RAM", "CONFIG_FS_LITTLEFS_BLK_DEV"):
            self.assertNotIn(name, values)


if __name__ == "__main__":
    unittest.main()
