#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The build refuses what the flash-API driver cannot make safe. Needs ZEPHYR_BASE and cmake.

Each case configures (and for the partition check, builds) tests/native/emmc_flash_disk for
native_sim with one change, and checks the refusal and its message. A case that is not refused
would let an image through that has no cache flush, or a slot that shares a page with another.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

APP = os.path.dirname(os.path.abspath(__file__))
DRIVER_CMAKE = os.path.abspath(os.path.join(APP, '../../../zephyr/drivers/flash/CMakeLists.txt'))
ZEPHYR_BASE = os.environ.get('ZEPHYR_BASE')


# What the build refuses together with CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE, and what it says.
REFUSED_WITH_REFUSE_ERASE = {
    'not a bootloader': ((), 'is for a bootloader image only'),
    'update agent': (('CONFIG_IS_BOOTLOADER', 'CONFIG_CRUX_UPDATE_AGENT'),
                     'the update agent must erase'),
    'read only': (('CONFIG_IS_BOOTLOADER', 'CONFIG_CRUX_FLASH_DISK_READ_ONLY'),
                  'excludes CONFIG_CRUX_FLASH_DISK_READ_ONLY'),
    'MCUboot without erase': (('CONFIG_IS_BOOTLOADER', 'CONFIG_MCUBOOT_STORAGE_WITHOUT_ERASE'),
                              'needs CONFIG_MCUBOOT_STORAGE_WITH_ERASE=y'),
}


@unittest.skipUnless(shutil.which('cmake'), 'needs cmake')
class DriverCMakeTest(unittest.TestCase):
    """The driver's own CMake file, run as a script with the settings given and no Zephyr."""

    def run_file(self, *settings):
        with tempfile.NamedTemporaryFile('w', suffix='.cmake') as script:
            script.write('function(zephyr_library_named)\nendfunction()\n'
                         'function(zephyr_library_sources)\nendfunction()\n'
                         'function(dt_comp_path)\nendfunction()\n'
                         f'include("{DRIVER_CMAKE}")\n')
            script.flush()
            result = subprocess.run(
                ['cmake', *(f'-D{setting}=y' for setting in settings), '-P', script.name],
                capture_output=True, text=True)
        return result.returncode, ' '.join((result.stdout + result.stderr).split())

    def test_refuse_erase_is_an_error_in_each_configuration_that_must_not_have_it(self):
        base = ('CONFIG_CRUX_MMC_CACHE_FLUSH', 'CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE')
        for name, (extra, message) in REFUSED_WITH_REFUSE_ERASE.items():
            with self.subTest(name):
                returncode, output = self.run_file(*base, *extra)
                self.assertNotEqual(returncode, 0)
                self.assertIn(message, output)
                returncode, output = self.run_file('CONFIG_CRUX_MMC_CACHE_FLUSH', *extra)
                self.assertEqual(returncode, 0, output)
        with_erase = 'CONFIG_MCUBOOT_STORAGE_WITH_ERASE'
        for extra in ((), (with_erase,), (with_erase, 'CONFIG_MCUBOOT_STORAGE_WITHOUT_ERASE')):
            with self.subTest(accepted=extra):
                returncode, output = self.run_file(*base, 'CONFIG_IS_BOOTLOADER', *extra)
                self.assertEqual(returncode, 0, output)


@unittest.skipUnless(ZEPHYR_BASE and shutil.which('cmake') and shutil.which('ninja'),
                     'needs ZEPHYR_BASE, cmake and ninja')
class BuildGuardTest(unittest.TestCase):
    def configure(self, *extra, overlay=None, build=False):
        out = tempfile.mkdtemp(prefix='flash-disk-guard-')
        self.addCleanup(shutil.rmtree, out, ignore_errors=True)
        env = dict(os.environ, ZEPHYR_TOOLCHAIN_VARIANT=os.environ.get('ZEPHYR_TOOLCHAIN_VARIANT',
                                                                       'host'))
        command = ['cmake', '-GNinja', '-B', out, '-S', APP, '-DBOARD=native_sim/native/64',
                   f'-DPython3_EXECUTABLE={sys.executable}']
        if overlay:
            command.append(f'-DEXTRA_DTC_OVERLAY_FILE={overlay}')
        result = subprocess.run(command + list(extra), capture_output=True, text=True, env=env)
        if build and result.returncode == 0:
            target = [build] if isinstance(build, str) else []
            result = subprocess.run(['ninja', '-C', out] + target, capture_output=True, text=True,
                                    env=env)
        # CMake wraps its messages, so compare the words and not the line breaks.
        return result.returncode, ' '.join((result.stdout + result.stderr).split())

    def test_the_defaults_configure(self):
        returncode, output = self.configure()
        self.assertEqual(returncode, 0, output[-1500:])

    def test_a_writing_driver_on_an_mmc_disk_needs_the_cache_flush_correction(self):
        returncode, output = self.configure('-DCONFIG_CRUX_MMC_CACHE_FLUSH=n')
        self.assertNotEqual(returncode, 0)
        self.assertIn('requires CONFIG_CRUX_MMC_CACHE_FLUSH=y', output)

    def test_a_read_only_driver_does_not_need_it(self):
        returncode, output = self.configure('-DCONFIG_CRUX_MMC_CACHE_FLUSH=n',
                                            '-DCONFIG_CRUX_FLASH_DISK_READ_ONLY=y')
        self.assertEqual(returncode, 0, output[-1500:])

    REFUSE_ERASE = ('-DCONFIG_IS_BOOTLOADER=y', '-DCONFIG_CRUX_FLASH_DISK_REFUSE_ERASE=y')

    def test_a_driver_that_refuses_erase_is_for_a_bootloader_without_the_update_agent(self):
        # A build that only warned would go on without the option, so the refusal is an error.
        for name, (extra, message) in REFUSED_WITH_REFUSE_ERASE.items():
            if name == 'update agent':
                continue  # the agent's own checks stop this configuration first; see below
            with self.subTest(name):
                settings = [f'-D{setting}=y' for setting in extra]
                returncode, output = self.configure('-DCONFIG_CRUX_FLASH_DISK_REFUSE_ERASE=y',
                                                    *settings)
                self.assertNotEqual(returncode, 0)
                self.assertIn(message, output)

    def test_a_driver_that_refuses_erase_needs_the_cache_flush_correction(self):
        returncode, output = self.configure(*self.REFUSE_ERASE, '-DCONFIG_CRUX_MMC_CACHE_FLUSH=n')
        self.assertNotEqual(returncode, 0)
        self.assertIn('requires CONFIG_CRUX_MMC_CACHE_FLUSH=y', output)

    def test_revert_and_a_refused_erase_needs_asserts_off(self):
        for mode in ('DIRECT_XIP', 'RAM_LOAD'):
            with self.subTest(mode):
                revert = self.REFUSE_ERASE + (f'-DCONFIG_BOOT_{mode}_REVERT=y',)
                returncode, output = self.configure(*revert, build='crux_flash_disk')
                self.assertNotEqual(returncode, 0)
                self.assertIn('CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE needs NDEBUG', output)
        returncode, output = self.configure(*revert, '-DEXTRA_CFLAGS=-DNDEBUG',
                                            build='crux_flash_disk')
        self.assertEqual(returncode, 0, output[-1500:])

    def overlay(self, text):
        with tempfile.NamedTemporaryFile('w', suffix='.overlay', delete=False) as handle:
            handle.write(text)
        self.addCleanup(os.remove, handle.name)
        return handle.name

    def test_a_partition_off_a_page_is_refused_whichever_end_is_off(self):
        for name, reg in (('start and size', '0x8200 0x7e00'), ('start only', '0x8200 0x8000'),
                          ('size only', '0x8000 0x7e00')):
            with self.subTest(name):
                returncode, output = self.configure(
                    overlay=self.overlay(f'&emmc_slot1 {{ reg = <{reg}>; }};\n'), build=True)
                self.assertNotEqual(returncode, 0)
                self.assertIn('is not on pages of erase-block-size', output)

    def test_partitions_that_overlap_are_refused(self):
        # The second slot over the last page of the first one, and a volume over both slots.
        volume = ('&{/flash_disk/partitions} { volume: partition@1000 {\n'
                  'label = "volume"; reg = <0x1000 0xa000>; }; };\n')
        for name, text, pairs in (
                ('slot over slot', '&emmc_slot1 { reg = <0x7000 0x8000>; };\n',
                 ('partition@0 and /flash_disk/partitions/partition@8000 overlap',)),
                ('volume over slots', volume,
                 ('partition@0 and /flash_disk/partitions/partition@1000 overlap',
                  'partition@1000 and /flash_disk/partitions/partition@8000 overlap'))):
            with self.subTest(name):
                returncode, output = self.configure(overlay=self.overlay(text), build=True)
                self.assertNotEqual(returncode, 0)
                for pair in pairs:
                    self.assertIn(pair, output)

    def test_a_second_device_on_the_same_disk_is_refused(self):
        returncode, output = self.configure(overlay=self.overlay(
            '/ { second_disk { compatible = "crux,flash-disk"; disk-name = "MMC"; status = "okay";\n'
            'write-block-size = <512>; erase-block-size = <4096>; }; };\n'))
        self.assertNotEqual(returncode, 0)
        self.assertIn('are on the same disk, MMC', output)

    def test_subpartitions_are_refused(self):
        returncode, output = self.configure(overlay=self.overlay(
            '&emmc_slot1 { compatible = "fixed-subpartitions"; #address-cells = <1>; #size-cells = <1>;\n'
            'ranges = <0x0 0x8000 0x8000>; partition@0 { label = "inner"; reg = <0x0 0x4000>; }; };\n'),
            build=True)
        self.assertNotEqual(returncode, 0)
        self.assertIn('partition@8000 has subpartitions', output)

    def test_a_fat_volume_on_the_disk_of_the_partitions_is_refused(self):
        def fat(mount_point):
            return self.overlay('/ { fstab { compatible = "zephyr,fstab"; data: data {\n'
                                'compatible = "zephyr,fstab,fatfs"; mount-point = '
                                f'"{mount_point}"; }}; }}; }};\n')
        settings = ('-DCONFIG_FILE_SYSTEM=y', '-DCONFIG_FAT_FILESYSTEM_ELM=y')
        # FatFs takes /data to its volume 0, which is this disk, and /MMC:/sub to the disk of the name.
        for mount_point in ('/MMC:', '/MMC:/sub', '/data'):
            with self.subTest(mount_point):
                returncode, output = self.configure(*settings, overlay=fat(mount_point))
                self.assertNotEqual(returncode, 0)
                self.assertIn('The FAT volume /fstab/data', output)
        returncode, output = self.configure(*settings, overlay=fat('/SD:'))
        self.assertEqual(returncode, 0, output[-1500:])

    def test_a_write_block_other_than_one_sector_is_refused(self):
        returncode, output = self.configure(
            overlay=self.overlay('&mmcflash { write-block-size = <8>; };\n'))
        self.assertNotEqual(returncode, 0)
        self.assertIn('write-block-size', output)

    def test_an_erase_block_that_is_not_whole_sectors_or_is_zero_is_refused(self):
        for value in (100, 0):
            with self.subTest(value):
                returncode, output = self.configure(
                    overlay=self.overlay(f'&mmcflash {{ erase-block-size = <{value}>; }};\n'),
                    build=True)
                self.assertNotEqual(returncode, 0)
                self.assertTrue('erase-block-size' in output, output[-800:])


if __name__ == '__main__':
    unittest.main()
