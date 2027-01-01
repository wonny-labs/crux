#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Put two HAB-signed eMMC first-stage images into one boot-partition image, and take them out again.

  make <mcuboot-primary.hab-signed.bin> <mcuboot-secondary.hab-signed.bin> --partition-size <bytes>
       -o <output> [--bench]
  extract <boot-partition image> --primary <output> --secondary <output>

docs/boot-emmc-boot-path.md ("Secondary copy") is the design. Each input is the output of
hab_sign_image.py for an image that make_emmc_boot_image.py made; the primary copy must have been made
with --secondary-sector. make writes the primary copy at byte 0 and the secondary copy at the first
sector that the primary copy's secondary image table names, with zeros between them. It refuses:

- a copy without an IVT at 0x400 or without a CSF pointer (not signed);
- a copy whose IVT boot data pointer is not its self pointer + 32, because the length is read from there;
- a copy whose boot data length is not its own length, or not a whole number of 512-byte sectors,
  because the boot ROM copies the whole boot data length and one signed file must hold one copy only;
- a primary copy without the table, or a first sector below ceil(primary boot data length / 512);
- a copy whose CSF commands hab_verify_image.py refuses. That is every Unlock command, because a boot
  partition holds release images and only a dedicated revocation image may carry one; no option allows it. It
  is also a CSF that does not hold exactly the five commands of a release image, in order and with their key
  slots, formats and flags, a CSF that cannot be read, and a boot data start that is not the self pointer
  minus 0x400. The commands of the DCD are not read;
- a copy that does not fit the partition size, which is the eMMC part's boot partition size;
- with --bench, a pair of byte-identical copies, because bench results must name the copy that ran.

extract reads the table and the two boot data lengths and writes each copy, with the same checks except those
of the CSF commands and the boot data start, so that a read-out can be inspected. It also refuses a first
sector inside the primary copy or one path for both copies. It prints a note, and still writes the copies,
when a byte between or behind them is not 0x00 or 0xFF fill, because no check of a copy reads that byte. Check
each copy with tests/target/check_hab_structure.py and hab_verify_image.py, which makes those checks. Neither
command signs, verifies a signature or says what a boot ROM accepts. Nothing is written to a device.

Exit status: 0 done, 1 refused, 2 a usage error or an unreadable file. The standard library only.
"""
import argparse
import importlib.util
from pathlib import Path
import struct
import sys


def _load(tool):
    """A tool of this folder, imported without writing __pycache__ beside it."""
    path = Path(__file__).resolve().parent / f"{tool}.py"
    spec = importlib.util.spec_from_file_location(f"{tool}_for_partition", path)
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


_image = _load("make_emmc_boot_image")
_verifier = _load("hab_verify_image")
SECTOR = _image.SECTOR
IVT_OFFSET, IVT_TAG = _image.IVT_OFFSET, _image.IVT_TAG
TABLE_OFFSET, TABLE, TAG = _image.SECONDARY_TABLE_OFFSET, _image.SECONDARY_TABLE, _image.SECONDARY_TAG
BOOT_DATA_POINTER, SELF_POINTER, CSF_POINTER = IVT_OFFSET + 16, IVT_OFFSET + 20, IVT_OFFSET + 24
BOOT_DATA_LENGTH = _image.BOOT_DATA_OFFSET + 4


class BootPartitionError(Exception):
    """A copy or the pair breaks a rule of the boot-partition image."""


def _boot_data_length(data, where):
    """The boot data length, after checking that the IVT points to the boot data right after it.

    The ROM reads the length where the IVT's boot data pointer says; this tool reads a fixed offset,
    so it refuses a copy whose pointer names another place instead of reading the wrong length.
    """
    if len(data) < BOOT_DATA_LENGTH + 4 or data[IVT_OFFSET] != IVT_TAG:
        raise BootPartitionError(f"{where}: no IVT at 0x{IVT_OFFSET:x}")
    pointer, self_pointer = struct.unpack_from("<II", data, BOOT_DATA_POINTER)
    if pointer != self_pointer + _image.IVT_SIZE:
        raise BootPartitionError(f"{where}: the boot data pointer 0x{pointer:x} is not right after the IVT at "
                                 f"0x{self_pointer + _image.IVT_SIZE:x}")
    return struct.unpack_from("<I", data, BOOT_DATA_LENGTH)[0]


def check_copy(data, where):
    """Refuse a copy that is not one signed eMMC image whose boot data length is its own length."""
    length = _boot_data_length(data, where)
    if length != len(data):
        raise BootPartitionError(f"{where}: the boot data length {length} is not the file length {len(data)}")
    if length % SECTOR:
        raise BootPartitionError(f"{where}: {length} bytes is not a whole number of {SECTOR}-byte sectors")
    if struct.unpack_from("<I", data, CSF_POINTER)[0] == 0:
        raise BootPartitionError(f"{where}: the IVT has no CSF pointer; sign the copy first")


def check_commands(data, where):
    """Refuse a copy whose CSF does not hold exactly the commands of a release image, so also one with an Unlock
    command. The checks are those of hab_verify_image.py, which need only the standard library for this step.
    check_fields is needed too: both Install Key commands have one tag, so check_order accepts them swapped."""
    try:
        commands = _verifier.read_image(data, "emmc")["commands"]
        _verifier.check_order(commands)
        _verifier.check_fields(commands)
    except _verifier.Refused as error:
        raise BootPartitionError(f"{where}: {error}; {error.action}") from error


def first_sector(primary):
    """The first sector of the secondary copy, from the primary copy's secondary image table."""
    _, _, tag, sector, _ = TABLE.unpack_from(primary, TABLE_OFFSET)
    if tag != TAG:
        raise BootPartitionError(f"the primary copy has no secondary image table at 0x{TABLE_OFFSET:x} (tag "
                                 f"0x{tag:08x}, not 0x{TAG:08x}); make it with --secondary-sector")
    return sector


def assemble(primary, secondary, partition_size, bench=False):
    """The boot-partition image: the primary copy at sector 0, the secondary at the table's sector."""
    if partition_size <= 0 or partition_size % SECTOR:
        raise BootPartitionError(f"the partition size {partition_size} is not a positive multiple of {SECTOR}")
    for data, where in ((primary, "the primary copy"), (secondary, "the secondary copy")):
        check_copy(data, where)
        check_commands(data, where)
    sector = first_sector(primary)
    needed = len(primary) // SECTOR
    if sector < needed:
        raise BootPartitionError(f"the secondary copy's first sector {sector} is inside the primary copy, which "
                                 f"the boot ROM copies up to sector {needed - 1}; use {needed} or more")
    end = sector * SECTOR + len(secondary)
    if end > partition_size:
        raise BootPartitionError(f"the secondary copy ends at byte {end}, beyond the partition size {partition_size}")
    if bench and primary == secondary:
        raise BootPartitionError("--bench: the two copies are byte-identical, so a result cannot name the copy "
                                 "that ran; build them with different build markers")
    return primary + bytes(sector * SECTOR - len(primary)) + secondary


def extract(image):
    """The (primary, secondary) copies of a boot-partition image."""
    primary = image[:_boot_data_length(image, "the primary copy")]
    sector = first_sector(image)
    if sector * SECTOR < len(primary):
        raise BootPartitionError(f"the secondary copy's first sector {sector} is inside the primary copy, which "
                                 f"ends at byte {len(primary)}")
    rest = image[sector * SECTOR:]
    secondary = rest[:_boot_data_length(rest, "the secondary copy")]
    for data, where in ((primary, "the primary copy"), (secondary, "the secondary copy")):
        check_copy(data, where)
    return primary, secondary


def first_stray_byte(image, copies):
    """The offset of the first byte between or behind the two copies that is not fill, or None."""
    primary, secondary = copies
    start = first_sector(image) * SECTOR
    for low, high in ((len(primary), start), (start + len(secondary), len(image))):
        for offset in range(low, high):
            if image[offset] not in _verifier.FILL:
                return offset
    return None


def main(argv=None):
    parser = argparse.ArgumentParser(prog="make_boot_partition_image.py", description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)
    make = sub.add_parser("make", help="put two signed copies into one boot-partition image")
    make.add_argument("primary")
    make.add_argument("secondary")
    make.add_argument("--partition-size", required=True, type=lambda text: int(text, 0),
                      help="the boot partition size of the eMMC part in bytes")
    make.add_argument("--bench", action="store_true", help="refuse a pair of byte-identical copies")
    make.add_argument("-o", "--output", required=True)
    take = sub.add_parser("extract", help="write the two copies of a boot-partition image")
    take.add_argument("image")
    take.add_argument("--primary", required=True)
    take.add_argument("--secondary", required=True)
    try:
        args = parser.parse_args(argv)
    except SystemExit as stop:
        return stop.code if isinstance(stop.code, int) else 2
    if args.command == "extract" and Path(args.primary).resolve() == Path(args.secondary).resolve():
        print(f"error: --primary and --secondary name the same file {args.primary}", file=sys.stderr)
        return 2
    try:
        if args.command == "make":
            primary, secondary = Path(args.primary).read_bytes(), Path(args.secondary).read_bytes()
        else:
            image = Path(args.image).read_bytes()
    except OSError as error:
        print(f"error: {error.filename}: {error.strerror}", file=sys.stderr)
        return 2
    try:
        if args.command == "make":
            outputs = {args.output: assemble(primary, secondary, args.partition_size, args.bench)}
        else:
            copies = extract(image)
            outputs = {args.primary: copies[0], args.secondary: copies[1]}
    except BootPartitionError as error:
        print(f"boot-partition image refused: {error}", file=sys.stderr)
        return 1
    for path, data in outputs.items():
        Path(path).write_bytes(data)
    if args.command == "make":
        print(f"{args.output}: primary copy {len(primary)} bytes at sector 0, secondary copy {len(secondary)} "
              f"bytes at sector {first_sector(primary)}")
    else:
        print(f"{args.primary}: {len(copies[0])} bytes; {args.secondary}: {len(copies[1])} bytes")
        stray = first_stray_byte(image, copies)
        if stray is not None:
            print(f"note: the byte at offset 0x{stray:x} is outside both copies and is not 0x00 or 0xFF fill; no "
                  "check of the two copies reads it", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
