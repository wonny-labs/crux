# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/crash_dump.py, which turns the crash record of a device into a file for Zephyr's
coredump_gdbserver.py."""

import contextlib
import io
import pathlib
import re
import struct
import sys
import tempfile
import unittest
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[3]
HEADER = ROOT / "framework" / "src" / "crash_record.h"
sys.path.insert(0, str(ROOT / "scripts"))

import crash_dump  # noqa: E402

IMAGE = "1" * 40 + "-" + "2" * 40 + "-" + "3" * 64
REGISTERS = [0x1000 + index for index in range(17)]


def head(mark, data, covered=None):
    return mark + struct.pack("<II", len(data), zlib.crc32(covered if covered is not None else data))


def header(reason=25, tgt=3, bits=5):
    return struct.pack("<2sHHBBI", b"ZE", 2, tgt, bits, 0, reason)


def arch():
    return struct.pack("<cHH", b"A", 3, 76) + struct.pack("<19I", *REGISTERS, 1, 48)


def memory(start, data):
    return struct.pack("<cHII", b"M", 1, start, start + len(data)) + data


def area(dump, full=None, cause=True, status=True, size=32768):
    cause_data = struct.pack("<4I", 25, 6023, 1, 1) + struct.pack("<17I", *REGISTERS)
    cause_data += b"scenario worker".ljust(32, b"\0") + IMAGE.encode().ljust(160, b"\0")
    status_data = struct.pack("<4I", 0x8200, 0x40000000, 0x20, 0x24)
    whole = struct.pack("<I", len(dump) if full is None else full)
    out = bytearray(b"\xff" * size)
    out[0:4] = b"CRD1"
    out[4:16] = head(b"CAUS", cause_data) if cause else bytes(12)
    out[16:28] = head(b"STAT", status_data) if status else bytes(12)
    out[28:44] = head(b"DUMP", dump, whole + dump) + whole
    out[64:64 + len(cause_data)] = cause_data
    out[448:464] = status_data
    out[512:512 + len(dump)] = dump
    return bytes(out)


def blocks(data):
    """The memory blocks of a dump, as Zephyr's log_parser.py reads them."""
    at, found = 12, []
    while at < len(data):
        if data[at:at + 1] == b"A":
            at += 5 + struct.unpack_from("<H", data, at + 3)[0]
            continue
        kind, version, start, end = struct.unpack_from("<cHII", data, at)
        assert (kind, version) == (b"M", 1)
        found.append((start, data[at + 11:at + 11 + end - start]))
        assert len(found[-1][1]) == end - start
        at += 11 + end - start
    return found


class Record(unittest.TestCase):
    def test_the_places_are_those_of_the_firmware(self):
        text = HEADER.read_text(encoding="utf-8")
        for name in ("CAUSE_AT", "STATUS_AT", "DUMP_AT", "CAUSE_SIZE", "STATUS_SIZE", "NAME_SIZE", "IMAGE_SIZE"):
            value = int(re.search(rf"#define CRASH_{name} (\d+)u", text).group(1))
            self.assertEqual(value, getattr(crash_dump, name), name)
        self.assertEqual(int(re.search(r"#define CRASH_LAYOUT (0x[0-9a-f]+)u", text).group(1), 16),
                         int.from_bytes(crash_dump.LAYOUT, "little"))

    def test_a_whole_record(self):
        dump = header() + arch() + memory(0x20000100, b"abcd")
        record = crash_dump.read(area(dump))
        self.assertEqual((25, 6023, "scenario worker", IMAGE),
                         (record.reason, record.uptime_ms, record.thread, record.image))
        self.assertEqual(REGISTERS[6], record.registers["pc"])
        self.assertEqual(REGISTERS[16], record.registers["r11"])
        self.assertEqual(0x24, record.status["bfar"])
        self.assertEqual(dump, record.dump)
        self.assertFalse(record.cut)

    def test_a_damaged_part_is_missing(self):
        good = area(header() + arch() + memory(0x20000100, b"abcd"))
        for at, missing in ((100, "cause"), (450, "status"), (520, "dump"), (40, "dump")):
            damaged = bytearray(good)
            damaged[at] ^= 1
            if missing == "cause":
                with self.assertRaises(crash_dump.Problem):
                    crash_dump.read(bytes(damaged))
            else:
                self.assertIsNone(getattr(crash_dump.read(bytes(damaged)), missing), at)

    def test_a_stored_file_reads_as_the_area_does(self):
        # crash-<n>.bin ends with the dump (framework/src/crash_store.h), and at the place of the dump
        # when there is none.
        dump = header() + arch() + memory(0x20000100, b"abcd")
        whole = area(dump)
        self.assertEqual(crash_dump.read(whole).dump, crash_dump.read(whole[:512 + len(dump)]).dump)
        alone = bytearray(whole)
        alone[28:44] = bytes(16)
        record = crash_dump.read(bytes(alone[:512]))
        self.assertIsNone(record.dump)
        self.assertEqual("scenario worker", record.thread)

    def test_no_record(self):
        for content in (b"", bytes(100), bytes(32768), b"\xff" * 32768, b"CRD2" + area(b"")[4:]):
            with self.assertRaises(crash_dump.Problem):
                crash_dump.read(content)

    def test_a_length_past_the_end_is_no_dump(self):
        content = bytearray(area(b"ZE"))
        content[32:36] = struct.pack("<I", 0xFFFFFFFF)
        self.assertIsNone(crash_dump.read(bytes(content)).dump)


class Join(unittest.TestCase):
    """get_memory() of Zephyr's gdbstub.py loses a byte where one block ends and the next begins."""

    def joined(self, *parts, cut=False):
        data = crash_dump.join(header() + arch() + b"".join(memory(*part) for part in parts), cut)
        self.assertEqual(header() + arch(), data[:12 + 81])
        return blocks(data)

    def test_adjacent_and_overlapping_blocks_become_one(self):
        self.assertEqual([(100, b"abcdefgh")], self.joined((104, b"efgh"), (100, b"abcd")))
        self.assertEqual([(100, b"abcdefgh")], self.joined((100, b"abcdef"), (104, b"efgh")))
        self.assertEqual([(100, b"abcdefgh")], self.joined((100, b"abcdefgh"), (102, b"cd")))

    def test_blocks_apart_stay_apart(self):
        self.assertEqual([(100, b"abcd"), (105, b"fgh")], self.joined((105, b"fgh"), (100, b"abcd")))

    def test_an_empty_block_goes(self):
        self.assertEqual([(100, b"ab")], self.joined((100, b"ab"), (300, b"")))

    def test_a_cut_dump_ends_with_a_shorter_block(self):
        whole = header() + arch() + memory(0x20000000, b"thread") + memory(0x20001000, b"the stack")
        cut = crash_dump.join(whole[:-4], True)
        self.assertEqual([(0x20000000, b"thread"), (0x20001000, b"the s")], blocks(cut))
        for length in range(12 + 81, len(whole)):
            for start, data in blocks(crash_dump.join(whole[:length], True)):
                self.assertTrue((start == 0x20000000 and b"thread".startswith(data)) or
                                (start == 0x20001000 and b"the stack".startswith(data)), length)

    def test_what_is_not_such_a_dump_is_refused(self):
        whole = header() + arch() + memory(0x20000000, b"thread")
        for bad in (b"", b"XX" + whole[2:], header(bits=6) + arch(), header() + b"Q123", whole[:-1],
                    header() + arch()[:20], header() + struct.pack("<cHII", b"M", 1, 200, 100)):
            with self.assertRaises(crash_dump.Problem):
                crash_dump.join(bad, False)


class Program(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = pathlib.Path(directory.name)
        self.area = self.directory / "area.bin"
        self.elf = self.directory / "zephyr.elf"
        self.output = self.directory / "core.bin"
        self.area.write_bytes(area(header() + arch() + memory(0x20000100, b"abcd")))
        self.elf.write_bytes(b"\x7fELF" + b"\0text\0" + IMAGE.encode() + b"\0more")

    def run_program(self, *arguments):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            status = crash_dump.main([str(argument) for argument in arguments])
        return status, out.getvalue(), err.getvalue()

    def test_it_shows_the_cause(self):
        status, out, _ = self.run_program(self.area)
        self.assertEqual(0, status)
        for text in ("reason   25", "scenario worker", IMAGE, "pc       0x00001006", "cfsr     0x00008200", "mmfar    0x"):
            self.assertIn(text, out)

    def test_it_writes_the_dump(self):
        status, out, _ = self.run_program(self.area, "--elf", self.elf, "--output", self.output)
        self.assertEqual(0, status)
        self.assertEqual([(0x20000100, b"abcd")], blocks(self.output.read_bytes()))
        self.assertIn("coredump_gdbserver.py", out)
        # Without it the server listens on every network interface, and a dump can hold secrets.
        self.assertIn("--pipe", out)

    def test_it_refuses_another_image(self):
        for content in (b"\x7fELF" + b"9" * 146, b"\x7fELF", IMAGE.encode() + b"\0",
                        b"\x7fELF" + IMAGE.encode() + b"-more\0"):
            self.elf.write_bytes(content)
            status, _, err = self.run_program(self.area, "--elf", self.elf, "--output", self.output)
            self.assertEqual(1, status)
            self.assertIn("another image", err)
            self.assertFalse(self.output.exists())

    def test_a_cut_dump_is_written_and_named(self):
        dump = header() + arch() + memory(0x20000100, b"x" * 100)
        self.area.write_bytes(area(dump[:-50], full=len(dump)))
        status, out, _ = self.run_program(self.area, "--elf", self.elf, "--output", self.output)
        self.assertEqual(0, status)
        self.assertIn("cut", out)
        self.assertEqual([(0x20000100, b"x" * 50)], blocks(self.output.read_bytes()))

    def test_no_dump(self):
        content = bytearray(self.area.read_bytes())
        content[28] = 0
        self.area.write_bytes(bytes(content))
        status, out, err = self.run_program(self.area, "--elf", self.elf, "--output", self.output)
        self.assertEqual(1, status)
        self.assertIn("scenario worker", out)
        self.assertIn("no dump", err)

    def test_no_record_and_no_file(self):
        self.area.write_bytes(bytes(1024))
        self.assertEqual(1, self.run_program(self.area)[0])
        self.assertEqual(1, self.run_program(self.directory / "missing")[0])

    def test_output_needs_the_elf_file(self):
        with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
            crash_dump.main([str(self.area), "--output", str(self.output)])


if __name__ == "__main__":
    unittest.main()
