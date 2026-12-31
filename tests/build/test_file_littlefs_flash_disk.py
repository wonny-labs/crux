# SPDX-License-Identifier: Apache-2.0
"""The File provider on LittleFS over a partition of a crux,flash-disk device.

`CONFIG_CRUX_FILE_LITTLEFS_FLASH_DISK` puts the volume on a partition beside the image slots of the same
eMMC. These checks run on the host: they evaluate zephyr/Kconfig, configure the provider's real
CMakeLists.txt, run the preprocessor over file_native.c, and compile its checks of the devicetree entry. The
native_sim scenario tests/framework/persistent_volume runs the provider.
"""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

import test_board_neutral_zephyr as neutral
import test_file_littlefs_selection as block_device

REPO = Path(__file__).resolve().parents[2]
SYMBOL = "CRUX_FILE_LITTLEFS_FLASH_DISK"
CONFIG = f"CONFIG_{SYMBOL}"
NEEDED = ("FILE_SYSTEM", "FILE_SYSTEM_LITTLEFS", "FS_LITTLEFS_FMP_DEV", "CRUX_FLASH_DISK")
OTHER_SELECTIONS = block_device.OTHER_SELECTIONS + ("CRUX_FILE_LITTLEFS_BLK_DEV",)
# What makes the volume unsafe or unusable: another file system that takes a whole disk, and a device that
# does not write or erase.
REFUSED = ("FAT_FILESYSTEM_ELM", "FS_LITTLEFS_BLK_DEV", "CRUX_FLASH_DISK_READ_ONLY",
           "CRUX_FLASH_DISK_REFUSE_ERASE")


def settings(**extra):
    values = {f"CONFIG_{name}": "y" for name in NEEDED + (SYMBOL,)}
    values.update({"CONFIG_CRUX_FILE_POOL_SIZE": "4", "CONFIG_CRUX_FILE_DIR_POOL_SIZE": "2"}, **extra)
    return values


@unittest.skipUnless(neutral.KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class KconfigEvaluation(block_device.KconfigEvaluation):
    STUB = block_device.KconfigEvaluation.STUB + """
config DT_HAS_CRUX_FLASH_DISK_ENABLED
    bool "dt flash disk"
config FLASH_HAS_DRIVER_ENABLED
    bool
config FLASH_HAS_PAGE_LAYOUT
    bool
config FLASH_HAS_EXPLICIT_ERASE
    bool
config FS_LITTLEFS_FMP_DEV
    bool "flash map"
config FS_LITTLEFS_READ_SIZE
    int "read"
    default 16
config FS_LITTLEFS_PROG_SIZE
    int "prog"
    default 16
"""
    FACTS = ("CRUX_MODULE", "DISK_ACCESS", "DISK_DRIVER_MMC", "DT_HAS_CRUX_FLASH_DISK_ENABLED") + NEEDED

    def test_a_flash_disk_makes_it_available_with_sizes_of_one_page(self):
        kconf = self.kconf(*self.FACTS, SYMBOL)
        self.assertEqual("y", self.value(kconf, SYMBOL))
        self.assertEqual("512", self.value(kconf, "FS_LITTLEFS_READ_SIZE"))
        self.assertEqual("4096", self.value(kconf, "FS_LITTLEFS_PROG_SIZE"))
        self.assertEqual("4096", self.value(kconf, "FS_LITTLEFS_CACHE_SIZE"))

    def test_it_is_off_and_the_sizes_are_untouched_by_default(self):
        kconf = self.kconf(*self.FACTS)
        self.assertEqual("n", self.value(kconf, SYMBOL))
        self.assertEqual("16", self.value(kconf, "FS_LITTLEFS_READ_SIZE"))
        self.assertEqual("16", self.value(kconf, "FS_LITTLEFS_PROG_SIZE"))
        self.assertEqual("64", self.value(kconf, "FS_LITTLEFS_CACHE_SIZE"))

    def test_a_missing_fact_removes_it(self):
        for missing in NEEDED:
            with self.subTest(missing=missing):
                kconf = self.kconf(*[name for name in self.FACTS if name != missing], SYMBOL)
                self.assertEqual("n", self.value(kconf, SYMBOL))

    def test_the_usdhc_alignment_default_covers_it(self):
        kconf = self.kconf(*self.FACTS, "SDHC", "IMX_USDHC", SYMBOL)
        self.assertEqual("32", self.value(kconf, "SDHC_BUFFER_ALIGNMENT"))

    def test_the_framework_keeps_the_volume_by_default_with_the_persistent_providers_only(self):
        block = neutral.kconfig_block("CRUX_FRAMEWORK_STORAGE_KEEP", REPO / "framework/Kconfig")
        self.assertIsNotNone(block, "config CRUX_FRAMEWORK_STORAGE_KEEP is missing")
        self.assertEqual([f"y if {SYMBOL} || CRUX_FILE_LITTLEFS_BLK_DEV || CRUX_FILE_RELIANCE_EDGE"], re.findall(r"(?m)^\s+default (.*)$", block))
        self.assertRegex(block, r"(?m)^\s+depends on CRUX_FRAMEWORK_ACCESS$")


@unittest.skipUnless(neutral.CMAKE and neutral.CC, "cmake and a C compiler are needed")
class Configure(neutral.FileProviderConfigureTest):
    def test_it_configures(self):
        self.assertConfigures(settings())

    def test_it_needs_every_fact(self):
        for missing in NEEDED:
            with self.subTest(missing=missing):
                values = settings()
                del values[f"CONFIG_{missing}"]
                self.assertRefused(values, "The LittleFS flash disk File provider requires")

    def test_it_refuses_what_can_cover_the_slots_or_cannot_write(self):
        for name in REFUSED:
            with self.subTest(name=name):
                self.assertRefused(settings(**{f"CONFIG_{name}": "y"}),
                                   "The LittleFS flash disk File provider refuses")

    def test_it_cannot_be_combined(self):
        for other in OTHER_SELECTIONS:
            with self.subTest(other=other):
                self.assertRefused(settings(**{f"CONFIG_{other}": "y"}), "cannot be combined")


@unittest.skipUnless(neutral.CC, "no C compiler is installed")
class Guard(unittest.TestCase):
    """The preprocessor guards of file_native.c, without Zephyr."""

    def preprocess(self, *names):
        return neutral.FileProviderGuardTest.preprocess(self, *[f"CONFIG_{name}" for name in names])

    def test_it_passes(self):
        result = self.preprocess(*NEEDED, SYMBOL)
        self.assertEqual(0, result.returncode, result.stdout)

    def test_a_missing_fact_or_a_refused_one_is_an_error(self):
        for missing in NEEDED:
            with self.subTest(missing=missing):
                result = self.preprocess(*[name for name in NEEDED if name != missing], SYMBOL)
                self.assertIn("LittleFS flash disk File provider", result.stdout)
        for extra in REFUSED + OTHER_SELECTIONS:
            with self.subTest(extra=extra):
                result = self.preprocess(*NEEDED, SYMBOL, extra)
                self.assertNotEqual(0, result.returncode, result.stdout)

    def test_both_littlefs_selections_keep_the_first_error_of_a_handle(self):
        # One macro selects the LittleFS behaviour, so that no block names one selection only.
        source = (neutral.FILE_PORT / "file_native.c").read_text()
        after = source.split("#define CRUX_FILE_NATIVE_LITTLEFS 1", 1)
        self.assertEqual(2, len(after), "no CRUX_FILE_NATIVE_LITTLEFS")
        self.assertNotIn("CONFIG_CRUX_FILE_LITTLEFS_BLK_DEV", after[1])
        for name in ("handle_errors[CRUX_FILE_POOL_SIZE]", "volume.f_bfree < 2"):
            self.assertIn(name, after[1])


@unittest.skipUnless(neutral.CC, "no C compiler is installed")
class DevicetreeEntry(unittest.TestCase):
    """The checks of a zephyr,fstab,littlefs entry on the device (littlefs_flash_disk.h)."""

    def compile(self, prog=4096, page=4096, cache=4096, heap=0, file_cache=4096):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "entry.c"
            source.write_text(
                "#define BUILD_ASSERT(expr, msg) _Static_assert(expr, msg)\n"
                f"#define CONFIG_FS_LITTLEFS_FC_HEAP_SIZE {heap}\n"
                f"#define CONFIG_FS_LITTLEFS_CACHE_SIZE {file_cache}\n"
                '#include "littlefs_flash_disk.h"\n'
                f'CRUX_FILE_LITTLEFS_ENTRY_CHECK("/fstab/volume", {prog}, {page}, {cache})\n')
            return subprocess.run([neutral.CC, "-std=c11", "-fsyntax-only", "-Wall", "-Wextra", "-Werror",
                                   f"-I{neutral.FILE_PORT}", str(source)], capture_output=True, text=True,
                                  check=False)

    def test_a_program_size_of_one_page_passes(self):
        for sizes in ({}, {"prog": 8192, "page": 8192, "cache": 8192, "file_cache": 8192},
                      {"file_cache": 512, "heap": 65536}):
            with self.subTest(sizes=sizes):
                result = self.compile(**sizes)
                self.assertEqual(0, result.returncode, result.stderr)

    def test_a_smaller_program_size_is_an_error(self):
        result = self.compile(prog=512)
        self.assertNotEqual(0, result.returncode)
        self.assertIn("/fstab/volume: prog-size must be the erase-block-size", result.stderr)

    def test_a_cache_that_the_heap_of_the_open_files_does_not_hold_is_an_error(self):
        result = self.compile(file_cache=512)
        self.assertNotEqual(0, result.returncode)
        self.assertIn("/fstab/volume: cache-size is above CONFIG_FS_LITTLEFS_CACHE_SIZE", result.stderr)

    def test_the_provider_checks_every_enabled_entry(self):
        source = (neutral.FILE_PORT / "file_native.c").read_text()
        self.assertIn('#include "littlefs_flash_disk.h"', source)
        self.assertIn("DT_FOREACH_STATUS_OKAY(zephyr_fstab_littlefs,", source)


class ModuleWiring(unittest.TestCase):
    def test_the_module_builds_it_and_keeps_the_mmc_flush_guard_on_it(self):
        text = (REPO / "zephyr/CMakeLists.txt").read_text()
        for follows in (r"# The guard of the eMMC", r"cmake_language\(DEFER CALL crux_assert_portable_usage crux::file\)"):
            block = re.search(rf"if\((CONFIG_CRUX_FILE_SIMULATOR OR[^)]*)\)\n\s+{follows}", text)
            self.assertIsNotNone(block, follows)
            self.assertIn(CONFIG, block.group(1))


# The inherited cases belong to their own suites; run each once, there.
for _class, _parent in ((Configure, neutral.FileProviderConfigureTest),
                        (KconfigEvaluation, block_device.KconfigEvaluation)):
    for _name in [name for name in vars(_parent) if name.startswith("test_") and name not in vars(_class)]:
        setattr(_class, _name, None)


if __name__ == "__main__":
    unittest.main()
