#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Make the eMMC first-stage boot image of an i.MX RT10xx MCUboot build, and check its RAM layout.

  make <zephyr.bin> [--config <.config>] -o <output> [--max-size <bytes>]
  layout --mcuboot-config <.config> --app-config <.config> [--image <file>]

docs/boot-emmc-boot-path.md is the design. The input is the binary of an MCUboot built without
XIP, whose Zephyr boot header has its IVT at 0x400 (CONFIG_IMAGE_VECTOR_TABLE_OFFSET=0x400). The
tool clears bytes 0x000 to 0x3ff, which hold a FlexSPI NOR configuration block in that build, pads
the image to a multiple of 512 bytes and writes the padded size into the boot data length, which
Zephyr fills with the size of the RAM sections only. It refuses an image whose IVT, boot data or
DCD break the rules of the design page, and changes nothing else.

It checks structure and layout only. It does not sign, add a CSF or say what a boot ROM accepts.
Check the output with tests/target/check_hab_structure.py check <output> --medium emmc --csf absent.

Exit status: 0 done or no problem, 1 the image or the layout is refused, 2 a usage error or an
unreadable file. The standard library only.
"""
import argparse
import struct
import sys

IVT_OFFSET = 0x400
IVT_SIZE = 32
IVT_TAG = 0xD1
DCD_TAG = 0xD2
BOOT_DATA_OFFSET = IVT_OFFSET + IVT_SIZE
BOOT_DATA_SIZE = 12
FIRST_READ = 0x1000  # the ROM reads the first 4 KB, which must hold the IVT, boot data and DCD
DCD_MAX_LENGTH = 1768
SECTOR = 512
ROM_MAX_IMAGE = 32 * 1024 * 1024


class ImageError(Exception):
    """The image or its configuration breaks a rule of the eMMC boot image."""


def _hex(value):
    return f"0x{value:x}"


def parse_config(text):
    """The CONFIG_* values of a Zephyr .config, as strings. Unset options are absent."""
    values = {}
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("CONFIG_") and "=" in line:
            key, value = line.split("=", 1)
            values[key] = value.strip().strip('"')
    return values


def _int(config, key):
    if key not in config:
        raise ImageError(f"{key} is not set in the configuration")
    try:
        return int(config[key], 0)
    except ValueError:
        raise ImageError(f"{key}={config[key]} is not a number") from None


def _check_config(config, start, size):
    if config.get("CONFIG_XIP") == "y":
        raise ImageError("CONFIG_XIP=y: the boot ROM copies the image to RAM, so MCUboot must be built without XIP")
    for key in ("CONFIG_NXP_IMXRT_BOOT_HEADER", "CONFIG_DEVICE_CONFIGURATION_DATA"):
        if config.get(key) != "y":
            raise ImageError(f"{key} is not y: the image needs Zephyr's boot header with the board's DCD")
    if _int(config, "CONFIG_IMAGE_VECTOR_TABLE_OFFSET") != IVT_OFFSET:
        raise ImageError(f"CONFIG_IMAGE_VECTOR_TABLE_OFFSET is {config['CONFIG_IMAGE_VECTOR_TABLE_OFFSET']}, "
                         f"not {_hex(IVT_OFFSET)} for eMMC")
    base = _int(config, "CONFIG_SRAM_BASE_ADDRESS")
    if base != start:
        raise ImageError(f"CONFIG_SRAM_BASE_ADDRESS {_hex(base)} differs from the boot data start {_hex(start)}")
    ram = _int(config, "CONFIG_SRAM_SIZE") * 1024
    if size > ram:
        raise ImageError(f"the image is {size} bytes, more than the RAM region of CONFIG_SRAM_SIZE ({ram} bytes)")


def make_image(data, config=None, max_size=None):
    """The device image for an eMMC boot area, made from a non-XIP Zephyr MCUboot binary."""
    data = bytearray(data)
    if len(data) < FIRST_READ or data[IVT_OFFSET] != IVT_TAG or data[IVT_OFFSET + 1:IVT_OFFSET + 3] != b"\x00\x20":
        raise ImageError(f"no IVT at {_hex(IVT_OFFSET)}: build MCUboot with CONFIG_IMAGE_VECTOR_TABLE_OFFSET=0x400 "
                         "(an IVT at 0x1000 is the NOR layout)")
    entry, _, dcd, boot_data, self_ptr, csf, _ = struct.unpack_from("<IIIIIII", data, IVT_OFFSET + 4)
    start = self_ptr - IVT_OFFSET
    bd_start, _, plugin = struct.unpack_from("<III", data, BOOT_DATA_OFFSET)
    if bd_start != start:
        raise ImageError(f"the self pointer {_hex(self_ptr)} minus {_hex(IVT_OFFSET)} is {_hex(start)}, but the "
                         f"boot data start is {_hex(bd_start)}")
    if boot_data != start + BOOT_DATA_OFFSET:
        raise ImageError(f"the boot data pointer {_hex(boot_data)} is not right after the IVT at "
                         f"{_hex(start + BOOT_DATA_OFFSET)}")
    if plugin != 0:
        raise ImageError(f"the plugin flag is {plugin}, not 0")
    if csf != 0:
        raise ImageError(f"the image already carries a CSF pointer {_hex(csf)}; sign after this step, not before")
    if dcd == 0:
        raise ImageError("the image has no DCD, which brings the SDRAM up for the application copy")
    dcd_offset = dcd - start
    if not BOOT_DATA_OFFSET + BOOT_DATA_SIZE <= dcd_offset <= FIRST_READ - 4:
        raise ImageError(f"the DCD at offset {_hex(dcd_offset)} is not inside the first 4 KB after the boot data")
    tag, dcd_length = data[dcd_offset], struct.unpack_from(">H", data, dcd_offset + 1)[0]
    if tag != DCD_TAG:
        raise ImageError(f"no DCD header at offset {_hex(dcd_offset)} (tag {_hex(tag)})")
    if dcd_length > DCD_MAX_LENGTH:
        raise ImageError(f"the DCD is {dcd_length} bytes, over the documented maximum of {DCD_MAX_LENGTH}")
    if dcd_offset + dcd_length > FIRST_READ:
        raise ImageError(f"the DCD ends at offset {_hex(dcd_offset + dcd_length)}, beyond the first 4 KB that the "
                         "ROM reads before it runs the DCD")

    data[:IVT_OFFSET] = bytes(IVT_OFFSET)
    data += bytes(-len(data) % SECTOR)
    size = len(data)
    if size > ROM_MAX_IMAGE:
        raise ImageError(f"the image is {size} bytes, over the boot ROM maximum of 32 MiB")
    if max_size is not None and size > max_size:
        raise ImageError(f"the image is {size} bytes, over --max-size {max_size}")
    if not start + FIRST_READ <= entry < start + size:
        raise ImageError(f"the entry {_hex(entry)} is not inside the image [{_hex(start + FIRST_READ)}, "
                         f"{_hex(start + size)})")
    if config is not None:
        _check_config(config, start, size)
    struct.pack_into("<I", data, BOOT_DATA_OFFSET + 4, size)
    return bytes(data)


def find_overlaps(regions):
    """Pairs of {name: (start, size)} regions that overlap, as sentences."""
    items = list(regions.items())
    found = []
    for index, (name_a, (start_a, size_a)) in enumerate(items):
        for name_b, (start_b, size_b) in items[index + 1:]:
            if start_a < start_b + size_b and start_b < start_a + size_a:
                found.append(f"{name_a} [{_hex(start_a)}, {_hex(start_a + size_a)}) and {name_b} "
                             f"[{_hex(start_b)}, {_hex(start_b + size_b)}) overlap")
    return found


def check_layout(mcuboot, app, image_size=None):
    """Problems of the RAM layout of an eMMC composition, read from the two .config files."""
    try:
        ram = (_int(mcuboot, "CONFIG_SRAM_BASE_ADDRESS"), _int(mcuboot, "CONFIG_SRAM_SIZE") * 1024)
        window = (_int(mcuboot, "CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START"),
                  _int(mcuboot, "CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE"))
        app_ram = (_int(app, "CONFIG_SRAM_BASE_ADDRESS"), _int(app, "CONFIG_SRAM_SIZE") * 1024)
    except ImageError as error:
        return [str(error)]
    problems = find_overlaps({"the bootloader RAM": ram, "the executable window": window})
    problems += find_overlaps({"the bootloader RAM": ram, "the application RAM": app_ram})
    if not window[0] <= app_ram[0] < window[0] + window[1]:
        problems.append(f"the application RAM base {_hex(app_ram[0])} is outside the executable window "
                        f"[{_hex(window[0])}, {_hex(window[0] + window[1])})")
    if image_size is not None and image_size > ram[1]:
        problems.append(f"the image is {image_size} bytes, more than the bootloader RAM ({ram[1]} bytes)")
    return problems


def _read(path, mode="rb"):
    with open(path, mode) as stream:
        return stream.read()


def main(argv=None):
    parser = argparse.ArgumentParser(prog="make_emmc_boot_image.py", description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)
    make = sub.add_parser("make", help="make the eMMC device image from zephyr.bin")
    make.add_argument("binary")
    make.add_argument("--config", help="the MCUboot .config, to cross-check the build options")
    make.add_argument("-o", "--output", required=True)
    make.add_argument("--max-size", type=lambda text: int(text, 0), help="the boot partition size in bytes")
    layout = sub.add_parser("layout", help="check the RAM layout of the two images")
    layout.add_argument("--mcuboot-config", required=True)
    layout.add_argument("--app-config", required=True)
    layout.add_argument("--image", help="the eMMC image, to check that it fits the bootloader RAM")
    try:
        args = parser.parse_args(argv)
    except SystemExit as stop:
        return stop.code if isinstance(stop.code, int) else 2
    try:
        if args.command == "make":
            data = _read(args.binary)
            config = parse_config(_read(args.config, "r")) if args.config else None
        else:
            mcuboot = parse_config(_read(args.mcuboot_config, "r"))
            app = parse_config(_read(args.app_config, "r"))
            image_size = len(_read(args.image)) if args.image else None
    except OSError as error:
        print(f"error: {error.filename}: {error.strerror}", file=sys.stderr)
        return 2
    if args.command == "make":
        try:
            image = make_image(data, config=config, max_size=args.max_size)
        except ImageError as error:
            print(f"eMMC boot image refused: {error}", file=sys.stderr)
            return 1
        with open(args.output, "wb") as stream:
            stream.write(image)
        print(f"{args.output}: {len(image)} bytes, IVT at {_hex(IVT_OFFSET)}, boot data length {len(image)}")
        return 0
    problems = check_layout(mcuboot, app, image_size)
    for problem in problems:
        print(f"layout problem: {problem}", file=sys.stderr)
    if not problems:
        print("layout: the bootloader RAM, the executable window and the application RAM agree")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
