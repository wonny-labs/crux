#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the eMMC first-stage image tool and the eMMC boot composition files.

docs/boot-emmc-boot-path.md is the design. zephyr/boot/make_emmc_boot_image.py turns the binary
of a non-XIP MCUboot, whose Zephyr boot header has its IVT at 0x400, into the device image that the
boot ROM reads from an eMMC. Every image here is built in memory in the layout that the pinned
Zephyr writes (soc/nxp/imxrt/imxrt10xx/soc.c, soc/nxp/imxrt/boot_header.ld): it is not an image
from a build, and nothing here shows what a boot ROM accepts. The output is checked with
tests/target/check_hab_structure.py, which shares this file's reading of the HAB structures.

The composition file rules read the four files of the eMMC composition with the standard library,
because host.yml runs this directory without west. The cross-build is
scripts/test-boot-composition-emmc.sh.
"""
import contextlib
import importlib.util
import io
from pathlib import Path
import re
import struct
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
TOOL = REPO / "zephyr/boot/make_emmc_boot_image.py"
CHECKER = REPO / "tests/target/check_hab_structure.py"
FILES = REPO / "zephyr/boot/boards/mimxrt1060_evk_mimxrt1062_qspi_B/emmc"
PAGE = REPO / "docs/boot-emmc-boot-path.md"
SCRIPT = REPO / "scripts/test-boot-composition-emmc.sh"

BASE = 0x20210000
IVT_OFFSET = 0x400
ROM_START_OFFSET = 0x2000
SECTOR = 512


def load_module(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def zephyr_image(base=BASE, ivt_offset=IVT_OFFSET, program=12345, ram_size=0x3940, dcd_length=256,
                 dcd_offset=None, self_ptr=None, csf=0, entry=None):
    """A binary in the layout of a non-XIP Zephyr build with the i.MX RT boot header.

    Bytes 0 to 0x1ff hold a FlexSPI configuration block, the IVT is at ivt_offset, the boot data
    and the DCD follow it, and the vector table is at ROM_START_OFFSET. The boot data length is
    ram_size, standing in for Zephyr's _image_ram_size, which does not cover the code.
    """
    size = ROM_START_OFFSET + program
    data = bytearray(size)
    data[0:4] = b"FCFB"
    data[4:SECTOR] = bytes((i * 7) & 0xFF for i in range(4, SECTOR))
    boot_data = ivt_offset + 0x20
    dcd = boot_data + 0x10 if dcd_offset is None else dcd_offset
    struct.pack_into(">BHB", data, ivt_offset, 0xD1, 0x20, 0x41)
    struct.pack_into("<IIIIIII", data, ivt_offset + 4,
                     base + ROM_START_OFFSET if entry is None else entry, 0, base + dcd, base + boot_data,
                     base + ivt_offset if self_ptr is None else self_ptr, csf, 0)
    struct.pack_into("<IIII", data, boot_data, base, ram_size, 0, 0xFFFFFFFF)
    struct.pack_into(">BHB", data, dcd, 0xD2, dcd_length, 0x41)
    data[ROM_START_OFFSET:ROM_START_OFFSET + 8] = struct.pack("<II", base + 0x8000, base + ROM_START_OFFSET + 0x101)
    return bytes(data)


def zephyr_config(**overrides):
    values = {
        "CONFIG_NXP_IMXRT_BOOT_HEADER": "y",
        "CONFIG_DEVICE_CONFIGURATION_DATA": "y",
        "CONFIG_IMAGE_VECTOR_TABLE_OFFSET": "0x400",
        "CONFIG_ROM_START_OFFSET": "0x2000",
        "CONFIG_SRAM_BASE_ADDRESS": "0x20210000",
        "CONFIG_SRAM_SIZE": "447",
    }
    values.update(overrides)
    lines = ["# CONFIG_XIP is not set"]
    lines += [f"{key}={value}" for key, value in values.items() if value is not None]
    return "\n".join(lines) + "\n"


def app_config(**overrides):
    values = {
        "CONFIG_SRAM_BASE_ADDRESS": "0x80000000",
        "CONFIG_SRAM_SIZE": "32768",
        "CONFIG_MCUBOOT_BOOTUTIL_LIB": "y",
        "CONFIG_MCUBOOT_BOOT_MAX_ALIGN": "512",
    }
    values.update(overrides)
    return "\n".join(f"{key}={value}" for key, value in values.items() if value is not None) + "\n"


def mcuboot_layout_config(**overrides):
    values = {
        "CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START": "0x80000000",
        "CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE": "33554432",
        "CONFIG_MCUBOOT_BOOT_MAX_ALIGN": "512",
    }
    values.update(overrides)
    extra = "\n".join(f"{key}={value}" for key, value in values.items() if value is not None)
    return zephyr_config() + extra + "\n"


class ToolCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tool = load_module(TOOL, "make_emmc_boot_image")
        cls.checker = load_module(CHECKER, "check_hab_structure_for_emmc")

    def make(self, data, config=None, **kwargs):
        parsed = self.tool.parse_config(config) if config is not None else None
        return self.tool.make_image(data, config=parsed, **kwargs)

    def refused(self, data, config=None, **kwargs):
        with self.assertRaises(self.tool.ImageError) as caught:
            self.make(data, config, **kwargs)
        return str(caught.exception)


class MakeImageTest(ToolCase):
    def test_the_output_passes_the_structure_checker_for_emmc(self):
        image = self.make(zephyr_image(), zephyr_config())
        report = self.checker.check_hab_structure(image, "emmc", "absent", dcd="present")
        self.assertTrue(report["ok"], self.checker.format_report(report))

    def test_the_boot_data_length_covers_the_whole_padded_image(self):
        image = self.make(zephyr_image())
        self.assertEqual(0, len(image) % SECTOR)
        self.assertGreaterEqual(len(image), len(zephyr_image()))
        start, length, plugin = struct.unpack_from("<III", image, IVT_OFFSET + 0x20)
        self.assertEqual((BASE, len(image), 0), (start, length, plugin))

    def test_the_bytes_before_the_ivt_are_cleared(self):
        image = self.make(zephyr_image())
        self.assertEqual(bytes(IVT_OFFSET), image[:IVT_OFFSET])

    def test_everything_from_the_ivt_on_is_kept(self):
        source = zephyr_image()
        image = self.make(source)
        boot_data_length = slice(IVT_OFFSET + 0x24, IVT_OFFSET + 0x28)
        unchanged = bytearray(source)
        unchanged[boot_data_length] = image[boot_data_length]
        self.assertEqual(bytes(unchanged[IVT_OFFSET:]), image[IVT_OFFSET:len(source)])
        self.assertEqual(bytes(len(image) - len(source)), image[len(source):])

    def test_running_the_tool_twice_gives_the_same_image(self):
        once = self.make(zephyr_image())
        self.assertEqual(once, self.make(once))

    def test_an_image_already_on_a_sector_boundary_is_not_padded(self):
        source = zephyr_image(program=SECTOR * 10)
        self.assertEqual(len(source), len(self.make(source)))

    def test_a_nor_image_with_its_ivt_at_0x1000_is_refused(self):
        message = self.refused(zephyr_image(ivt_offset=0x1000))
        self.assertIn("0x400", message)

    def test_a_self_pointer_that_disagrees_with_the_boot_data_start_is_refused(self):
        self.assertIn("self", self.refused(zephyr_image(self_ptr=BASE + 0x1400)))

    def test_a_dcd_that_ends_beyond_the_first_4_kb_is_refused(self):
        self.assertIn("4 KB", self.refused(zephyr_image(dcd_offset=0xF00, dcd_length=0x200)))

    def test_a_dcd_over_the_documented_maximum_is_refused(self):
        self.assertIn("1768", self.refused(zephyr_image(dcd_length=1772)))

    def test_an_image_that_already_carries_a_csf_is_refused(self):
        self.assertIn("CSF", self.refused(zephyr_image(csf=BASE + 0x3000)))

    def test_an_entry_outside_the_image_is_refused(self):
        self.assertIn("entry", self.refused(zephyr_image(entry=BASE + 0x100000)))

    def test_an_image_over_the_boot_partition_size_is_refused(self):
        source = zephyr_image()
        self.assertIn("--max-size", self.refused(source, max_size=len(source) - 1))
        self.make(source, max_size=len(self.make(source)))

    def test_an_image_over_the_rom_maximum_of_32_mib_is_refused(self):
        source = zephyr_image(program=32 * 1024 * 1024)
        self.assertIn("32 MiB", self.refused(source))


SECONDARY_TABLE = 0x200
SECONDARY_TAG = 0x00112233


class SecondaryImageTableTest(ToolCase):
    """The secondary image table of the reference manual (section 9.6.7.4, Table 9-34): five words at
    0x200, chipNum, driveType, tag 0x00112233, firstSectorNumber and sectorCount, the first two and the
    last reserved."""

    def test_the_table_holds_the_tag_and_the_first_sector_with_the_reserved_words_zero(self):
        image = self.make(zephyr_image(), secondary_sector=0x100)
        self.assertEqual((0, 0, SECONDARY_TAG, 0x100, 0), struct.unpack_from("<5I", image, SECONDARY_TABLE))

    def test_every_other_byte_before_the_ivt_stays_zero(self):
        image = self.make(zephyr_image(), secondary_sector=0x100)
        self.assertEqual(bytes(SECONDARY_TABLE), image[:SECONDARY_TABLE])
        self.assertEqual(bytes(IVT_OFFSET - SECONDARY_TABLE - 20), image[SECONDARY_TABLE + 20:IVT_OFFSET])

    def test_the_table_changes_nothing_from_the_ivt_on(self):
        source = zephyr_image()
        self.assertEqual(self.make(source)[IVT_OFFSET:], self.make(source, secondary_sector=0x100)[IVT_OFFSET:])

    def test_without_the_option_the_output_is_unchanged(self):
        source = zephyr_image()
        image = self.make(source, secondary_sector=None)
        self.assertEqual(self.make(source), image)
        self.assertEqual(bytes(IVT_OFFSET), image[:IVT_OFFSET])

    def test_a_first_sector_inside_the_image_itself_is_refused(self):
        source = zephyr_image()
        sectors = len(self.make(source)) // SECTOR
        self.assertIn("first sector", self.refused(source, secondary_sector=sectors - 1))
        self.make(source, secondary_sector=sectors)

    def test_a_first_sector_beyond_a_32_bit_word_is_refused(self):
        self.assertIn("first sector", self.refused(zephyr_image(), secondary_sector=1 << 32))

    def test_the_output_with_a_table_passes_the_structure_checker(self):
        image = self.make(zephyr_image(), zephyr_config(), secondary_sector=0x100)
        report = self.checker.check_hab_structure(image, "emmc", "absent", dcd="present")
        self.assertTrue(report["ok"], self.checker.format_report(report))

    def test_running_the_tool_again_on_its_output_keeps_the_table(self):
        once = self.make(zephyr_image(), secondary_sector=0x100)
        self.assertEqual(once, self.make(once, secondary_sector=0x100))


class ConfigCrossCheckTest(ToolCase):
    def test_an_xip_build_is_refused(self):
        config = zephyr_config().replace("# CONFIG_XIP is not set", "CONFIG_XIP=y")
        self.assertIn("CONFIG_XIP", self.refused(zephyr_image(), config))

    def test_another_ivt_offset_in_the_configuration_is_refused(self):
        config = zephyr_config(CONFIG_IMAGE_VECTOR_TABLE_OFFSET="0x1000")
        self.assertIn("CONFIG_IMAGE_VECTOR_TABLE_OFFSET", self.refused(zephyr_image(), config))

    def test_a_build_without_the_boot_header_is_refused(self):
        config = zephyr_config(CONFIG_NXP_IMXRT_BOOT_HEADER=None)
        self.assertIn("CONFIG_NXP_IMXRT_BOOT_HEADER", self.refused(zephyr_image(), config))

    def test_a_build_without_a_dcd_is_refused(self):
        config = zephyr_config(CONFIG_DEVICE_CONFIGURATION_DATA=None)
        self.assertIn("CONFIG_DEVICE_CONFIGURATION_DATA", self.refused(zephyr_image(), config))

    def test_a_ram_base_that_differs_from_the_boot_data_start_is_refused(self):
        config = zephyr_config(CONFIG_SRAM_BASE_ADDRESS="0x20200000")
        self.assertIn("CONFIG_SRAM_BASE_ADDRESS", self.refused(zephyr_image(), config))

    def test_an_image_larger_than_the_ram_region_is_refused(self):
        config = zephyr_config(CONFIG_SRAM_SIZE="8")
        self.assertIn("CONFIG_SRAM_SIZE", self.refused(zephyr_image(), config))


class LayoutTest(ToolCase):
    def layout(self, mcuboot=None, app=None, image_size=None):
        return self.tool.check_layout(self.tool.parse_config(mcuboot or mcuboot_layout_config()),
                                      self.tool.parse_config(app or app_config()), image_size)

    def test_the_reference_layout_has_no_problem(self):
        self.assertEqual([], self.layout(image_size=0x10000))

    def test_an_executable_window_over_the_bootloader_ram_is_a_problem(self):
        mcuboot = mcuboot_layout_config(CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START="0x20200000",
                                        CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE="131072")
        problems = self.layout(mcuboot, app_config(CONFIG_SRAM_BASE_ADDRESS="0x20200000", CONFIG_SRAM_SIZE="128"))
        self.assertTrue(any("overlap" in problem for problem in problems), problems)

    def test_an_application_outside_the_executable_window_is_a_problem(self):
        problems = self.layout(app=app_config(CONFIG_SRAM_BASE_ADDRESS="0x20000000", CONFIG_SRAM_SIZE="128"))
        self.assertTrue(any("window" in problem for problem in problems), problems)

    def test_an_image_larger_than_the_bootloader_ram_is_a_problem(self):
        problems = self.layout(image_size=448 * 1024)
        self.assertTrue(any("image" in problem for problem in problems), problems)

    def test_a_missing_value_is_a_problem_and_not_a_crash(self):
        problems = self.layout(app="CONFIG_SRAM_SIZE=1\n")
        self.assertTrue(any("CONFIG_SRAM_BASE_ADDRESS" in problem for problem in problems), problems)

    # Both images compile bootutil with BOOT_MAX_ALIGN from their own CONFIG_MCUBOOT_BOOT_MAX_ALIGN,
    # and every trailer offset and the magic depend on it (boot/bootutil/src/bootutil_misc.h and
    # bootutil_public.c at the pinned MCUboot).
    def test_an_application_trailer_alignment_other_than_the_bootloaders_is_a_problem(self):
        # The default of the application follows its zephyr,flash, the board's NOR.
        problems = self.layout(app=app_config(CONFIG_MCUBOOT_BOOT_MAX_ALIGN="1"))
        self.assertTrue(any("CONFIG_MCUBOOT_BOOT_MAX_ALIGN" in problem for problem in problems), problems)

    def test_the_same_trailer_alignment_is_no_problem(self):
        self.assertEqual([], self.layout(mcuboot_layout_config(CONFIG_MCUBOOT_BOOT_MAX_ALIGN="32"),
                                         app_config(CONFIG_MCUBOOT_BOOT_MAX_ALIGN="32")))

    def test_alignments_of_8_and_less_give_the_same_trailer(self):
        # mcuboot_config.h defines MCUBOOT_BOOT_MAX_ALIGN only above 8; bootutil_public.h then uses 8.
        self.assertEqual([], self.layout(mcuboot_layout_config(CONFIG_MCUBOOT_BOOT_MAX_ALIGN="8"),
                                         app_config(CONFIG_MCUBOOT_BOOT_MAX_ALIGN="1")))
        self.assertEqual([], self.layout(mcuboot_layout_config(CONFIG_MCUBOOT_BOOT_MAX_ALIGN=None),
                                         app_config(CONFIG_MCUBOOT_BOOT_MAX_ALIGN="4")))

    def test_a_bootloader_without_the_option_is_compared_as_8(self):
        problems = self.layout(mcuboot_layout_config(CONFIG_MCUBOOT_BOOT_MAX_ALIGN=None))
        self.assertTrue(any("CONFIG_MCUBOOT_BOOT_MAX_ALIGN" in problem for problem in problems), problems)

    def test_an_application_without_bootutil_writes_no_trailer_and_has_no_alignment_problem(self):
        app = app_config(CONFIG_MCUBOOT_BOOTUTIL_LIB=None, CONFIG_MCUBOOT_BOOT_MAX_ALIGN=None)
        self.assertEqual([], self.layout(app=app))

    def test_an_alignment_that_is_not_a_number_is_a_problem_and_not_a_crash(self):
        problems = self.layout(app=app_config(CONFIG_MCUBOOT_BOOT_MAX_ALIGN="x"))
        self.assertTrue(any("CONFIG_MCUBOOT_BOOT_MAX_ALIGN" in problem for problem in problems), problems)


# The slot trailer of the pinned MCUboot (d7a6b3d9, the same as at 725d63c9): the magic is the
# last 16 bytes of the slot (boot/bootutil/src/bootutil_misc.h, boot_magic_off). Above an alignment of 8 it is the alignment
# as a little-endian uint16 and these 14 bytes (boot/bootutil/src/bootutil_public.c 70-78).
MAGIC_TAIL = bytes.fromhex("2de15d29410b8d77679c110f1f8a")
LEGACY_MAGIC = bytes.fromhex("77c295f360d2ef7f3552500f2cb67980")
IMAGE_MAGIC = 0x96F3B83D
IMAGE_F_RAM_LOAD = 0x20
SLOT = 0x300000  # the slot size of the eMMC composition overlays
ERASED = 0xFF  # ERASE_VALUE of zephyr/drivers/flash/flash_disk.c


def signed_image(img_size=5000, header_size=0x400, flags=IMAGE_F_RAM_LOAD, protected=0, tlvs=0x50):
    """An image in the MCUboot layout: header, payload, optional protected TLVs, then the TLVs.

    The header is struct image_header of boot/bootutil/include/bootutil/image.h. Nothing is
    signed: the trailer step reads only the sizes, so the TLV contents do not matter here.
    """
    header = struct.pack("<IIHHIIBBHII", IMAGE_MAGIC, 0x80000000, header_size, protected, img_size, flags,
                         1, 2, 3, 4, 0)
    data = bytearray(header + bytes(header_size - len(header)))
    data += bytes((i * 13) & 0xFF for i in range(img_size))
    if protected:
        data += struct.pack("<HH", 0x6908, protected) + bytes(range(protected - 4))
    data += struct.pack("<HH", 0x6907, tlvs) + bytes((i * 5) & 0xFF for i in range(tlvs - 4))
    return bytes(data)


class ConfirmTrailerTest(ToolCase):
    def confirm(self, data, **kwargs):
        kwargs.setdefault("slot_size", SLOT)
        return self.tool.confirm_image(data, **kwargs)

    def refused(self, data, **kwargs):
        with self.assertRaises(self.tool.ImageError) as caught:
            self.confirm(data, **kwargs)
        return str(caught.exception)

    def test_the_output_fills_the_slot_and_keeps_the_signed_image(self):
        source = signed_image()
        image = self.confirm(source)
        self.assertEqual(SLOT, len(image))
        self.assertEqual(source, image[:len(source)])

    def test_the_magic_ends_the_slot_with_the_512_byte_alignment(self):
        image = self.confirm(signed_image())
        self.assertEqual(struct.pack("<H", 512) + MAGIC_TAIL, image[-16:])

    def test_image_ok_is_set_at_the_offset_that_mcuboot_reads(self):
        # boot_image_ok_off = ALIGN_DOWN(slot - 16 - 512, 512) = slot - 1024
        image = self.confirm(signed_image())
        self.assertEqual(1, image[SLOT - 1024])

    def test_every_other_byte_after_the_image_reads_erased(self):
        source = signed_image()
        image = bytearray(self.confirm(source))
        image[SLOT - 1024] = ERASED
        self.assertEqual(bytes([ERASED]) * (SLOT - 16 - len(source)), bytes(image[len(source):SLOT - 16]))

    def test_copy_done_and_swap_info_stay_erased_for_mcuboot_to_write(self):
        image = self.confirm(signed_image())
        self.assertEqual(ERASED, image[SLOT - 1536])  # copy_done
        self.assertEqual(ERASED, image[SLOT - 2048])  # swap_info

    def test_a_32_byte_alignment_gives_the_layout_that_imgtool_writes(self):
        # imgtool's pad_to puts image_ok at -(align_up(16, max_align) + max_align).
        image = self.confirm(signed_image(), max_align=32)
        self.assertEqual(struct.pack("<H", 32) + MAGIC_TAIL, image[-16:])
        self.assertEqual(1, image[SLOT - 64])

    def test_an_8_byte_alignment_uses_the_original_magic(self):
        image = self.confirm(signed_image(), max_align=8)
        self.assertEqual(LEGACY_MAGIC, image[-16:])
        self.assertEqual(1, image[SLOT - 24])

    def test_another_erased_value_fills_the_padding(self):
        image = self.confirm(signed_image(), erased_value=0x00)
        self.assertEqual(0, image[SLOT - 1536])
        self.assertEqual(1, image[SLOT - 1024])

    def test_the_protected_tlvs_count_towards_the_image_end(self):
        source = signed_image(protected=0x30)
        self.assertEqual(source, self.confirm(source)[:len(source)])

    def test_an_image_that_reaches_the_swap_information_is_refused(self):
        # MCUboot's largest RAM-load image ends at boot_swap_info_off = slot - 4 * 512.
        fits = signed_image(img_size=SLOT - 2048 - 0x400 - 0x50)
        self.confirm(fits)
        self.assertIn("trailer", self.refused(signed_image(img_size=SLOT - 2048 - 0x400 - 0x50 + 1)))

    def test_a_file_that_is_not_an_mcuboot_image_is_refused(self):
        self.assertIn("magic", self.refused(bytes(0x1000)))

    def test_an_image_signed_without_the_ram_load_flag_is_refused(self):
        self.assertIn("RAM", self.refused(signed_image(flags=0)))

    def test_bytes_after_the_tlvs_are_refused(self):
        self.assertIn("after", self.refused(signed_image() + bytes([ERASED]) * 512))

    def test_a_truncated_image_is_refused(self):
        self.assertIn("TLV", self.refused(signed_image()[:-1]))

    def test_a_protected_tlv_size_that_disagrees_with_the_header_is_refused(self):
        data = bytearray(signed_image(protected=0x30))
        struct.pack_into("<H", data, 14, 0x20)
        self.assertIn("protected", self.refused(bytes(data)))

    def test_an_alignment_that_is_not_a_power_of_two_from_8_is_refused(self):
        for align in (4, 24, 65536):
            self.assertIn("alignment", self.refused(signed_image(), max_align=align))

    def test_a_slot_size_that_is_not_a_multiple_of_the_alignment_is_refused(self):
        self.assertIn("slot", self.refused(signed_image(), slot_size=SLOT + 256))


# MCUboot's own list of its published signing keys at the pin (boot/zephyr/CMakeLists.txt 346-354),
# for which its build prints "this file is for debug use only and is not secure".
MCUBOOT_DEFAULT_SIGNATURE_FILES = ("root-ec-p256-pkcs8.pem", "root-ec-p384.pem", "root-ec-p384-pkcs8.pem",
                                   "root-ed25519.pem", "root-rsa-2048.pem", "root-rsa-3072.pem",
                                   "root-ec-p256.pem")
BENCH_PEM = "-----BEGIN PUBLIC KEY-----\nQmVuY2gga2V5IHN0YW5kLWlu\n-----END PUBLIC KEY-----\n"


class TestKeyGuardTest(ToolCase):
    def problems(self, **values):
        return self.tool.test_key_problems(self.tool.parse_config(zephyr_config(**values)))

    def bench_key(self, tmp, text=BENCH_PEM, name="bench.pem"):
        path = Path(tmp, name)
        path.write_text(text)
        return str(path)

    def test_the_sysbuild_default_key_is_a_problem(self):
        problems = self.problems(CONFIG_BOOT_SIGNATURE_KEY_FILE='"/ws/bootloader/mcuboot/root-ec-p256.pem"')
        self.assertTrue(any("root-ec-p256.pem" in problem for problem in problems), problems)

    def test_every_key_in_mcuboots_default_list_is_a_problem(self):
        for name in MCUBOOT_DEFAULT_SIGNATURE_FILES:
            self.assertNotEqual([], self.problems(CONFIG_BOOT_SIGNATURE_KEY_FILE=f'"{name}"'), name)

    def test_a_test_key_later_in_a_key_list_is_a_problem(self):
        with tempfile.TemporaryDirectory() as tmp:
            keys = f"{self.bench_key(tmp)},/ws/bootloader/mcuboot/root-ed25519.pem"
            self.assertNotEqual([], self.problems(CONFIG_BOOT_SIGNATURE_KEY_FILE=f'"{keys}"'))

    def test_a_published_test_encryption_key_is_a_problem(self):
        problems = self.problems(CONFIG_BOOT_ENCRYPTION_KEY_FILE='"/ws/bootloader/mcuboot/enc-ec256-priv.pem"')
        self.assertTrue(any("enc-ec256-priv.pem" in problem for problem in problems), problems)

    def test_a_renamed_copy_of_a_test_key_is_a_problem(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = self.bench_key(tmp)
            digest = self.tool.pem_digests(BENCH_PEM)[0]
            saved = self.tool.TEST_KEY_DIGESTS
            self.tool.TEST_KEY_DIGESTS = saved | {digest: "root-ec-p256.pem"}
            try:
                problems = self.problems(CONFIG_BOOT_SIGNATURE_KEY_FILE=f'"{path}"')
            finally:
                self.tool.TEST_KEY_DIGESTS = saved
            self.assertTrue(any("root-ec-p256.pem" in problem for problem in problems), problems)

    def test_a_bench_key_is_no_problem(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual([], self.problems(CONFIG_BOOT_SIGNATURE_KEY_FILE=f'"{self.bench_key(tmp)}"'))

    def test_a_key_file_that_cannot_be_read_is_a_problem(self):
        problems = self.problems(CONFIG_BOOT_SIGNATURE_KEY_FILE='"/nonexistent/bench.pem"')
        self.assertTrue(any("read" in problem for problem in problems), problems)

    def test_a_relative_key_path_that_is_not_a_test_key_is_a_problem(self):
        problems = self.problems(CONFIG_BOOT_SIGNATURE_KEY_FILE='"keys/bench.pem"')
        self.assertTrue(any("absolute" in problem for problem in problems), problems)

    def test_a_configuration_without_a_key_file_is_no_problem(self):
        self.assertEqual([], self.problems())

    def test_the_digest_table_holds_a_digest_per_published_key_file(self):
        names = set(self.tool.TEST_KEY_DIGESTS.values())
        for name in MCUBOOT_DEFAULT_SIGNATURE_FILES + ("enc-ec256-priv.pem", "enc-rsa2048-priv.pem"):
            self.assertIn(name, names)
        for digest in self.tool.TEST_KEY_DIGESTS:
            self.assertRegex(digest, r"^[0-9a-f]{64}$")


class CommandLineTest(ToolCase):
    def run_main(self, argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = self.tool.main(argv)
        return code, out.getvalue() + err.getvalue()

    def make_files(self, tmp, key='"/ws/bootloader/mcuboot/root-ec-p256.pem"'):
        source, config, output = Path(tmp, "zephyr.bin"), Path(tmp, ".config"), Path(tmp, "out.bin")
        source.write_bytes(zephyr_image())
        config.write_text(zephyr_config(CONFIG_BOOT_SIGNATURE_KEY_FILE=key))
        return source, config, output

    def test_make_writes_an_image_that_the_checker_accepts(self):
        with tempfile.TemporaryDirectory() as tmp:
            bench = Path(tmp, "bench.pem")
            bench.write_text(BENCH_PEM)
            source, config, output = self.make_files(tmp, key=f'"{bench}"')
            code, text = self.run_main(["make", str(source), "--config", str(config), "-o", str(output)])
            self.assertEqual(0, code, text)
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(0, self.checker.main(["check", str(output), "--medium", "emmc", "--csf", "absent",
                                                       "--dcd", "present"]))

    def test_make_refuses_a_bootloader_that_trusts_a_published_test_key(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, config, output = self.make_files(tmp)
            code, text = self.run_main(["make", str(source), "--config", str(config), "-o", str(output)])
            self.assertEqual(1, code, text)
            self.assertIn("--allow-test-key", text)
            self.assertFalse(output.exists())

    def test_make_with_allow_test_key_writes_the_image_and_says_it_is_for_ci(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, config, output = self.make_files(tmp)
            code, text = self.run_main(["make", str(source), "--config", str(config), "-o", str(output),
                                        "--allow-test-key"])
            self.assertEqual(0, code, text)
            self.assertIn("CI only", text)
            self.assertTrue(output.exists())

    def test_make_without_a_configuration_is_refused_because_the_key_cannot_be_checked(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, _, output = self.make_files(tmp)
            code, text = self.run_main(["make", str(source), "-o", str(output)])
            self.assertEqual(1, code, text)
            self.assertIn("--config", text)
            self.assertFalse(output.exists())

    def test_make_exits_1_and_writes_nothing_on_a_refused_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, output = Path(tmp, "zephyr.bin"), Path(tmp, "out.bin")
            source.write_bytes(zephyr_image(ivt_offset=0x1000))
            code, text = self.run_main(["make", str(source), "-o", str(output), "--allow-test-key"])
            self.assertEqual(1, code, text)
            self.assertFalse(output.exists())

    def test_confirm_writes_the_slot_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, output = Path(tmp, "zephyr.signed.bin"), Path(tmp, "zephyr.signed.confirmed.bin")
            source.write_bytes(signed_image())
            code, text = self.run_main(["confirm", str(source), "--slot-size", hex(SLOT), "-o", str(output)])
            self.assertEqual(0, code, text)
            image = output.read_bytes()
            self.assertEqual((SLOT, 1), (len(image), image[SLOT - 1024]))

    def test_confirm_exits_1_and_writes_nothing_on_a_refused_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, output = Path(tmp, "zephyr.signed.bin"), Path(tmp, "out.bin")
            source.write_bytes(signed_image(flags=0))
            code, text = self.run_main(["confirm", str(source), "--slot-size", hex(SLOT), "-o", str(output)])
            self.assertEqual(1, code, text)
            self.assertFalse(output.exists())

    def test_layout_exits_0_on_the_reference_values_and_1_on_an_overlap(self):
        with tempfile.TemporaryDirectory() as tmp:
            mcuboot, app = Path(tmp, "mcuboot.config"), Path(tmp, "app.config")
            mcuboot.write_text(mcuboot_layout_config())
            app.write_text(app_config())
            argv = ["layout", "--mcuboot-config", str(mcuboot), "--app-config", str(app)]
            self.assertEqual(0, self.run_main(argv)[0])
            app.write_text(app_config(CONFIG_SRAM_BASE_ADDRESS="0x20210000", CONFIG_SRAM_SIZE="64"))
            self.assertEqual(1, self.run_main(argv)[0])

    def test_layout_exits_1_and_names_the_option_when_the_trailer_alignments_differ(self):
        with tempfile.TemporaryDirectory() as tmp:
            mcuboot, app = Path(tmp, "mcuboot.config"), Path(tmp, "app.config")
            mcuboot.write_text(mcuboot_layout_config())
            app.write_text(app_config(CONFIG_MCUBOOT_BOOT_MAX_ALIGN="1"))
            code, text = self.run_main(["layout", "--mcuboot-config", str(mcuboot), "--app-config", str(app)])
            self.assertEqual(1, code, text)
            self.assertIn("CONFIG_MCUBOOT_BOOT_MAX_ALIGN=512", text)

    def test_make_with_secondary_sector_writes_the_table(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, config, output = self.make_files(tmp)
            code, text = self.run_main(["make", str(source), "--config", str(config), "-o", str(output),
                                        "--allow-test-key", "--secondary-sector", "0x100"])
            self.assertEqual(0, code, text)
            self.assertEqual((SECONDARY_TAG, 0x100), struct.unpack_from("<II", output.read_bytes(), 0x208))
            self.assertIn("secondary image table", text)

    def test_make_refuses_a_secondary_sector_inside_the_image_and_writes_nothing(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, config, output = self.make_files(tmp)
            code, text = self.run_main(["make", str(source), "--config", str(config), "-o", str(output),
                                        "--allow-test-key", "--secondary-sector", "1"])
            self.assertEqual(1, code, text)
            self.assertFalse(output.exists())

    def test_an_unreadable_file_is_a_usage_error(self):
        self.assertEqual(2, self.run_main(["make", "/nonexistent/zephyr.bin", "-o", "/nonexistent/out"])[0])


def read(name):
    return (FILES / name).read_text(encoding="utf-8")


def conf_lines(name):
    return [line.strip() for line in read(name).splitlines() if line.strip() and not line.startswith("#")]


def node_reg(text, label):
    match = re.search(r"\b%s:\s*[\w@-]+\s*\{[^}]*?reg\s*=\s*<\s*(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s*>" % label, text)
    if not match:
        raise AssertionError(f"no reg for {label}")
    return int(match.group(1), 16), int(match.group(2), 16)


class CompositionFilesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tool = load_module(TOOL, "make_emmc_boot_image")

    def test_the_four_files_exist(self):
        for name in ("mcuboot.conf", "mcuboot.overlay", "app.conf", "app.overlay"):
            self.assertTrue((FILES / name).is_file(), name)

    def test_mcuboot_is_built_to_run_from_ram_with_the_emmc_ivt_offset_and_a_dcd(self):
        lines = conf_lines("mcuboot.conf")
        for line in ("CONFIG_XIP=n", "CONFIG_IMAGE_VECTOR_TABLE_OFFSET=0x400",
                     "CONFIG_DEVICE_CONFIGURATION_DATA=y", "CONFIG_NXP_IMX_EXTERNAL_SDRAM=y"):
            self.assertIn(line, lines)

    def test_mcuboot_reads_its_slots_through_the_flash_disk_driver(self):
        lines = conf_lines("mcuboot.conf")
        for line in ("CONFIG_CRUX_FLASH_DISK=y", "CONFIG_CRUX_MMC_CACHE_FLUSH=y", "CONFIG_DISK_DRIVER_MMC=y",
                     "CONFIG_MCUBOOT_BOOT_MAX_ALIGN=512"):
            self.assertIn(line, lines)
        self.assertNotIn("CONFIG_CRUX_FLASH_DISK_READ_ONLY=y", lines)
        overlay = read("mcuboot.overlay")
        self.assertRegex(overlay, r"zephyr,flash-controller\s*=\s*&emmc_flash\s*;")

    def test_both_images_put_the_same_slots_on_the_flash_disk_node(self):
        slots = []
        for name in ("mcuboot.overlay", "app.overlay"):
            text = read(name)
            disk = text.index('compatible = "crux,flash-disk"')
            for label in ("slot0_partition", "slot1_partition"):
                self.assertGreater(text.index(f"{label}:"), disk, f"{label} is not under the flash-disk node in {name}")
                self.assertIn(f"/delete-node/ &{label};", text, name)
            slots.append((node_reg(text, "slot0_partition"), node_reg(text, "slot1_partition")))
        self.assertEqual(slots[0], slots[1])
        page = int(re.search(r"erase-block-size\s*=\s*<(\d+)>", read("mcuboot.overlay")).group(1))
        (start0, size0), (start1, size1) = slots[0]
        for value in (start0, size0, start1, size1):
            self.assertEqual(0, value % page)
        self.assertLessEqual(start0 + size0, start1)

    def test_each_slot_starts_at_a_non_zero_multiple_of_8_mib(self):
        # The first 8 MiB of the user area stay free for a first-stage image and a partition
        # table; slots sit on 8 MiB boundaries (docs/boot-emmc-backend-prototype.md, D4).
        for name in ("mcuboot.overlay", "app.overlay"):
            text = read(name)
            for label in ("slot0_partition", "slot1_partition"):
                start = node_reg(text, label)[0]
                self.assertNotEqual(0, start, f"{label} starts at 0 in {name}")
                self.assertEqual(0, start % 0x800000, f"{label} at {start:#x} in {name}")

    def test_mcuboot_names_the_flash_disk_as_its_flash_so_that_xip_is_not_selected(self):
        # FLASH_MCUX_FLEXSPI_XIP selects XIP whenever zephyr,flash sits under FlexSPI
        # (soc/nxp/common/Kconfig.flexspi_xip), which would override CONFIG_XIP=n.
        self.assertRegex(read("mcuboot.overlay"), r"zephyr,flash\s*=\s*&emmc_flash\s*;")
        # The application keeps the NOR: imgtool takes --align from its zephyr,flash.
        self.assertNotRegex(read("app.overlay"), r"zephyr,flash\s*=")

    def test_the_sector_count_is_set_for_the_slot_size_and_page(self):
        # MCUboot derives it only from a soc-nv-flash ancestor, which the driver node is not.
        conf = dict(line.split("=", 1) for line in conf_lines("mcuboot.conf"))
        overlay = read("mcuboot.overlay")
        page = int(re.search(r"erase-block-size\s*=\s*<(\d+)>", overlay).group(1))
        slot = max(node_reg(overlay, "slot0_partition")[1], node_reg(overlay, "slot1_partition")[1])
        self.assertEqual("n", conf["CONFIG_BOOT_MAX_IMG_SECTORS_AUTO"])
        self.assertEqual(slot // page, int(conf["CONFIG_BOOT_MAX_IMG_SECTORS"]))

    def test_the_flash_disk_node_has_address_0_like_a_device_that_is_not_memory_mapped(self):
        # MCUboot's flash_device_base() adds the partition's reg to the reg of the partition's
        # grandparent (DT_FIXED_PARTITION_ADDR), so the driver node needs an address. As for an
        # SPI NOR on its chip select, it is 0 under a parent with #size-cells = <0>.
        for name in ("mcuboot.overlay", "app.overlay"):
            text = read(name)
            self.assertRegex(text, r"#size-cells = <0>;\s*\n\s*emmc_flash: flash-disk@0 \{\s*\n\s*reg = <0>;", name)

    def test_the_bootloader_ram_window_and_retained_region_are_disjoint(self):
        overlay = read("mcuboot.overlay")
        conf = dict(line.split("=", 1) for line in conf_lines("mcuboot.conf"))
        ram = node_reg(overlay, "mcuboot_sram")
        retained = node_reg(overlay, "retained_sram")
        window = (int(conf["CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START"], 16),
                  int(conf["CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE"]))
        self.assertEqual([], self.tool.find_overlaps({"bootloader RAM": ram, "retained region": retained,
                                                       "executable window": window}))
        self.assertRegex(overlay, r"zephyr,sram\s*=\s*&mcuboot_sram\s*;")
        self.assertGreaterEqual(ram[0], 0x20210000, "the low 64 KiB of OCRAM2 must stay free")

    def test_the_application_shares_the_retained_region_and_writes_no_confirmed_image(self):
        self.assertEqual(node_reg(read("mcuboot.overlay"), "retained_sram"),
                         node_reg(read("app.overlay"), "retained_sram"))
        lines = conf_lines("app.conf")
        self.assertIn("CONFIG_MCUBOOT_GENERATE_CONFIRMED_IMAGE=n", lines)
        self.assertIn("CONFIG_RETENTION_BOOTLOADER_INFO_TYPE_MCUBOOT=y", lines)

    def test_both_images_set_the_trailer_alignment_to_the_slot_write_block(self):
        # The application links bootutil (CONFIG_RETENTION_BOOTLOADER_INFO_TYPE_MCUBOOT selects
        # CONFIG_MCUBOOT_BOOTUTIL_LIB). Its default alignment follows its zephyr,flash, the NOR, so
        # app.conf sets the value. The cross-build compares the built .config files ("layout").
        values = [dict(line.split("=", 1) for line in conf_lines(name)).get("CONFIG_MCUBOOT_BOOT_MAX_ALIGN")
                  for name in ("mcuboot.conf", "app.conf")]
        self.assertEqual(values[0], values[1], "CONFIG_MCUBOOT_BOOT_MAX_ALIGN of mcuboot.conf and app.conf")
        for name in ("mcuboot.overlay", "app.overlay"):
            block = re.search(r"write-block-size\s*=\s*<(\d+)>", read(name)).group(1)
            self.assertEqual(block, values[0], f"the write block in {name}")

    def test_the_overlays_say_the_image_must_not_be_programmed_to_an_evkb(self):
        for name in ("mcuboot.overlay", "app.overlay"):
            self.assertIn("must not be programmed", read(name), name)


class PageAndScriptTest(unittest.TestCase):
    def test_the_page_names_the_tool_the_files_and_the_script_that_exist(self):
        page = PAGE.read_text(encoding="utf-8")
        for path in (TOOL, FILES, SCRIPT, CHECKER):
            self.assertIn(str(path.relative_to(REPO)), page)
            self.assertTrue(path.exists(), path)

    def test_the_script_runs_the_tool_the_checker_and_imgtool(self):
        script = SCRIPT.read_text(encoding="utf-8")
        for needle in ("make_emmc_boot_image.py", " make ", " layout ", "check_hab_structure.py",
                       "--medium emmc", "imgtool.py\" verify", "-p always"):
            self.assertIn(needle, script)

    def test_only_the_ci_script_allows_the_published_test_key(self):
        self.assertIn("--allow-test-key", SCRIPT.read_text(encoding="utf-8"))
        commands = PAGE.read_text(encoding="utf-8").split("```")[1::2]
        self.assertFalse(any("--allow-test-key" in block for block in commands), "the page's commands are for boards")

    def test_the_page_shows_the_bench_key_and_the_confirmed_slot_image(self):
        page = PAGE.read_text(encoding="utf-8")
        self.assertIn("-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=", page)
        self.assertIn("make_emmc_boot_image.py confirm", page)

    def test_the_page_names_the_image_with_the_boot_header_bootable(self):
        commands = "".join(PAGE.read_text(encoding="utf-8").split("```")[1::2])
        self.assertIn("-o <build>/mcuboot.bootable.bin", commands)
        self.assertIn("--image <build>/mcuboot.bootable.bin", commands)


if __name__ == "__main__":
    unittest.main()
