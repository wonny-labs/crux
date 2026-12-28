#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Read the crash record of a device and prepare its dump for GDB.

AREA is a file with the bytes of the retained memory crux_framework_crash, saved with a debug probe
(docs/framework/crash-dump.md). Without options the program shows what failed. With --elf and
--output it also writes the dump for scripts/coredump/coredump_gdbserver.py of Zephyr and prints
the command that opens it in GDB:

  crash_dump.py area.bin
  crash_dump.py area.bin --elf build/zephyr/zephyr.elf --output core.bin

It refuses an ELF file that does not hold the image identity of the record, because GDB would then
show wrong functions without a warning. It changes two things in the dump. Blocks of memory that
overlap or touch become one, because gdbstub.py of Zephyr 4.5.0 loses a byte where a read goes from
one block into the next. The last block of a dump that was cut gets its real length.

A dump can hold any data of the thread that failed, passwords and keys included. Treat both files
as confidential.
"""

import argparse
import dataclasses
import struct
import sys
import zlib

# The layout of framework/src/crash_record.h.
LAYOUT = b"CRD1"
CAUSE_HEAD, STATUS_HEAD, DUMP_HEAD, DUMP_FULL = 4, 16, 28, 40
CAUSE_AT, STATUS_AT, DUMP_AT = 64, 448, 512
CAUSE_SIZE, STATUS_SIZE, NAME_SIZE, IMAGE_SIZE = 276, 16, 32, 160
REGISTERS = ("r0", "r1", "r2", "r3", "r12", "lr", "pc", "xpsr", "sp",
             "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11")

# The format of Zephyr's core dump: include/zephyr/debug/coredump.h.
FILE_HEADER = struct.Struct("<2sHHBBI")
ARCH_HEADER = struct.Struct("<cHH")
MEMORY_HEADER = struct.Struct("<cHII")


class Problem(Exception):
    """The input cannot be used."""


@dataclasses.dataclass
class Record:
    reason: int
    uptime_ms: int
    thread: str
    image: str
    registers: dict = None
    status: dict = None
    dump: bytes = None
    dump_full: int = 0

    @property
    def cut(self):
        return self.dump is not None and len(self.dump) < self.dump_full


def _part(area, head, mark, at, covered_before=b""):
    """The bytes of a part, or None unless its mark, its length and its checksum hold."""
    found, length, checksum = struct.unpack_from("<4sII", area, head)
    data = area[at:at + length]
    if found != mark or len(data) != length or zlib.crc32(covered_before + data) != checksum:
        return None
    return data


def _text(data):
    return data.split(b"\0", 1)[0].decode("ascii", "replace")


def read(area):
    """The record in the bytes of the area."""
    if len(area) < DUMP_AT or area[:4] != LAYOUT:
        raise Problem("no crash record of a known layout: is the address right, and was the power on all the time?")
    cause = _part(area, CAUSE_HEAD, b"CAUS", CAUSE_AT)
    if cause is None or len(cause) != CAUSE_SIZE:
        raise Problem("the crash record has no cause that is whole")
    reason, uptime_ms, _sequence, flags = struct.unpack_from("<4I", cause)
    name_at = 16 + 4 * len(REGISTERS)
    record = Record(reason, uptime_ms, _text(cause[name_at:name_at + NAME_SIZE]),
                    _text(cause[name_at + NAME_SIZE:]))
    if flags & 1:
        record.registers = dict(zip(REGISTERS, struct.unpack_from(f"<{len(REGISTERS)}I", cause, 16)))
    status = _part(area, STATUS_HEAD, b"STAT", STATUS_AT)
    if status is not None and len(status) == STATUS_SIZE:
        record.status = dict(zip(("cfsr", "hfsr", "mmfar", "bfar"), struct.unpack("<4I", status)))
    record.dump = _part(area, DUMP_HEAD, b"DUMP", DUMP_AT, area[DUMP_FULL:DUMP_FULL + 4])
    record.dump_full = struct.unpack_from("<I", area, DUMP_FULL)[0]
    return record


def _merge(blocks):
    """The blocks (start, data) in order of address, those that overlap or touch as one."""
    merged = []
    for start, data in sorted(blocks, key=lambda block: block[0]):
        if merged and start <= merged[-1][0] + len(merged[-1][1]):
            first, before = merged[-1]
            offset = start - first
            merged[-1] = (first, before[:offset] + data + before[offset + len(data):])
        elif data:
            merged.append((start, data))
    return merged


def join(dump, cut):
    """The dump with the blocks joined. cut: its end is missing."""
    if len(dump) < FILE_HEADER.size:
        raise Problem("the dump has no header")
    mark, _version, _target, pointer_bits, _flags, _reason = FILE_HEADER.unpack_from(dump)
    if mark != b"ZE" or pointer_bits != 5:
        raise Problem("the dump is not a core dump of a 32-bit Zephyr target")
    at = FILE_HEADER.size
    registers, blocks = b"", []
    while at < len(dump):
        kind = dump[at:at + 1]
        header = {b"A": ARCH_HEADER, b"M": MEMORY_HEADER}.get(kind)
        if header is None:
            raise Problem(f"unknown block {kind!r} in the dump")
        if len(dump) - at < header.size:
            if cut:
                break
            raise Problem("the dump ends in the header of a block")
        if kind == b"A":
            size = header.unpack_from(dump, at)[2]
        else:
            _kind, _version, start, end = header.unpack_from(dump, at)
            if end < start:
                raise Problem("a block of the dump ends before it starts")
            size = end - start
        data = dump[at + header.size:at + header.size + size]
        if len(data) < size and not (cut and kind == b"M"):
            raise Problem("the dump ends in the middle of a block")
        if kind == b"A":
            registers += dump[at:at + header.size + size]
        else:
            blocks.append((start, data))
        at += header.size + size
    memory = b"".join(MEMORY_HEADER.pack(b"M", 1, start, start + len(data)) + data for start, data in _merge(blocks))
    return dump[:FILE_HEADER.size] + registers + memory


def built_from(elf, image):
    """Whether the bytes of the ELF file hold the identity of the image as a whole text."""
    return elf[:4] == b"\x7fELF" and image != "" and image.encode("ascii", "replace") + b"\0" in elf


def show(record):
    print(f"reason   {record.reason}")
    print(f"uptime   {record.uptime_ms} ms")
    print(f"thread   {record.thread or 'unknown'}")
    print(f"image    {record.image}")
    for values in (record.registers, record.status):
        for name, value in (values or {}).items():
            print(f"{name:<9}0x{value:08x}")
    if record.dump is not None:
        print(f"dump     {len(record.dump)} bytes" + (f", cut from {record.dump_full}" if record.cut else ""))


def main(arguments=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("area", metavar="AREA", help="the bytes of the retained memory")
    parser.add_argument("--elf", help="the ELF file of the image that failed")
    parser.add_argument("--output", help="the file to write the dump to")
    options = parser.parse_args(arguments)
    if (options.elf is None) != (options.output is None):
        parser.error("--elf and --output go together")
    try:
        with open(options.area, "rb") as file:
            record = read(file.read())
        show(record)
        if options.output is None:
            return 0
        if record.dump is None:
            raise Problem("the record has no dump that is whole: a second fault or a reset interrupted it")
        with open(options.elf, "rb") as file:
            if not built_from(file.read(), record.image):
                raise Problem(f"{options.elf} is another image than the one that failed")
        joined = join(record.dump, record.cut)
        with open(options.output, "wb") as file:
            file.write(joined)
    except (OSError, Problem) as problem:
        print(f"crash_dump: {problem}", file=sys.stderr)
        return 1
    # Through a pipe: without --pipe the server listens on every network interface.
    print(f"\nNow run, with ZEPHYR_BASE set:\n"
          f"  arm-zephyr-eabi-gdb {options.elf} -ex 'target remote | python3 "
          f"$ZEPHYR_BASE/scripts/coredump/coredump_gdbserver.py {options.elf} {options.output} --pipe' -ex backtrace")
    return 0


if __name__ == "__main__":
    sys.exit(main())
