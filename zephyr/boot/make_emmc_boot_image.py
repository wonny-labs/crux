#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Make the eMMC first-stage boot image of an i.MX RT10xx MCUboot build, and check its layout.

  make <zephyr.bin> --config <.config> -o <output> [--max-size <bytes>] [--allow-test-key]
       [--secondary-sector <first sector of the secondary copy>]
  layout --mcuboot-config <.config> --app-config <.config> [--image <file>]
  confirm <zephyr.signed.bin> --slot-size <bytes> -o <output> [--max-align 512] [--erased-value 0xff]

docs/boot-emmc-boot-path.md is the design. The input of make is the binary of an MCUboot built
without XIP, whose Zephyr boot header has its IVT at 0x400 (CONFIG_IMAGE_VECTOR_TABLE_OFFSET=0x400).
The tool clears bytes 0x000 to 0x3ff, which hold a FlexSPI NOR configuration block in that build,
pads the image to a multiple of 512 bytes and writes the padded size into the boot data length,
which Zephyr fills with the size of the RAM sections only. With --secondary-sector it writes the
boot ROM's secondary image table at 0x200 instead of zeros. It refuses an image whose IVT, boot data
or DCD break the rules of the design page, and changes nothing else. It also refuses a bootloader
whose .config names one of MCUboot's published test keys; --allow-test-key is for CI builds only.

confirm pads a signed RAM-load application image to its slot and writes a confirmed MCUboot trailer
for a write block larger than the 128 bytes that the pinned imgtool accepts, as imgtool's
--pad --confirm does for smaller ones.

It checks structure and layout only. It does not sign, add a CSF or say what a boot ROM accepts.
Check the output with tests/target/check_hab_structure.py check <output> --medium emmc --csf absent.

Exit status: 0 done or no problem, 1 the image or the layout is refused, 2 a usage error or an
unreadable file. The standard library only.
"""
import argparse
import base64
import binascii
import hashlib
import os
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
# The secondary image table of the i.MX RT1060 reference manual (Rev. 3, section 9.6.7.4, Table 9-34):
# chipNum, driveType, tag, firstSectorNumber and sectorCount at 0x200, the first two and the last
# reserved. The manual gives no field width or byte order; 32-bit little-endian words are an inference.
SECONDARY_TABLE_OFFSET = 0x200
SECONDARY_TABLE = struct.Struct("<5I")
SECONDARY_TAG = 0x00112233

# The MCUboot image and slot trailer at the pinned revision d7a6b3d9 (the same as at 725d63c9).
IMAGE_MAGIC = 0x96F3B83D  # boot/bootutil/include/bootutil/image.h
IMAGE_HEADER = struct.Struct("<IIHHII")  # magic, load address, header size, protected TLV size, image size, flags
IMAGE_F_RAM_LOAD = 0x20
TLV_INFO_MAGIC = 0x6907
TLV_PROT_INFO_MAGIC = 0x6908
TRAILER_MAGIC_SIZE = 16
# The magic for an alignment of 8, and the 14 bytes after the alignment for any larger one
# (boot/bootutil/src/bootutil_public.c 61-78).
TRAILER_MAGIC_8 = bytes.fromhex("77c295f360d2ef7f3552500f2cb67980")
TRAILER_MAGIC_TAIL = bytes.fromhex("2de15d29410b8d77679c110f1f8a")
FLAG_SET = 0x01  # BOOT_FLAG_SET
MAX_ALIGN_OPTION = "CONFIG_MCUBOOT_BOOT_MAX_ALIGN"
MIN_TRAILER_ALIGN = 8  # BOOT_MAX_ALIGN without MCUBOOT_BOOT_MAX_ALIGN (bootutil/bootutil_public.h)

# SHA-256 of the DER of every PEM key file in the root of the pinned MCUboot, and of the public key
# of each of its EC and RSA signing keys (openssl pkey -pubout), the form a public-only PEM holds.
# The names cover MCUboot's own list (boot/zephyr/CMakeLists.txt, mcuboot_default_signature_files).
TEST_KEY_DIGESTS = {
    "310c5d9d900f4fc5044f850d53da3ac56a206e4c867ed86e3b80bbd5503f0389": "enc-ec256-priv.pem",
    "3c23fc4e1d332a0c86e6a8bf6ecf26046d702302e135bf53fc04a009a33a78c5": "enc-ec256-pub.pem",
    "4f5ea45e8d0740add74709e3779b859b646117d9a296d303e56ad27d43514bba": "enc-rsa2048-priv.pem",
    "95ac5d264689fa25b14a87a9bc950abfb1a77e5e628e7b13b5f1940c9a1c65b8": "enc-rsa2048-pub.pem",
    "785cd7aa85561728feb3c6483538dc696d92859a2c3d69a4b7ef8b2f2621feab": "enc-x25519-priv.pem",
    "9a1dc1eb80199d8498f2a75dde0a7b75216e8302bf3a12bd04f153f48f3f24a0": "enc-x25519-pub.pem",
    "eadd054616170658620c6df0782e3ce27c124525210a23bd338fccbc7ce0fd67": "root-ec-p256-pkcs8.pem",
    "5d9b4170fa6435681932778bdf5aaaf273e93105832eccfa49e3f45a967ba0f3": "root-ec-p256.pem",
    "e30466f6b8470c1f29070b17f1e2d3e94d445e3f608087fdc711e4382bb538b6": "public key of root-ec-p256.pem",
    "021807613b50625829ffe059ec992e47b6201c8e3cc6372dfd28e956e2124818": "root-ec-p384-pkcs8.pem",
    "19d7d5a6371e9051518b92777f9522e044d2b12c85cc93ef246787f874bf984e": "root-ec-p384.pem",
    "6bcd1e16d80e5fe13a5307e6f1de8344c7e50e537d9962ce35ef6db5e642fae8": "public key of root-ec-p384.pem",
    "6754edab1e29affef4a05935adecbeb1a7b8b62397b31e39a61b5bfcaafd63af": "root-ed25519-2-pub.pem",
    "76bec178f180773db2b57d070e0473f9b55a3f5000b0628df1671ecac88b61a8": "root-ed25519-2.pem",
    "9905d076340830edac5c0adc23d1baac304bce5decf758edb3b1205275f531b2": "root-ed25519-unknown.pem",
    "2ce0d51ed445a5ae3f4a99b4ec56005ccbd59776d212f5993313acfcccf53a5c": "root-ed25519.pem",
    "30a63275926483504f14033c62f4967edfb72d0f51a4c84419824e5279b7bbeb": "root-rsa-2048.pem",
    "a14bcb1bf9bb821146ba32838217e476f5412621320534ffe490a1890c994660": "public key of root-rsa-2048.pem",
    "59941789b63b83e93e84a46b3c1ff0e945b0672ce44368564914181212f67497": "root-rsa-3072.pem",
    "159d8b7930769d887f3ff0b4e9ec176b82313663f2ef76dc24f5e964da1bc482": "public key of root-rsa-3072.pem",
}
KEY_OPTIONS = ("CONFIG_BOOT_SIGNATURE_KEY_FILE", "CONFIG_BOOT_ENCRYPTION_KEY_FILE")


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


def secondary_table(first_sector):
    """The 20 bytes of the secondary image table that names first_sector, a 512-byte sector number."""
    return SECONDARY_TABLE.pack(0, 0, SECONDARY_TAG, first_sector, 0)


def make_image(data, config=None, max_size=None, secondary_sector=None):
    """The device image for an eMMC boot area, made from a non-XIP Zephyr MCUboot binary.

    With secondary_sector, the bytes at 0x200 hold the secondary image table that names that sector
    as the first of the secondary copy; without it every byte before the IVT is zero.
    """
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
    if secondary_sector is not None:
        # Signing only appends, so a sector inside this unsigned image is inside the signed one too.
        if not size // SECTOR <= secondary_sector <= 0xFFFFFFFF:
            raise ImageError(f"the secondary image's first sector {secondary_sector} is not in "
                             f"[{size // SECTOR}, 0xffffffff]: the primary copy fills sectors 0 to "
                             f"{size // SECTOR - 1}")
        data[SECONDARY_TABLE_OFFSET:SECONDARY_TABLE_OFFSET + SECONDARY_TABLE.size] = secondary_table(secondary_sector)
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


def trailer_align(config):
    """BOOT_MAX_ALIGN that bootutil is compiled with for this .config.

    boot/zephyr/include/mcuboot_config/mcuboot_config.h at the pin defines MCUBOOT_BOOT_MAX_ALIGN
    only when CONFIG_MCUBOOT_BOOT_MAX_ALIGN is above 8, and bootutil_public.h uses 8 otherwise.
    """
    if MAX_ALIGN_OPTION not in config:
        return MIN_TRAILER_ALIGN
    return max(_int(config, MAX_ALIGN_OPTION), MIN_TRAILER_ALIGN)


def check_layout(mcuboot, app, image_size=None):
    """Problems of the RAM layout and the slot trailer alignment of an eMMC composition, read from
    the two .config files."""
    try:
        ram = (_int(mcuboot, "CONFIG_SRAM_BASE_ADDRESS"), _int(mcuboot, "CONFIG_SRAM_SIZE") * 1024)
        window = (_int(mcuboot, "CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START"),
                  _int(mcuboot, "CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE"))
        app_ram = (_int(app, "CONFIG_SRAM_BASE_ADDRESS"), _int(app, "CONFIG_SRAM_SIZE") * 1024)
        # An application that links bootutil writes the trailer that MCUboot reads: the offsets of
        # its fields and the magic depend on BOOT_MAX_ALIGN (boot/bootutil/src/bootutil_misc.h).
        aligns = None
        if app.get("CONFIG_MCUBOOT_BOOTUTIL_LIB") == "y":
            aligns = (trailer_align(mcuboot), trailer_align(app))
    except ImageError as error:
        return [str(error)]
    problems = find_overlaps({"the bootloader RAM": ram, "the executable window": window})
    problems += find_overlaps({"the bootloader RAM": ram, "the application RAM": app_ram})
    if not window[0] <= app_ram[0] < window[0] + window[1]:
        problems.append(f"the application RAM base {_hex(app_ram[0])} is outside the executable window "
                        f"[{_hex(window[0])}, {_hex(window[0] + window[1])})")
    if image_size is not None and image_size > ram[1]:
        problems.append(f"the image is {image_size} bytes, more than the bootloader RAM ({ram[1]} bytes)")
    if aligns is not None and aligns[0] != aligns[1]:
        problems.append(f"the application's slot trailer alignment is {aligns[1]}, the bootloader's {aligns[0]}: set "
                        f"{MAX_ALIGN_OPTION}={aligns[0]} in the application")
    return problems


def pem_digests(text):
    """SHA-256 of the DER of each PEM block in text, as hex strings."""
    digests, body = [], None
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("-----BEGIN "):
            body = []
        elif line.startswith("-----END ") and body is not None:
            try:
                digests.append(hashlib.sha256(base64.b64decode("".join(body), validate=True)).hexdigest())
            except binascii.Error:
                pass
            body = None
        elif body is not None and ":" not in line:
            body.append(line)
    return digests


def test_key_problems(config):
    """Why the bootloader of this .config trusts or holds a published MCUboot test key, if it does.

    Each key path of CONFIG_BOOT_SIGNATURE_KEY_FILE (a comma-separated list) and
    CONFIG_BOOT_ENCRYPTION_KEY_FILE is refused if its file name is one of the published key files,
    if it is relative (the tool cannot find the file MCUboot used), if it cannot be read, or if a
    PEM block in it is a published key.
    """
    published = {name for name in TEST_KEY_DIGESTS.values() if not name.startswith("public key of")}
    problems = []
    for option in KEY_OPTIONS:
        for path in (part.strip() for part in config.get(option, "").split(",")):
            if not path:
                continue
            if os.path.basename(path) in published:
                problems.append(f"{option} names {path}, a published MCUboot test key")
                continue
            if not os.path.isabs(path):
                problems.append(f"{option} names the relative path {path}; give an absolute path so that "
                                "the key can be checked")
                continue
            try:
                text = _read(path, "r")
            except (OSError, UnicodeDecodeError) as error:
                problems.append(f"{option}: cannot read {path} to check it ({error})")
                continue
            for digest in pem_digests(text):
                if digest in TEST_KEY_DIGESTS:
                    problems.append(f"{option} names {path}, which holds the published MCUboot test key "
                                    f"{TEST_KEY_DIGESTS[digest]}")
    return problems


def _signed_image_end(data):
    """The offset after the TLVs of an MCUboot image, read as bootutil_tlv_iter_begin reads it."""
    if len(data) < IMAGE_HEADER.size or IMAGE_HEADER.unpack_from(data)[0] != IMAGE_MAGIC:
        raise ImageError("no MCUboot image magic at offset 0: give the signed zephyr.signed.bin")
    _, _, header_size, protected_size, image_size, flags = IMAGE_HEADER.unpack_from(data)
    if not flags & IMAGE_F_RAM_LOAD:
        raise ImageError("the image is not signed for RAM load (no --load-addr); this trailer is the RAM-load layout")
    offset = header_size + image_size
    if protected_size:
        if offset + 4 > len(data):
            raise ImageError("the image ends before its protected TLV area")
        magic, total = struct.unpack_from("<HH", data, offset)
        if magic != TLV_PROT_INFO_MAGIC or total != protected_size:
            raise ImageError(f"the protected TLV area does not match the header's protected TLV size {protected_size}")
        offset += total
    if offset + 4 > len(data):
        raise ImageError("the image ends before its TLV area")
    magic, total = struct.unpack_from("<HH", data, offset)
    if magic != TLV_INFO_MAGIC:
        raise ImageError(f"no TLV information magic at offset {_hex(offset)}")
    end = offset + total
    if end > len(data):
        raise ImageError(f"the TLV area ends at {_hex(end)}, beyond the end of the file at {_hex(len(data))}")
    return end


def confirm_image(data, slot_size, max_align=SECTOR, erased_value=0xFF):
    """The slot image of a signed RAM-load image, padded to the slot, with a confirmed trailer.

    The layout is that of the pinned MCUboot (boot/bootutil/src/bootutil_misc.h): the magic in the
    last 16 bytes and image_ok at ALIGN_DOWN(slot - 16 - max_align, max_align). Every other byte
    after the image reads erased, so MCUboot writes copy_done at the first boot. The image must end
    at or before the swap information, the largest RAM-load image (bootutil_max_image_size).
    """
    if max_align < 8 or max_align > 0x8000 or max_align & (max_align - 1):
        raise ImageError(f"the alignment {max_align} is not a power of two from 8 to 32768")
    if slot_size <= 0 or slot_size % max_align:
        raise ImageError(f"the slot size {slot_size} is not a multiple of the alignment {max_align}")
    if not 0 <= erased_value <= 0xFF:
        raise ImageError(f"the erased value {erased_value} is not a byte")
    end = _signed_image_end(data)
    if len(data) > end:
        raise ImageError(f"the file has {len(data) - end} bytes after the TLV area; give the unpadded signed image")
    magic_off = slot_size - TRAILER_MAGIC_SIZE
    image_ok_off = (magic_off - max_align) // max_align * max_align
    swap_info_off = image_ok_off - 2 * max_align
    if end > swap_info_off:
        raise ImageError(f"the image ends at {_hex(end)}, inside the trailer that starts at {_hex(swap_info_off)}")
    image = bytearray(data) + bytes([erased_value]) * (slot_size - end)
    image[image_ok_off] = FLAG_SET
    magic = TRAILER_MAGIC_8 if max_align == 8 else struct.pack("<H", max_align) + TRAILER_MAGIC_TAIL
    image[magic_off:] = magic
    return bytes(image)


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
    make.add_argument("--allow-test-key", action="store_true",
                      help="CI only: accept a bootloader that trusts a published MCUboot test key")
    make.add_argument("--secondary-sector", type=lambda text: int(text, 0),
                      help="write the secondary image table at 0x200, naming this first 512-byte sector of the "
                           "secondary copy (see make_boot_partition_image.py)")
    layout = sub.add_parser("layout", help="check the RAM layout and the slot trailer alignment of the two images")
    layout.add_argument("--mcuboot-config", required=True)
    layout.add_argument("--app-config", required=True)
    layout.add_argument("--image", help="the eMMC image, to check that it fits the bootloader RAM")
    confirm = sub.add_parser("confirm", help="pad a signed RAM-load image to its slot with a confirmed trailer")
    confirm.add_argument("binary")
    confirm.add_argument("--slot-size", required=True, type=lambda text: int(text, 0), help="the slot size in bytes")
    confirm.add_argument("--max-align", type=lambda text: int(text, 0), default=SECTOR,
                         help="CONFIG_MCUBOOT_BOOT_MAX_ALIGN of the bootloader (default 512)")
    confirm.add_argument("--erased-value", type=lambda text: int(text, 0), default=0xFF,
                         help="what an erased byte of the slot reads as (default 0xff)")
    confirm.add_argument("-o", "--output", required=True)
    try:
        args = parser.parse_args(argv)
    except SystemExit as stop:
        return stop.code if isinstance(stop.code, int) else 2
    try:
        if args.command == "make":
            data = _read(args.binary)
            config = parse_config(_read(args.config, "r")) if args.config else None
        elif args.command == "confirm":
            data = _read(args.binary)
        else:
            mcuboot = parse_config(_read(args.mcuboot_config, "r"))
            app = parse_config(_read(args.app_config, "r"))
            image_size = len(_read(args.image)) if args.image else None
    except OSError as error:
        print(f"error: {error.filename}: {error.strerror}", file=sys.stderr)
        return 2
    if args.command == "confirm":
        try:
            image = confirm_image(data, args.slot_size, args.max_align, args.erased_value)
        except ImageError as error:
            print(f"confirmed slot image refused: {error}", file=sys.stderr)
            return 1
        with open(args.output, "wb") as stream:
            stream.write(image)
        print(f"{args.output}: {len(image)} bytes, confirmed trailer for an alignment of {args.max_align}")
        return 0
    if args.command == "make":
        if args.allow_test_key:
            print("warning: --allow-test-key: the published MCUboot test keys are accepted (CI only; never "
                  "program this image to a board)", file=sys.stderr)
            problems = []
        elif config is None:
            problems = ["no --config: the bootloader's signing key cannot be checked"]
        else:
            problems = test_key_problems(config)
        for problem in problems:
            print(f"eMMC boot image refused: {problem}", file=sys.stderr)
        if problems:
            print("Use your own key (-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=<absolute path>); only CI passes "
                  "--allow-test-key. See docs/boot-emmc-boot-path.md.", file=sys.stderr)
            return 1
        try:
            image = make_image(data, config=config, max_size=args.max_size, secondary_sector=args.secondary_sector)
        except ImageError as error:
            print(f"eMMC boot image refused: {error}", file=sys.stderr)
            return 1
        with open(args.output, "wb") as stream:
            stream.write(image)
        print(f"{args.output}: {len(image)} bytes, IVT at {_hex(IVT_OFFSET)}, boot data length {len(image)}")
        if args.secondary_sector is not None:
            print(f"secondary image table at {_hex(SECONDARY_TABLE_OFFSET)}: first sector {args.secondary_sector}")
        return 0
    problems = check_layout(mcuboot, app, image_size)
    for problem in problems:
        print(f"layout problem: {problem}", file=sys.stderr)
    if not problems:
        print("layout: the bootloader RAM, the executable window, the application RAM and the trailer alignment agree")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
