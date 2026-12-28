#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Verify the HAB signature of a signed image independently of the tool that signed it.

  hab_verify_image.py <signed image> --medium {nor,emmc} --srk-hash <64 hex digits> [--srk-index {0,1,2,3}]
                      [--unlock-srk-revocation]

A release step runs this on the HAB-signed first-stage image with the expected SRK hash and the SRK of the
table that the release signs with (default 0).
docs/boot-hab-signing.md (step 5) is the procedure. It uses no SPSDK and does not import or call the
signing tool: it reads the CSF itself and checks the signatures with the `cryptography` package. Three
small helpers come from the signing tool: _covered is an exact copy, and _header and _record are adapted
copies of its helpers of the same names (another exception class and wording; _header has a `where` parameter).

It passes only if all of these hold, in this order:
1. the IVT sits at the medium's offset, the boot data start is the address of file offset 0 (the self pointer
   minus that offset), and the csf pointer names a CSF header inside the file;
2. the CSF holds exactly the five commands of the signing step: Install SRK (SHA-256, slot 0), Install
   CSFK (slot 1 from slot 0), Authenticate CSF (slot 1), Install Key (an image slot from slot 0) and
   Authenticate Data (that slot, with blocks). With --unlock-srk-revocation it holds exactly one more, last:
   an Unlock of the OCOTP engine with the SRK-revocation feature alone and no UID;
3. the image signature covers the IVT, the boot data, the DCD and the entry address, and every byte
   from the IVT to the CSF that it does not cover is 0x00 or 0xFF fill;
4. the SHA-256 over the SHA-256 of each SRK table entry equals --srk-hash;
5. Install SRK selects the SRK that --srk-index names (default 0), and the table holds it;
6. the CSFK certificate and the IMG certificate are signed by that SRK, and every key is RSA of at
   least 2048 bits;
7. the CMS signature of the Authenticate CSF command verifies with the CSFK over the CSF header and
   commands, and the image signature verifies with the IMG key over its blocks (RFC 5652, section 5.4
   and 5.6: signed attributes, content type id-data, message digest SHA-256, RSA PKCS #1 v1.5). Each
   signature has only the fields that the signing step writes, names the certificate that verifies it, and is
   followed by nothing but fill in its record;
8. every byte from the CSF to the end of the file is a CSF command, part of one of the five records that the
   commands name, covered by the image signature, or 0x00 or 0xFF fill, and the commands and records do not
   overlap. So a file with a second copy behind the first, such as a boot-partition image, fails: check each
   copy on its own (make_boot_partition_image.py extract).

It fails closed: a missing or unreadable part of the CSF, or an unknown command, is a failure. Any Unlock
command in the CSF is a failure without --unlock-srk-revocation, and a missing one is a failure with it, so
neither a release image nor a revocation image passes as the other. It does not read the hash-algorithm bytes
of Install CSFK and Install Key, the engine and engine-configuration bytes of Authenticate Data or the CSF
header parameter byte, and does not require IMG slot 2, which the signing step writes; the CSF signature covers
those bytes. It does not check the boot data length, the plugin flag or the commands of the DCD.

A pass does not show that a boot ROM accepts the image: the ROM's own rules (certificate fields it reads, SRK
revocation, engine settings) are not public and are not checked, the bytes before the IVT are not signed by HAB
and not checked, any image signed with the expected SRK of the same key set passes (compare the SHA-256 to
identify the build), and no board ran the image.

Exit status: 0 pass, 1 fail, 2 a usage error, an unreadable file or a missing `cryptography` package.
`-h` prints the usage and exits 0 without verifying, so a wrapper must require the `PASS:` line.
Output: one line, `PASS: ...` on stdout or `FAIL: ...` on stderr.
"""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import sys

# The IVT offset of each boot medium, as zephyr/boot/hab_sign_image.py uses it.
MEDIA = {"nor": 0x1000, "emmc": 0x400}
# HAB tags, CSF command tags and field values as the open-source SPSDK 3.14.1 defines them (public
# source, read): spsdk/image/hab/hab_header.py (CSF 0xD4, CRT 0xD7, SIG 0xD8), hab_srk.py (RSA SRK
# entry 0xE1), constants.py (INS_KEY 0xBE, AUT_DAT 0xCA, SRK 0x03, X509 0x09, CMS 0xC5, SHA256 0x17),
# commands/cmd_install_key.py (flags CLR 0 and CSF 2; source index 0 or 2-5) and
# commands/cmd_auth_data.py (key index, format, engine, configuration, location, then the blocks).
IVT_TAG, CSF_TAG, CERT_TAG, SIG_TAG, SRK_RSA_TAG = 0xD1, 0xD4, 0xD7, 0xD8, 0xE1
INSTALL_KEY, AUTHENTICATE = 0xBE, 0xCA
# The Unlock command and the one form accepted here: header (tag, length, engine) and a 32-bit big-endian
# feature word, without a UID. From SPSDK 3.14.1 commands/cmd_unlock.py and constants.py, and the public source
# of the NXP Code Signing Tool (BSD-3-Clause; hab_types.h, csf_cmd_misc.c), both read. How a boot ROM acts on
# it is not verified.
UNLOCK, UNLOCK_SIZE = 0xB2, 8
ENGINE_OCOTP, FEATURE_SRK_REVOKE = 0x21, 0x00000002
FORMAT_SRK, FORMAT_X509, FORMAT_CMS, HASH_SHA256 = 0x03, 0x09, 0xC5, 0x17
FLAG_CLEAR, FLAG_CSF = 0x00, 0x02
SRK_SLOT, CSFK_SLOT, IMAGE_SLOTS = 0, 1, range(2, 6)
# The index that Install SRK may select in a HABv4 SRK table of up to four keys.
SRK_INDICES = (0, 1, 2, 3)
IVT_SIZE, BOOT_DATA_SIZE = 32, 12
FILL = (0x00, 0xFF)
MIN_RSA_BITS = 2048
# Object identifiers (DER content bytes) from RFC 5652 sections 3, 5.3 and 11 and RFC 8017 appendix A.
OID_SIGNED_DATA = bytes.fromhex("2a864886f70d010702")
OID_DATA = bytes.fromhex("2a864886f70d010701")
OID_CONTENT_TYPE = bytes.fromhex("2a864886f70d010903")
OID_MESSAGE_DIGEST = bytes.fromhex("2a864886f70d010904")
OID_SHA256 = bytes.fromhex("608648016503040201")
OIDS_RSA_PKCS1 = (bytes.fromhex("2a864886f70d010101"), bytes.fromhex("2a864886f70d01010b"))
COMMAND_NAMES = {INSTALL_KEY: "Install Key", AUTHENTICATE: "Authenticate Data", UNLOCK: "Unlock"}
RESIGN = "do not release this image; sign the unsigned image again with the release key set and rerun this check"
NO_UNLOCK = ("do not release this image; only a dedicated revocation image may carry an Unlock command "
             "(docs/boot-hab-signing.md)")
ONE_COPY = ("do not release this file; check one signed image at a time, as the signing step wrote it, and take the "
            "two copies out of a boot-partition image first (make_boot_partition_image.py extract)")


class Refused(Exception):
    """The image fails a check. The message says what failed; the action says what to do."""

    def __init__(self, message, action=RESIGN):
        super().__init__(message)
        self.action = action


class ToolMissing(Exception):
    """A dependency of this check is not installed."""


def _hex(value):
    return f"0x{value:x}"


# --- HAB records ----------------------------------------------------------------------------------

def _header(data, offset, what, where="offset"):
    """Tag, length and parameter of a HAB header (tag, big-endian 16-bit length, parameter)."""
    if offset < 0 or offset + 4 > len(data):
        raise Refused(f"{what} at {where} {_hex(offset)} runs beyond the file")
    tag, length, param = struct.unpack_from(">BHB", data, offset)
    if length < 4 or offset + length > len(data):
        raise Refused(f"{what} at {where} {_hex(offset)} declares {length} bytes, beyond the file")
    return tag, length, param


def _record(csf, location, tag, what):
    """The body of the HAB record at a CSF-relative location, which must carry the given tag."""
    found, length, _ = _header(csf, location, what, "CSF offset")
    if found != tag:
        raise Refused(f"{what} at CSF offset {_hex(location)} has tag {_hex(found)}, not {_hex(tag)}")
    return csf[location + 4:location + length]


def srk_entries(body):
    """The raw bytes of each entry of an SRK table body (the table record without its header)."""
    entries, offset = [], 0
    while offset < len(body):
        tag, length, _ = _header(body, offset, f"SRK table entry {len(entries)}")
        if tag != SRK_RSA_TAG:
            raise Refused(f"SRK table entry {len(entries)} has tag {_hex(tag)}; only RSA public keys are accepted")
        entries.append(body[offset:offset + length])
        offset += length
    if not 1 <= len(entries) <= 4:
        raise Refused(f"the SRK table holds {len(entries)} keys, not 1 to 4")
    return entries


def srk_table_hash(body):
    """The SRK hash that is fused: SHA-256 over the concatenated SHA-256 of each table entry, as SPSDK
    3.14.1 spsdk/image/hab/hab_srk.py SrkTable.export_fuses computes it."""
    return hashlib.sha256(b"".join(hashlib.sha256(entry).digest() for entry in srk_entries(body))).digest()


def srk_key_numbers(entry, index):
    """(modulus, exponent) of an RSA SRK entry: header, 3 reserved bytes, flag, two lengths, then both."""
    if len(entry) < 12:
        raise Refused(f"SRK {index} is too short")
    modulus_length, exponent_length = struct.unpack_from(">HH", entry, 8)
    if 12 + modulus_length + exponent_length != len(entry):
        raise Refused(f"SRK {index} declares a key of another length than its entry")
    modulus = int.from_bytes(entry[12:12 + modulus_length], "big")
    exponent = int.from_bytes(entry[12 + modulus_length:], "big")
    return modulus, exponent


# --- Image and CSF reading ------------------------------------------------------------------------

def check_unlock(csf, offset, size, engine, allowed):
    """An Unlock command is refused unless allowed, and then it must unlock SRK revocation and nothing else."""
    what = f"Unlock command at CSF offset {_hex(offset)}"
    if not allowed:
        raise Refused(f"an {what}: a release image carries none", NO_UNLOCK)
    if size != UNLOCK_SIZE:
        raise Refused(f"the {what} has length {size}, not {UNLOCK_SIZE}", NO_UNLOCK)
    if engine != ENGINE_OCOTP:
        raise Refused(f"the {what} unlocks engine {_hex(engine)}, not OCOTP ({_hex(ENGINE_OCOTP)})", NO_UNLOCK)
    features = struct.unpack_from(">I", csf, offset + 4)[0]
    if features != FEATURE_SRK_REVOKE:
        raise Refused(f"the {what} has the feature word {_hex(features)}, not SRK revocation alone "
                      f"({_hex(FEATURE_SRK_REVOKE)})", NO_UNLOCK)


def check_boot_data_start(data, start, pointer):
    """The boot data start must be the address of file offset 0 (the IVT self pointer minus the IVT offset).

    For SD and eMMC, the boot ROM loads the image to the boot data start
    (docs/evidence/boot-emmc/vendor-documents.md, R3), but this check finds the CSF and the signed blocks from the
    self pointer. With another start, an eMMC boot would put other bytes at the signed addresses than the ones
    checked here."""
    offset = pointer - start
    if not 0 <= offset <= len(data) - BOOT_DATA_SIZE:
        raise Refused(f"the boot data pointer {_hex(pointer)} lies outside the file")
    found = struct.unpack_from("<I", data, offset)[0]
    if found != start:
        raise Refused(f"the boot data start {_hex(found)} is not {_hex(start)}, the IVT self pointer minus the IVT "
                      "offset")


def read_image(data, medium, unlock_srk_revocation=False):
    """The IVT fields, the CSF offset and the parsed CSF commands of a signed device image. An Unlock command is
    refused unless unlock_srk_revocation is set (check_unlock)."""
    ivt_offset = MEDIA[medium]
    if len(data) < ivt_offset + IVT_SIZE or data[ivt_offset] != IVT_TAG:
        raise Refused(f"no IVT at file offset {_hex(ivt_offset)}: not a signed {medium} image",
                      "do not release this image until the check passes; check --medium and that the file is "
                      "the signed device image")
    entry, _, dcd, boot_data, self_ptr, csf_ptr, _ = struct.unpack_from("<7I", data, ivt_offset + 4)
    if csf_ptr == 0:
        raise Refused("no CSF: the csf pointer of the IVT is zero, so the image is not HAB-signed",
                      "do not release this image; release only the image that the signing step wrote")
    start = self_ptr - ivt_offset
    check_boot_data_start(data, start, boot_data)
    csf_offset = csf_ptr - start
    if not ivt_offset + IVT_SIZE <= csf_offset < len(data):
        raise Refused(f"the CSF pointer {_hex(csf_ptr)} lies outside the file")
    tag, length, _ = _header(data, csf_offset, "CSF header")
    if tag != CSF_TAG:
        raise Refused(f"no CSF header at offset {_hex(csf_offset)} (tag {_hex(tag)})")
    csf = data[csf_offset:]
    parsed, offset = [], 4
    while offset < length:
        command, size, flags = _header(csf[:length], offset, "CSF command")
        if command == UNLOCK:
            check_unlock(csf, offset, size, flags, unlock_srk_revocation)
            parsed.append({"tag": command, "blocks": [], "offset": offset})
            offset += size
            continue
        if command not in (INSTALL_KEY, AUTHENTICATE):
            accepted = ("Install Key, Authenticate Data and the SRK-revocation Unlock" if unlock_srk_revocation
                        else "Install Key and Authenticate Data")
            raise Refused(f"unexpected CSF command {_hex(command)} at CSF offset {_hex(offset)}; only {accepted} "
                          "are accepted")
        if size < 12 or (command == INSTALL_KEY and size != 12) or (command == AUTHENTICATE and (size - 12) % 8):
            raise Refused(f"CSF command {_hex(command)} at CSF offset {_hex(offset)} has length {size}")
        first, second, third, fourth, location = struct.unpack_from(">4BI", csf, offset + 4)
        blocks = [struct.unpack_from(">II", csf, offset + 12 + 8 * i) for i in range((size - 12) // 8)]
        parsed.append({"tag": command, "flags": flags, "fields": (first, second, third, fourth),
                       "location": location, "blocks": blocks, "offset": offset})
        offset += size
    return {"start": start, "self": self_ptr, "entry": entry, "dcd": dcd, "boot_data": boot_data,
            "csf_offset": csf_offset, "csf": csf, "signed_csf": bytes(csf[:length]), "commands": parsed}


def check_order(commands, unlock_srk_revocation=False):
    """Exactly the five commands of the signing step: Install SRK, Install CSFK, Authenticate CSF, Install Key,
    Authenticate Data. With unlock_srk_revocation, exactly one Unlock follows them."""
    tags = [command["tag"] for command in commands]
    if unlock_srk_revocation and UNLOCK not in tags:
        raise Refused("the CSF holds no Unlock command, so this is not a revocation image",
                      "do not release this image as one; check a release image without --unlock-srk-revocation")
    expected = [INSTALL_KEY, INSTALL_KEY, AUTHENTICATE, INSTALL_KEY, AUTHENTICATE]
    if tags != expected + ([UNLOCK] if unlock_srk_revocation else []):
        last = "Install Key, Authenticate Data and Unlock" if unlock_srk_revocation else \
            "Install Key and Authenticate Data"
        raise Refused(f"the CSF commands are not exactly Install SRK, Install CSFK, Authenticate CSF, {last} "
                      "in this order: found " + (", ".join(COMMAND_NAMES[tag] for tag in tags) or "none"))


def check_fields(commands):
    """The key slots, formats and flags of the five signing commands: the SRK into slot 0 with SHA-256, the CSFK into
    slot 1 from slot 0, the CSF signed with slot 1, the IMG key into slots 2 to 5 from slot 0 (an SRK-signed
    certificate), and the image signed with that slot over one or more blocks. Hash-algorithm, engine and
    engine-configuration bytes are not read."""
    srk, csfk, csf, img, image = commands
    fmt, hash_alg, _, target = srk["fields"]
    if fmt != FORMAT_SRK or srk["flags"] != FLAG_CLEAR or hash_alg != HASH_SHA256 or target != SRK_SLOT:
        raise Refused("the first CSF command is not an Install SRK with SHA-256 into key slot 0")
    fmt, _, source, target = csfk["fields"]
    if fmt != FORMAT_X509 or csfk["flags"] != FLAG_CSF or source != SRK_SLOT or target != CSFK_SLOT:
        raise Refused("the second CSF command is not an Install CSFK of an X.509 certificate into key slot 1 "
                      "from slot 0")
    check_authenticate(csf, CSFK_SLOT, blocks=False)
    fmt, _, source, target = img["fields"]
    if fmt != FORMAT_X509 or img["flags"] != FLAG_CLEAR or source != SRK_SLOT or target not in IMAGE_SLOTS:
        raise Refused(f"the Install Key at CSF offset {_hex(img['offset'])} does not install an X.509 IMG key into "
                      "slots 2 to 5 from slot 0, the SRK")
    check_authenticate(image, target, blocks=True)


def check_authenticate(command, slot, blocks):
    """An Authenticate Data command must be a CMS signature with the key in slot, with or without blocks."""
    key, fmt, _, _ = command["fields"]
    if command["flags"] != FLAG_CLEAR or fmt != FORMAT_CMS or key != slot or bool(command["blocks"]) != blocks:
        what = "an image Authenticate Data with blocks" if blocks else "an Authenticate CSF without blocks"
        raise Refused(f"the command at CSF offset {_hex(command['offset'])} is not {what}, a CMS signature with "
                      f"the key in slot {slot}")


def _covered(blocks, low, high):
    """Whether the address range [low, high) lies inside the union of the (address, length) blocks."""
    position = low
    for address, length in sorted(blocks):
        if address <= position < address + length:
            position = address + length
        if position >= high:
            return True
    return position >= high


def _image_blocks(image):
    """The (address, length) blocks of the image signature."""
    return image["commands"][4]["blocks"]


def _signed_map(data, image):
    """One byte per file byte: 1 where the image signature covers it. The blocks must lie inside the file."""
    covered = bytearray(len(data))
    for address, length in _image_blocks(image):
        offset = address - image["start"]
        covered[offset:offset + length] = b"\x01" * length
    return covered


def check_coverage(data, image, medium):
    """The image signature must cover the IVT, boot data, DCD and entry; other bytes up to the CSF are fill."""
    start, blocks = image["start"], _image_blocks(image)
    for address, length in blocks:
        if length == 0 or address < start or address - start + length > len(data):
            raise Refused(f"an image signature block [{_hex(address)}, {_hex(address + length)}) lies outside "
                          "the file")
    required = [("the IVT", image["self"], image["self"] + IVT_SIZE),
                ("the boot data", image["boot_data"], image["boot_data"] + BOOT_DATA_SIZE),
                ("the entry address", image["entry"], image["entry"] + 4)]
    if image["dcd"]:
        offset = image["dcd"] - start
        _, length, _ = _header(data, offset, "DCD")
        required.append(("the DCD", image["dcd"], image["dcd"] + length))
    for name, low, high in required:
        if not _covered(blocks, low, high):
            raise Refused(f"{name} [{_hex(low)}, {_hex(high)}) is not covered by the image signature")
    covered = _signed_map(data, image)
    for offset in range(MEDIA[medium], image["csf_offset"]):
        if not covered[offset] and data[offset] not in FILL:
            raise Refused(f"the byte at offset {_hex(offset)} is {_hex(data[offset])} and is not covered by the image "
                          "signature; only 0x00 or 0xFF fill may stay unsigned")


def check_after_csf(data, image):
    """From the CSF to the end of the file, every byte is a CSF command, part of a record that a command names,
    covered by the image signature, or fill, and the commands and records do not overlap. So this part of the
    file holds one image: the boot ROM can be told to start a second copy behind the first one
    (docs/boot-emmc-boot-path.md, "Secondary copy"), which no check here reads."""
    known, csf = _signed_map(data, image), image["csf_offset"]
    ranges = [(csf, len(image["signed_csf"]))]
    for command in image["commands"][:5]:
        record = csf + command["location"]
        ranges.append((record, _header(data, record, "CSF record")[1]))
    ranges.sort()
    for (offset, length), (following, _) in zip(ranges, ranges[1:]):
        if following < offset + length:
            raise Refused(f"the CSF record at offset {_hex(following)} overlaps the part of the CSF at "
                          f"[{_hex(offset)}, {_hex(offset + length)})")
    for offset, length in ranges:
        known[offset:offset + length] = b"\x01" * length
    for offset in range(csf, len(data)):
        if not known[offset] and data[offset] not in FILL:
            raise Refused(f"the byte at offset {_hex(offset)} is {_hex(data[offset])} and is neither signed nor part "
                          "of the CSF; only 0x00 or 0xFF fill may follow the CSF, up to the end of the file", ONE_COPY)


# --- DER and CMS ----------------------------------------------------------------------------------

def _der(data, offset, end=None):
    """(tag, start of the element, start of its content, end) of the DER element at offset."""
    end = len(data) if end is None else end
    if offset + 2 > end:
        raise Refused("a DER element runs beyond its record")
    tag, first, pos = data[offset], data[offset + 1], offset + 2
    if first < 0x80:
        length = first
    else:
        count = first & 0x7F
        if not 1 <= count <= 4 or pos + count > end:
            raise Refused("a DER length is malformed or indefinite")
        length = int.from_bytes(data[pos:pos + count], "big")
        pos += count
    if pos + length > end:
        raise Refused("a DER element runs beyond its record")
    return tag, offset, pos, pos + length


def _children(data, element):
    items, offset = [], element[2]
    while offset < element[3]:
        item = _der(data, offset, element[3])
        items.append(item)
        offset = item[3]
    return items


def _expect(item, tag, what):
    if item[0] != tag:
        raise Refused(f"{what}: DER tag {_hex(item[0])}, not {_hex(tag)}")
    return item


def _content(data, item):
    return bytes(data[item[2]:item[3]])


def _algorithm(data, item, what):
    """The OID of an AlgorithmIdentifier whose parameters are absent or NULL."""
    parts = _children(data, _expect(item, 0x30, what))
    null_or_absent = len(parts) == 1 or (len(parts) == 2 and data[parts[1][1]:parts[1][3]] == b"\x05\x00")
    if not parts or parts[0][0] != 0x06 or not null_or_absent:
        raise Refused(f"{what}: malformed algorithm identifier")
    return _content(data, parts[0])


def _is_version_1(data, item):
    return item[0] == 0x02 and _content(data, item) == b"\x01"


def parse_cms(der):
    """The signer identifier, the signed attributes (DER, with the SET OF tag), the message digest and the
    signature of a detached CMS SignedData with one RSA signer and SHA-256 (RFC 5652 sections 5.1 to 5.4).

    Only the fields that the signing step writes are accepted. No signature covers the optional ones
    (certificates, revocation lists, unsigned attributes), so a record could carry other data in them."""
    content_info = _expect(_der(der, 0), 0x30, "CMS content info")
    if any(byte not in FILL for byte in der[content_info[3]:]):
        raise Refused("there are bytes after the CMS signature in its record that are not 0x00 or 0xFF fill")
    outer = _children(der, content_info)
    if len(outer) != 2 or outer[0][0] != 0x06 or _content(der, outer[0]) != OID_SIGNED_DATA:
        raise Refused("the signature is not a CMS SignedData")
    explicit = _children(der, _expect(outer[1], 0xA0, "CMS content"))
    if len(explicit) != 1:
        raise Refused("the CMS content is malformed")
    signed = _children(der, _expect(explicit[0], 0x30, "SignedData"))
    if len(signed) != 4:
        raise Refused(f"the SignedData has {len(signed)} fields, not 4")
    if not _is_version_1(der, signed[0]):
        raise Refused("the SignedData version is not 1")
    digests = _children(der, _expect(signed[1], 0x31, "digest algorithms"))
    if len(digests) != 1 or _algorithm(der, digests[0], "digest algorithm") != OID_SHA256:
        raise Refused("the CMS digest algorithms are not SHA-256 alone")
    encapsulated = _children(der, _expect(signed[2], 0x30, "encapsulated content"))
    if not encapsulated or encapsulated[0][0] != 0x06 or _content(der, encapsulated[0]) != OID_DATA:
        raise Refused("the signed content type is not id-data")
    if len(encapsulated) != 1:
        raise Refused("the CMS signature carries its content; HAB signatures are detached")
    signers = _children(der, _expect(signed[3], 0x31, "signer infos"))
    if len(signers) != 1:
        raise Refused(f"the CMS signature has {len(signers)} signers, not one")
    info = _children(der, _expect(signers[0], 0x30, "signer info"))
    if len(info) != 6:
        raise Refused(f"the CMS signer has {len(info)} fields, not 6")
    if info[3][0] != 0xA0:
        raise Refused("the CMS signer has no signed attributes")
    if not _is_version_1(der, info[0]):
        raise Refused("the CMS signer version is not 1")
    if _algorithm(der, info[2], "digest algorithm") != OID_SHA256:
        raise Refused("the CMS digest algorithm is not SHA-256")
    if _algorithm(der, info[4], "signature algorithm") not in OIDS_RSA_PKCS1:
        raise Refused("the CMS signature algorithm is not RSA PKCS #1 v1.5")
    signature = _content(der, _expect(info[5], 0x04, "signature value"))
    attributes = {}
    for attribute in _children(der, info[3]):
        parts = _children(der, _expect(attribute, 0x30, "signed attribute"))
        if len(parts) != 2 or parts[0][0] != 0x06:
            raise Refused("a signed attribute is malformed")
        kind = _content(der, parts[0])
        values = _children(der, _expect(parts[1], 0x31, "attribute values"))
        if kind in attributes or len(values) != 1:
            raise Refused("a signed attribute appears twice or has more than one value")
        attributes[kind] = values[0]
    content_type, digest = attributes.get(OID_CONTENT_TYPE), attributes.get(OID_MESSAGE_DIGEST)
    if content_type is None or digest is None:
        raise Refused("the signed attributes lack the content type or the message digest")
    if content_type[0] != 0x06 or _content(der, content_type) != OID_DATA:
        raise Refused("the signed content type attribute is not id-data")
    digest = _content(der, _expect(digest, 0x04, "message digest"))
    # RFC 5652 section 5.4: the signature covers the DER of the attributes with the SET OF tag, not [0].
    signed_attributes = b"\x31" + bytes(der[info[3][1] + 1:info[3][3]])
    return {"signer": bytes(der[info[1][1]:info[1][3]]), "signed_attributes": signed_attributes, "digest": digest,
            "signature": signature}


def check_signer(cms, certificate, what):
    """The signer identifier must be the issuer and serial number of the certificate whose key checks the
    signature (RFC 5652 section 5.3), byte for byte, because no signature covers the identifier."""
    fields = _children(certificate, _expect(_der(certificate, 0), 0x30, "certificate"))
    tbs = _children(certificate, _expect(fields[0], 0x30, "certificate body")) if fields else []
    if tbs and tbs[0][0] == 0xA0:  # the optional version
        tbs = tbs[1:]
    if len(tbs) < 3:
        raise Refused(f"the {what} certificate has no issuer and serial number")
    serial, issuer = (bytes(certificate[item[1]:item[3]]) for item in (tbs[0], tbs[2]))
    signer = _der(cms["signer"], 0)
    if signer[0] != 0x30 or _content(cms["signer"], signer) != issuer + serial:
        raise Refused(f"the {what} signature names another signer than the certificate that verifies it")


# --- Signature checks ----------------------------------------------------------------------------

def _crypto():
    try:
        from cryptography import x509
        from cryptography.exceptions import InvalidSignature, UnsupportedAlgorithm
        from cryptography.hazmat.primitives import hashes
        from cryptography.hazmat.primitives.asymmetric import padding, rsa
    except ImportError as error:
        raise ToolMissing("the Python package `cryptography` is not installed; run this check with the Python of "
                          "the SPSDK environment (docs/boot-hab-signing.md, step 1)") from error
    return x509, InvalidSignature, UnsupportedAlgorithm, hashes, padding, rsa


def _rsa_key(key, what):
    rsa = _crypto()[5]
    if not isinstance(key, rsa.RSAPublicKey):
        raise Refused(f"{what} is not an RSA key")
    if key.key_size < MIN_RSA_BITS:
        raise Refused(f"{what} is RSA-{key.key_size}, under RSA-{MIN_RSA_BITS}")
    return key


def srk_public_key(entry, index):
    """The RSA public key of an SRK table entry, refused when the numbers are no valid RSA key."""
    rsa = _crypto()[5]
    modulus, exponent = srk_key_numbers(entry, index)
    try:
        key = rsa.RSAPublicNumbers(exponent, modulus).public_key()
    except ValueError as error:
        raise Refused(f"SRK {index} is not a valid RSA public key ({error})") from error
    return _rsa_key(key, f"SRK {index}")


def verify_certificate(der, issuer, what, issuer_name):
    """The public key of a DER certificate after checking its signature with the issuer's key."""
    x509, invalid, unsupported, hashes, padding, _ = _crypto()
    try:
        certificate = x509.load_der_x509_certificate(bytes(der))
        algorithm = certificate.signature_hash_algorithm
        parameters = certificate.signature_algorithm_parameters
        public_key = certificate.public_key()
    except (ValueError, TypeError, x509.InvalidVersion, unsupported) as error:
        raise Refused(f"the {what} certificate cannot be read ({error})") from error
    if not isinstance(algorithm, hashes.SHA256) or not isinstance(parameters, padding.PKCS1v15):
        raise Refused(f"the {what} certificate is not signed with SHA-256 and RSA PKCS #1 v1.5")
    try:
        issuer.verify(certificate.signature, certificate.tbs_certificate_bytes, padding.PKCS1v15(), hashes.SHA256())
    except invalid as error:
        raise Refused(f"the {what} certificate is not signed by {issuer_name}") from error
    return _rsa_key(public_key, f"the key of the {what} certificate")


def verify_cms(der, content, certificate, key, what):
    """Check a detached CMS signature over content with key, the key of certificate (RFC 5652 section 5.6)."""
    _, invalid, _, hashes, padding, _ = _crypto()
    cms = parse_cms(der)
    if cms["digest"] != hashlib.sha256(content).digest():
        raise Refused(f"the {what} signature does not verify: its message digest differs from the signed data")
    try:
        key.verify(cms["signature"], cms["signed_attributes"], padding.PKCS1v15(), hashes.SHA256())
    except invalid as error:
        raise Refused(f"the {what} signature does not verify with its key") from error
    check_signer(cms, certificate, what)


def verify(data, medium, srk_hash, srk_index=0, unlock_srk_revocation=False):
    """Check a signed device image whose Install SRK must select srk_index. With unlock_srk_revocation the image
    must be a revocation image: its CSF ends with the one Unlock that check_unlock accepts. Returns a one-line
    summary; raises Refused on the first failure."""
    image = read_image(data, medium, unlock_srk_revocation)
    check_order(image["commands"], unlock_srk_revocation)
    commands, csf = image["commands"][:5], image["csf"]
    check_fields(commands)
    check_coverage(data, image, medium)
    srk, csfk, authenticate_csf, install_img, authenticate_image = commands
    source = srk["fields"][2]
    entries_body = _record(csf, srk["location"], CERT_TAG, "SRK table")
    found = srk_table_hash(entries_body)
    if found != srk_hash:
        raise Refused(f"the SRK table hash {found.hex()} differs from the expected {srk_hash.hex()}: the image is "
                      "signed for another root of trust",
                      "do not release this image; sign it with the key set whose SRK hash the product fuses")
    entries = srk_entries(entries_body)
    if source >= len(entries):
        raise Refused(f"Install SRK selects SRK {source}, but the table holds {len(entries)}")
    if source != srk_index:
        raise Refused(f"Install SRK selects SRK {source}, not the expected SRK {srk_index}",
                      f"do not release this image; sign it with SRK {srk_index}, or pass the --srk-index that the "
                      "release plan names")
    srk_key = srk_public_key(entries[source], source)
    srk_name = f"SRK {source}"
    csfk_certificate = _record(csf, csfk["location"], CERT_TAG, "CSFK certificate")
    csfk_key = verify_certificate(csfk_certificate, srk_key, "CSFK", srk_name)
    verify_cms(_record(csf, authenticate_csf["location"], SIG_TAG, "CSF signature"), image["signed_csf"],
               csfk_certificate, csfk_key, "CSF")
    img_certificate = _record(csf, install_img["location"], CERT_TAG, "IMG certificate")
    img_key = verify_certificate(img_certificate, srk_key, "IMG", srk_name)
    signed = b"".join(data[address - image["start"]:address - image["start"] + length]
                      for address, length in authenticate_image["blocks"])
    verify_cms(_record(csf, authenticate_image["location"], SIG_TAG, "image signature"), signed,
               img_certificate, img_key, "image")
    check_after_csf(data, image)
    blocks = ", ".join(f"[{_hex(a)}, {_hex(a + n)})" for a, n in authenticate_image["blocks"])
    summary = (f"the SRK table hash matches, the CSFK and IMG certificates chain to {srk_name}, and the CSF "
               f"signature and the image signature over {blocks} verify")
    if unlock_srk_revocation:
        summary += "; the CSF unlocks SRK revocation, so this is a revocation image and not a release image"
    return summary


def _srk_hash(text):
    if not re.fullmatch(r"[0-9a-fA-F]{64}", text):
        raise argparse.ArgumentTypeError("give the SRK hash as 64 hexadecimal digits (SHA-256)")
    return bytes.fromhex(text)


def main(argv=None):
    parser = argparse.ArgumentParser(prog="hab_verify_image.py", description=__doc__.splitlines()[0],
                                     allow_abbrev=False)
    parser.add_argument("image", help="the HAB-signed device image, as the signing step wrote it")
    parser.add_argument("--medium", required=True, choices=sorted(MEDIA), help="the boot medium of the image")
    parser.add_argument("--srk-hash", required=True, type=_srk_hash,
                        help="the expected SRK hash, the value the product fuses, as 64 hexadecimal digits")
    parser.add_argument("--srk-index", type=int, choices=SRK_INDICES, default=0,
                        help="the SRK of the table that the image must select in Install SRK (default 0)")
    parser.add_argument("--unlock-srk-revocation", action="store_true",
                        help="require a dedicated revocation image: exactly one Unlock command, for SRK revocation "
                             "only; without this option any Unlock command fails")
    try:
        args = parser.parse_args(argv)
    except SystemExit as stop:
        return stop.code if isinstance(stop.code, int) else 2
    try:
        data = Path(args.image).read_bytes()
        summary = verify(data, args.medium, args.srk_hash, args.srk_index, args.unlock_srk_revocation)
    except OSError as error:
        print(f"error: {error.filename}: {error.strerror}", file=sys.stderr)
        return 2
    except ToolMissing as error:
        print(f"error: {error}", file=sys.stderr)
        return 2
    except Refused as error:
        print(f"FAIL: {args.image}: {error}; {error.action}", file=sys.stderr)
        return 1
    print(f"PASS: {args.image}: {summary}. This does not show that a boot ROM accepts the image.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
