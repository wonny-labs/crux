# SPDX-License-Identifier: Apache-2.0
"""The base image with network settings that a restart keeps (tests/board_images/network_settings).

The image is the base image of tests/framework/fixture/image with one more fragment and overlay. These
checks hold what a missing Kconfig dependency would drop with a warning only, that the image formats
nothing unless it is the preparation image, and that the commands of the README build the base image.
"""
import re
import unittest

from test_base_measurement import IMAGE, ROOT, assignments, base_overlays, read

FOLDER = ROOT / "tests" / "board_images" / "network_settings"


def overlay_code():
    return re.sub(r"/\*.*?\*/", " ", read(FOLDER / "network_settings.overlay"), flags=re.DOTALL)


class Configuration(unittest.TestCase):
    def test_the_image_saves_the_address_and_offers_dhcp(self):
        values = assignments(FOLDER / "network_settings.conf")
        for name in ("CRUX_NETWORK_SETTINGS", "NET_DHCPV4", "CRUX_NETWORK_SETTINGS_DHCP", "SETTINGS",
                     "SETTINGS_FILE", "CRUX_CONFIGURATION_SETTINGS_FILE_ANY_FS"):
            with self.subTest(name):
                self.assertEqual("y", values.get(name))

    def test_the_volume_is_littlefs_on_the_card_and_fatfs_is_off(self):
        values = assignments(FOLDER / "network_settings.conf")
        # Only FatFs turns the disk layer on by itself.
        for name in ("CRUX_FILE_LITTLEFS_BLK_DEV", "DISK_ACCESS", "DISK_DRIVER_SDMMC", "IMX_USDHC"):
            with self.subTest(name):
                self.assertEqual("y", values.get(name))
        for name in ("FAT_FILESYSTEM_ELM", "CRUX_FILE_FATFS_RT1060_RAM_DISK", "DISK_DRIVER_RAM"):
            with self.subTest(name):
                self.assertEqual("n", values.get(name))
        self.assertTrue(values["SETTINGS_FILE_PATH"].startswith('"/lfs/'))

    def test_only_the_preparation_image_formats(self):
        self.assertEqual("y", assignments(FOLDER / "network_settings.conf").get("CRUX_FRAMEWORK_STORAGE_KEEP"))
        self.assertEqual({"CRUX_FRAMEWORK_STORAGE_KEEP": "n"}, assignments(FOLDER / "prepare.conf"))
        self.assertEqual("y", assignments(IMAGE / "conf" / "base.conf").get("FILE_SYSTEM_MKFS"))


class Devicetree(unittest.TestCase):
    def test_the_volume_is_the_card_and_no_flash_partition_is_named(self):
        code = overlay_code()
        self.assertEqual(['"crux,fstab,littlefs-disk"'],
                         [name for name in re.findall(r'compatible = ("[^"]*")', code) if "fstab," in name])
        self.assertRegex(code, r"disk = <&crux_sd_card>;")
        self.assertRegex(code, r"&usdhc1 \{\s*crux_sd_card: sdmmc \{")
        self.assertNotRegex(code, r"partition|flexspi|is25|flash")


class Commands(unittest.TestCase):
    def builds(self):
        blocks = re.findall(r"```sh\n(.*?)```", read(FOLDER / "README.md"), re.DOTALL)
        return [block for block in blocks if "west build" in block]

    def test_both_images_are_the_base_image_with_this_folder(self):
        folder = "$PWD/tests/board_images/network_settings"
        fragments = f"-DEXTRA_CONF_FILE=conf/base.conf;{folder}/network_settings.conf"
        builds = self.builds()
        self.assertEqual(2, len(builds))
        for build in builds:
            self.assertIn("tests/framework/fixture/image -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", build)
            self.assertIn(f'"-DEXTRA_DTC_OVERLAY_FILE={base_overlays()};{folder}/network_settings.overlay"', build)
        self.assertIn(f'"{fragments}"', builds[0])
        self.assertIn(f'"{fragments};{folder}/prepare.conf"', builds[1])

    def test_the_suite_list_names_the_folder(self):
        self.assertIn("`tests/board_images/network_settings/`", read(ROOT / "tests" / "suites.md"))


if __name__ == "__main__":
    unittest.main()
