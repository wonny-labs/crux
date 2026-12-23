#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check zephyr/boot/make_boot_partition_image.py, which puts two HAB-signed eMMC images into one
boot-partition image: the primary copy at sector 0 and the secondary copy at the sector that the
primary copy's secondary image table names (docs/boot-emmc-boot-path.md, "Secondary copy").

The copies here are synthetic: the HAB container of tests/build/test_hab_sign_image.py behind a
cleared 1 KiB prefix, with the table written into the prefix. They have a CSF in the layout that
SPSDK writes, but no valid signature. Signing and signature checks of extracted copies are in
tests/build/boot_partition_image_spsdk/test_hab_signing.py. Nothing here says what a boot ROM does.
"""
import contextlib
import importlib.util
import io
from pathlib import Path
import struct
import sys
import tempfile
import unittest

BUILD = Path(__file__).resolve().parent
REPO = BUILD.parents[1]
TOOL = REPO / "zephyr/boot/make_boot_partition_image.py"
CHECKER = REPO / "tests/target/check_hab_structure.py"
SECTOR = 512
TABLE = 0x200
TAG = 0x00112233
BOOT_DATA_POINTER = 0x410
SELF_POINTER = 0x414
BOOT_DATA_LENGTH = 0x424
CSF_POINTER = 0x418
# The one Unlock command that a dedicated revocation image carries (tests/build/test_hab_verify_image.py).
SRK_REVOCATION = bytes.fromhex("b200082100000002")


def load(name, path):
    """Import a file as a module without writing __pycache__ beside it (see test_hab_sign_image.load)."""
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


hab = load("test_hab_sign_image_for_boot_partition", BUILD / "test_hab_sign_image.py")


def signed_copy(first_sector=0x40, marker=0, tag=TAG):
    """A signed-layout eMMC image whose boot data length is its own length, with a secondary image table."""
    data = bytearray(hab.device_image("emmc", hab.container("emmc")))
    if first_sector is not None:
        struct.pack_into("<5I", data, TABLE, 0, 0, tag, first_sector, 0)
    data[0x1400] = marker
    return bytes(data)


def csf_offset(copy):
    self_pointer, csf_pointer = struct.unpack_from("<2I", copy, SELF_POINTER)
    return csf_pointer - self_pointer + 0x400


def with_command(copy, command):
    """copy with one more CSF command after the last one. The records of the synthetic CSF move back by its
    length, so each location in the five commands grows by it; the boot data length follows the file length."""
    data, at = bytearray(copy), csf_offset(copy)
    length = struct.unpack_from(">H", data, at + 1)[0]
    offset = at + 4
    while offset < at + length:
        location = struct.unpack_from(">I", data, offset + 8)[0]
        struct.pack_into(">I", data, offset + 8, location + len(command))
        offset += struct.unpack_from(">H", data, offset + 1)[0]
    struct.pack_into(">H", data, at + 1, length + len(command))
    data[at + length:at + length] = command
    data += bytes(-len(data) % SECTOR)
    struct.pack_into("<I", data, BOOT_DATA_LENGTH, len(data))
    return bytes(data)


def commands_of(copy):
    """The bytes of each CSF command of copy."""
    at, found = csf_offset(copy), []
    end, offset = at + struct.unpack_from(">H", copy, at + 1)[0], at + 4
    while offset < end:
        length = struct.unpack_from(">H", copy, offset + 1)[0]
        found.append(copy[offset:offset + length])
        offset += length
    return found


def with_commands(copy, commands):
    """copy with these CSF commands instead of its own. The file keeps its length, and the rest keeps its place."""
    data, at, body = bytearray(copy), csf_offset(copy), b"".join(commands)
    struct.pack_into(">H", data, at + 1, 4 + len(body))
    data[at + 4:at + 4 + len(body)] = body
    return bytes(data)


class ToolCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tool = load("make_boot_partition_image_under_test", TOOL)
        cls.checker = load("check_hab_structure_for_boot_partition", CHECKER)

    def refused(self, *args, **kwargs):
        with self.assertRaises(self.tool.BootPartitionError) as caught:
            self.tool.assemble(*args, **kwargs)
        return str(caught.exception)


class AssembleTest(ToolCase):
    def test_the_primary_is_at_sector_0_and_the_secondary_at_the_table_sector(self):
        primary, secondary = signed_copy(), signed_copy(marker=1)
        image = self.tool.assemble(primary, secondary, 0x10000)
        self.assertEqual(primary, image[:len(primary)])
        self.assertEqual(secondary, image[0x40 * SECTOR:])
        self.assertEqual(bytes(0x40 * SECTOR - len(primary)), image[len(primary):0x40 * SECTOR])

    def test_each_extracted_copy_equals_its_input_and_passes_the_structure_checker(self):
        primary, secondary = signed_copy(), signed_copy(marker=1)
        copies = self.tool.extract(self.tool.assemble(primary, secondary, 0x10000))
        self.assertEqual((primary, secondary), copies)
        for copy in copies:
            report = self.checker.check_hab_structure(copy, "emmc", "present")
            self.assertTrue(report["ok"], self.checker.format_report(report))

    def test_a_first_sector_below_the_primary_boot_data_length_in_sectors_is_refused(self):
        sectors = len(signed_copy()) // SECTOR
        message = self.refused(signed_copy(first_sector=sectors - 1), signed_copy(marker=1), 0x10000)
        self.assertIn("first sector", message)
        self.tool.assemble(signed_copy(first_sector=sectors), signed_copy(marker=1), 0x10000)

    def test_a_secondary_copy_that_does_not_fit_the_partition_is_refused(self):
        secondary = signed_copy(marker=1)
        fits = 0x40 * SECTOR + len(secondary)
        self.assertIn("partition", self.refused(signed_copy(), secondary, fits - SECTOR))
        self.assertEqual(fits, len(self.tool.assemble(signed_copy(), secondary, fits)))

    def test_a_primary_copy_whose_boot_data_length_is_not_its_own_length_is_refused(self):
        longer = signed_copy() + bytes(SECTOR)
        self.assertIn("boot data length", self.refused(longer, signed_copy(marker=1), 0x10000))

    def test_a_secondary_copy_whose_boot_data_length_is_not_its_own_length_is_refused(self):
        shorter = bytearray(signed_copy(marker=1))
        struct.pack_into("<I", shorter, BOOT_DATA_LENGTH, len(shorter) - SECTOR)
        self.assertIn("boot data length", self.refused(signed_copy(), bytes(shorter), 0x10000))

    def test_a_length_that_is_not_whole_sectors_is_refused(self):
        uneven = bytearray(signed_copy(marker=1) + bytes(100))
        struct.pack_into("<I", uneven, BOOT_DATA_LENGTH, len(uneven))
        self.assertIn("whole number", self.refused(signed_copy(), bytes(uneven), 0x10000))

    def test_a_boot_data_pointer_that_is_not_right_after_the_ivt_is_refused(self):
        # The ROM reads the length where the pointer says; the tool must not read another place.
        moved = bytearray(signed_copy(marker=1))
        self_pointer = struct.unpack_from("<I", moved, SELF_POINTER)[0]
        struct.pack_into("<I", moved, BOOT_DATA_POINTER, self_pointer + 0x40)
        self.assertIn("boot data pointer", self.refused(signed_copy(), bytes(moved), 0x10000))
        self.assertIn("boot data pointer", self.refused(bytes(moved), signed_copy(marker=1), 0x10000))

    def test_a_primary_without_the_table_tag_is_refused(self):
        self.assertIn("table", self.refused(signed_copy(tag=0), signed_copy(marker=1), 0x10000))
        self.assertIn("table", self.refused(signed_copy(first_sector=None), signed_copy(marker=1), 0x10000))

    def test_an_unsigned_copy_is_refused(self):
        unsigned = bytearray(signed_copy(marker=1))
        struct.pack_into("<I", unsigned, CSF_POINTER, 0)
        self.assertIn("CSF", self.refused(signed_copy(), bytes(unsigned), 0x10000))

    def test_a_copy_with_an_unlock_command_is_refused(self):
        plain = signed_copy(marker=1)
        self.assertEqual(plain, with_command(plain, b""))  # guard: the helper changes nothing but the command
        for name, command in (("SRK revocation", SRK_REVOCATION), ("CAAM", bytes.fromhex("b200081d00000001"))):
            with self.subTest(unlock=name):
                message = self.refused(with_command(signed_copy(), command), plain, 0x10000)
                self.assertIn("the primary copy: an Unlock command at CSF offset", message)
                self.assertIn("do not release this image", message)
                self.assertIn("the secondary copy: an Unlock command at CSF offset",
                              self.refused(signed_copy(), with_command(plain, command), 0x10000))

    def test_a_copy_whose_csf_commands_cannot_be_read_is_refused(self):
        """Such a copy cannot be shown to be free of an Unlock command."""
        for name, position, value in (("no CSF header", 0, 0x00), ("an unknown command", 4, 0xCC),
                                      ("a command beyond the CSF", 5, 0xFF)):
            with self.subTest(case=name):
                broken = bytearray(signed_copy(marker=1))
                broken[csf_offset(broken) + position] = value
                self.assertIn("the secondary copy: ", self.refused(signed_copy(), bytes(broken), 0x10000))

    def assert_commands_refused(self, commands, phrase):
        plain = signed_copy(marker=1)
        for where, copies in (("primary", (with_commands(signed_copy(), commands), plain)),
                              ("secondary", (signed_copy(), with_commands(plain, commands)))):
            message = self.refused(*copies, 0x10000)
            self.assertIn(f"the {where} copy: ", message)
            self.assertIn(phrase, message)

    def test_a_copy_without_exactly_the_commands_of_a_release_image_in_order_is_refused(self):
        plain = signed_copy()
        srk, csfk, csf, img, image = own = commands_of(plain)
        self.assertEqual(plain, with_commands(plain, own))  # guard: the helper changes nothing but the commands
        for name, commands in (("no command", []), ("no image signature", [srk, csfk, csf, img]),
                               ("no CSF signature", [srk, csfk, img, image]),
                               ("another order", [srk, csfk, img, csf, image]),
                               ("one twice", [srk, csfk, csf, img, img])):
            with self.subTest(case=name):
                self.assert_commands_refused(commands, "the CSF commands are not exactly Install SRK")

    def test_a_copy_whose_commands_have_other_fields_than_a_release_image_is_refused(self):
        srk, csfk, csf, img, image = commands_of(signed_copy())
        for name, commands, phrase in (
                ("the CSFK first", [csfk, srk, csf, img, image], "not an Install SRK"),
                ("the CSF signature with the IMG key", [srk, csfk, csf[:4] + b"\x02" + csf[5:], img, image],
                 "not an Authenticate CSF"),
                ("an image signature over nothing", [srk, csfk, csf, img, b"\xca\x00\x0c" + image[3:12]],
                 "not an image Authenticate Data")):
            with self.subTest(case=name):
                self.assert_commands_refused(commands, phrase)

    def test_a_copy_whose_boot_data_start_disagrees_with_its_self_pointer_is_refused(self):
        """The CSF is found from the self pointer; the ROM loads the copy to the boot data start."""
        moved = bytearray(signed_copy(marker=1))
        start = struct.unpack_from("<I", moved, BOOT_DATA_LENGTH - 4)[0]
        struct.pack_into("<I", moved, BOOT_DATA_LENGTH - 4, start + SECTOR)
        self.assertIn("boot data start", self.refused(signed_copy(), bytes(moved), 0x10000))

    def test_a_copy_without_an_ivt_at_0x400_is_refused(self):
        broken = bytearray(signed_copy(marker=1))
        broken[0x400] = 0
        self.assertIn("IVT", self.refused(signed_copy(), bytes(broken), 0x10000))

    def test_a_partition_size_that_is_not_a_whole_number_of_sectors_is_refused(self):
        self.assertIn("partition", self.refused(signed_copy(), signed_copy(marker=1), 0x10000 + 1))

    def test_with_the_bench_option_a_byte_identical_pair_is_refused(self):
        self.assertIn("identical", self.refused(signed_copy(), signed_copy(), 0x10000, bench=True))
        self.tool.assemble(signed_copy(), signed_copy(marker=1), 0x10000, bench=True)

    def test_without_the_bench_option_a_byte_identical_pair_is_accepted(self):
        copy = signed_copy()
        self.assertEqual((copy, copy), self.tool.extract(self.tool.assemble(copy, copy, 0x10000)))


class ExtractTest(ToolCase):
    def test_a_copy_with_an_unlock_command_can_be_taken_out(self):
        """extract is for inspection, such as of a read-out; hab_verify_image.py then refuses the copy."""
        primary, secondary = with_command(signed_copy(), SRK_REVOCATION), signed_copy(marker=1)
        image = primary + bytes(0x40 * SECTOR - len(primary)) + secondary
        self.assertEqual((primary, secondary), self.tool.extract(image))

    def test_a_copy_whose_boot_data_start_disagrees_with_its_self_pointer_can_be_taken_out(self):
        primary, moved = signed_copy(), bytearray(signed_copy(marker=1))
        struct.pack_into("<I", moved, BOOT_DATA_LENGTH - 4, 0x20220000)
        image = primary + bytes(0x40 * SECTOR - len(primary)) + bytes(moved)
        self.assertEqual((primary, bytes(moved)), self.tool.extract(image))

    def test_an_image_without_the_table_is_refused(self):
        with self.assertRaises(self.tool.BootPartitionError):
            self.tool.extract(signed_copy(first_sector=None))

    def test_an_image_cut_inside_the_secondary_copy_is_refused(self):
        image = self.tool.assemble(signed_copy(), signed_copy(marker=1), 0x10000)
        with self.assertRaises(self.tool.BootPartitionError):
            self.tool.extract(image[:-SECTOR])

    def test_a_table_sector_inside_the_primary_copy_is_refused(self):
        image = signed_copy(first_sector=1) + bytes(0x40 * SECTOR)
        with self.assertRaises(self.tool.BootPartitionError) as caught:
            self.tool.extract(image)
        self.assertIn("inside the primary copy", str(caught.exception))

    def test_a_boot_data_pointer_that_is_not_right_after_the_ivt_is_refused(self):
        image = bytearray(self.tool.assemble(signed_copy(), signed_copy(marker=1), 0x10000))
        self_pointer = struct.unpack_from("<I", image, 0x40 * SECTOR + SELF_POINTER)[0]
        struct.pack_into("<I", image, 0x40 * SECTOR + BOOT_DATA_POINTER, self_pointer + 0x40)
        with self.assertRaises(self.tool.BootPartitionError) as caught:
            self.tool.extract(bytes(image))
        self.assertIn("boot data pointer", str(caught.exception))


class CommandLineTest(ToolCase):
    def run_main(self, argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = self.tool.main(argv)
        return code, out.getvalue() + err.getvalue()

    def files(self, tmp, primary, secondary):
        paths = Path(tmp, "primary.bin"), Path(tmp, "secondary.bin"), Path(tmp, "boot.bin")
        paths[0].write_bytes(primary)
        paths[1].write_bytes(secondary)
        return paths

    def test_make_writes_the_image_and_extract_writes_both_copies(self):
        with tempfile.TemporaryDirectory() as tmp:
            primary, secondary, output = self.files(tmp, signed_copy(), signed_copy(marker=1))
            code, text = self.run_main(["make", str(primary), str(secondary), "--partition-size", "0x10000",
                                        "--bench", "-o", str(output)])
            self.assertEqual(0, code, text)
            self.assertIn("sector 64", text)
            first, second = Path(tmp, "first.bin"), Path(tmp, "second.bin")
            code, text = self.run_main(["extract", str(output), "--primary", str(first), "--secondary", str(second)])
            self.assertEqual(0, code, text)
            self.assertEqual((signed_copy(), signed_copy(marker=1)), (first.read_bytes(), second.read_bytes()))

    def test_extract_names_bytes_outside_the_copies_that_are_not_fill(self):
        """No check of an extracted copy reads them, so the operator must learn that they are there."""
        primary, secondary = signed_copy(), signed_copy(marker=1)
        plain = self.tool.assemble(primary, secondary, 0x10000)
        gap, end = len(primary) + 3, len(plain) + 5
        for name, offset, value, noted in (("zeros", gap, 0x00, False), ("erased", gap, 0xFF, False),
                                           ("between", gap, 0x5A, True), ("behind", end, 0x5A, True)):
            with self.subTest(case=name), tempfile.TemporaryDirectory() as tmp:
                image = bytearray(plain + b"\xff" * SECTOR)
                image[offset] = value
                paths = [Path(tmp, part) for part in ("image.bin", "first.bin", "second.bin")]
                paths[0].write_bytes(image)
                code, text = self.run_main(["extract", str(paths[0]), "--primary", str(paths[1]),
                                            "--secondary", str(paths[2])])
                self.assertEqual(0, code, text)
                self.assertEqual((primary, secondary), (paths[1].read_bytes(), paths[2].read_bytes()))
                self.assertEqual(noted, f"note: the byte at offset {hex(offset)} is outside both copies" in text, text)
                self.assertEqual(noted, "note:" in text, text)

    def test_make_exits_1_and_writes_nothing_on_a_refused_pair(self):
        with tempfile.TemporaryDirectory() as tmp:
            primary, secondary, output = self.files(tmp, signed_copy(), signed_copy())
            code, text = self.run_main(["make", str(primary), str(secondary), "--partition-size", "0x10000",
                                        "--bench", "-o", str(output)])
            self.assertEqual(1, code, text)
            self.assertIn("identical", text)
            self.assertFalse(output.exists())

    def test_make_exits_1_and_writes_nothing_on_an_unlock_command(self):
        with tempfile.TemporaryDirectory() as tmp:
            primary, secondary, output = self.files(tmp, signed_copy(), with_command(signed_copy(), SRK_REVOCATION))
            code, text = self.run_main(["make", str(primary), str(secondary), "--partition-size", "0x10000",
                                        "-o", str(output)])
            self.assertEqual(1, code, text)
            self.assertIn("boot-partition image refused: the secondary copy: an Unlock command", text)
            self.assertFalse(output.exists())

    def test_extract_with_one_path_for_both_copies_is_a_usage_error_and_writes_nothing(self):
        with tempfile.TemporaryDirectory() as tmp:
            primary, secondary, output = self.files(tmp, signed_copy(), signed_copy(marker=1))
            output.write_bytes(self.tool.assemble(signed_copy(), signed_copy(marker=1), 0x10000))
            same = Path(tmp, "copy.bin")
            code, text = self.run_main(["extract", str(output), "--primary", str(same),
                                        "--secondary", str(Path(tmp, ".", "copy.bin"))])
            self.assertEqual(2, code, text)
            self.assertIn("same file", text)
            self.assertFalse(same.exists())

    def test_an_unreadable_file_is_a_usage_error(self):
        code, _ = self.run_main(["make", "/nonexistent/a", "/nonexistent/b", "--partition-size", "0x10000",
                                 "-o", "/nonexistent/c"])
        self.assertEqual(2, code)


if __name__ == "__main__":
    unittest.main()
