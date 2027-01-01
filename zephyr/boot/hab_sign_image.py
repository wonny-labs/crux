#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""HAB-sign a Zephyr-built MCUboot image offline with a throwaway key set, and read the key sizes in its CSF.

  keys -o <folder> --key-size {2048,3072}
  sign <image> --medium {nor,emmc} --keys <folder> --key-size {2048,3072} -o <output> [--max-size <bytes>]
       [--srk-index {0,1,2,3}] [--srk-hash <64 hex digits>] [--csf-signer <signer>] [--img-signer <signer>]
       [--unlock-srk-revocation]
  inspect <signed> --medium {nor,emmc} --key-size {2048,3072} [--layout image|container]

docs/boot-hab-signing.md is the procedure. keys and sign call `nxpcrypto` and `nxpimage` of the SPSDK
version pinned in tests/target/hab-requirements.txt, which must be on PATH. inspect needs no SPSDK.

keys creates a throwaway HAB PKI tree (four SRKs, with CSF and IMG keys) and its SRK table in an empty
folder outside every Git work tree. It prints paths only, never key material.

sign takes the unsigned image as the build writes it: the NOR MCUboot zephyr.bin (FCB at 0, IVT at
0x1000), or the eMMC mcuboot.bootable.bin from make_emmc_boot_image.py (IVT at 0x400). It keeps the
bytes before the IVT, passes the image's DCD and the payload after the header area to `nxpimage hab
export`, and writes the prefix followed by the HAB container. It refuses an image that already has a
CSF, or whose header area holds bytes other than the IVT, boot data, DCD and fill, which signing would
drop. --srk-index (default 0) selects the SRK of the table that Install SRK names; the CSF and IMG keys
are the ones that SRK issued (CSF<N>_0 and IMG<N>_0). The SRK table, and so the SRK hash, is the same
for every index. It copies the key set into its private temporary work folder under fixed names,
checks and signs with those copies, and removes the folder on every exit. Before signing, `nxpcrypto key verify` must
confirm that the CSF key and the IMG key each match their certificate, because `nxpimage hab export`
signs with a mismatched pair without an error; a key that SPSDK cannot load is refused too. It then
checks the result in the order of the repository's HAB records: `nxpimage hab parse` for both media,
tests/target/check_hab_structure.py with the CSF and DCD declared, the key and signature sizes, and the
payload, DCD, entry and prefix against the input (a byte comparison, not a signature check). The output
must be outside every Git work tree, because the signed image holds certificates. An existing key
folder must have mode 700, and the CSF and IMG key files must hold a PEM private key.

Last, sign runs zephyr/boot/hab_verify_image.py on the signed image and writes it only if that check
passes: the SRK table hash, the SRK that --srk-index names, the certificate chain and both CMS
signatures. The expected SRK hash is --srk-hash, else the hash of the key set's own SRK table.
--csf-signer and --img-signer take an SPSDK signer string (`type=<provider>;<name>=<value>...`) of a
signature provider installed in the SPSDK environment in place of that role's key file; the key file
is then neither needed nor checked before signing, and --srk-hash is required. The provider must hold
the CSF or IMG key that the SRK of --srk-index issued. A signer string of the `file` types is refused:
key files come from --keys. So is one with quotes, backslashes, control characters or a name given
twice. A signer string shows in the process list, so it must hold no secret. Without the `cryptography`
package, sign stops before `nxpimage hab export`, so nothing signs an image that cannot be checked.

--unlock-srk-revocation adds one CSF command after the image signature: an Unlock of the OCOTP engine with
the SRK-revocation feature. It takes no value, so no other engine or feature can be asked for. It is for a
dedicated revocation image only, never for a release image (docs/boot-hab-signing.md); the check after
signing then requires exactly that command. Without the option the CSF holds no Unlock command.

inspect reads the CSF of a signed image: the SRK that Install SRK selects, the RSA size of each SRK in
the SRK table, of the CSFK and IMG certificates, the length of each CMS signature, and the address
ranges of the image signature. It fails when a size differs from --key-size.

inspect verifies no signature. Nothing here says what a boot ROM accepts. Records say "structure
verified offline", never "authenticated" or "secure".

Exit status: 0 done, 1 refused or inconsistent, 2 a usage error, an unreadable file, a missing tool or a
tool that did not finish in time. The standard library only, except the check after signing, which needs
the `cryptography` package of the SPSDK environment.
"""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

REPO = Path(__file__).resolve().parents[2]
REQUIREMENTS = REPO / "tests/target/hab-requirements.txt"
CHECKER = REPO / "tests/target/check_hab_structure.py"
VERIFIER = Path(__file__).resolve().parent / "hab_verify_image.py"
# An SPSDK signer string as spsdk/utils/service_provider.py (3.14.1) splits it: `;` between parameters,
# the first `=` between name and value, no quoting. Single and double quotes, backslashes and the C0 and
# C1 control characters are refused so that the string stays one YAML scalar; signer_string also refuses
# a name given twice, such as a second `type=`, so that no parameter has two values.
SIGNER = re.compile(r"""type=([A-Za-z0-9_.-]+)(?:;[A-Za-z_][A-Za-z0-9_]*=[^;"'\\\x00-\x1f\x7f-\x9f]*)*""")
# The SPSDK signature providers that sign with a key file (spsdk/crypto/signature_provider.py, 3.14.1).
FILE_SIGNER_TYPES = ("file", "interactive_file")
FAMILY = "mimxrt1060"
KEY_SIZES = (2048, 3072)
# A HABv4 SRK table holds up to four keys; Install SRK selects one by its index.
SRK_INDICES = (0, 1, 2, 3)
# The IVT offset and the size of the header area before the payload, as the SPSDK device data gives
# them for the boot device, and as the Zephyr boot header lays them out.
LAYOUTS = {
    "nor": {"ivt": 0x1000, "load": 0x2000, "device": "flexspi_nor"},
    "emmc": {"ivt": 0x400, "load": 0x1000, "device": "mmc"},
}
# HAB tags and CSF command values as the open-source SPSDK 3.13.0 defines them (public source, read):
# spsdk/image/hab/hab_header.py lines 35-39 (DCD, CSF, IVT, CRT, SIG), hab_srk.py line 78 (KEY_PUBLIC),
# constants.py line 58 (CMS) and lines 123-124 (INS_KEY, AUT_DAT). Not compared with the vendor manual.
IVT_TAG, DCD_TAG, CSF_TAG, CERT_TAG, SIG_TAG, SRK_ITEM_TAG = 0xD1, 0xD2, 0xD4, 0xD7, 0xD8, 0xE1
IVT_AND_BOOT_DATA = 0x2C
INSTALL_KEY, AUTHENTICATE = 0xBE, 0xCA
FORMAT_SRK, FORMAT_X509, FORMAT_CMS = 0x03, 0x09, 0xC5
TARGET_CSFK, TARGET_IMG = 1, 2
RSA_OID = bytes.fromhex("2a864886f70d010101")
SECTOR = 512
FILL = (0x00, 0xFF)
# Any PEM private-key header: the RFC 7468 PKCS #8 label, its encrypted form and the legacy RSA and EC
# labels. Written as a pattern so that no file under zephyr/boot holds the label text itself, which
# tests/build/test_boot_composition.py forbids there.
PEM_PRIVATE_KEY = re.compile(r"-----BEGIN [A-Z0-9 ]*PRIVATE\s+KEY-----")
# The names of the key set's copies in the work folder. The SPSDK config names only these, so no part
# of the --keys path reaches its YAML or its `type=file;file_path=...` signer string.
SRK_TABLE, CSFK_CERT, CSF_KEY, IMG_CERT, IMG_KEY = (
    "srk_table.bin", "csfk_cert.pem", "csf_key.pem", "img_cert.pem", "img_key.pem")
# `nxpcrypto key verify` exits 1 when the keys are no pair (SPSDKAppError) and 2 or 3 when it could not
# load or compare them (spsdk/apps/utils/utils.py catch_spsdk_error, SPSDK 3.14.1).
KEYS_DIFFER = 1


class SigningError(Exception):
    """The image, its CSF or the key set breaks a rule of this signing step."""


def _hex(value):
    return f"0x{value:x}"


def _header(data, offset, what):
    """Tag, length and parameter of a HAB header (tag, big-endian 16-bit length, parameter)."""
    if offset < 0 or offset + 4 > len(data):
        raise SigningError(f"{what} at offset {_hex(offset)} runs beyond the data")
    tag, length, param = struct.unpack_from(">BHB", data, offset)
    if length < 4 or offset + length > len(data):
        raise SigningError(f"{what} at offset {_hex(offset)} declares {length} bytes, beyond the data")
    return tag, length, param


def _record(region, offset, tag, what):
    found, length, _ = _header(region, offset, what)
    if found != tag:
        raise SigningError(f"{what} at CSF offset {_hex(offset)} has tag {_hex(found)}, not {_hex(tag)}")
    return region[offset + 4:offset + length]


def _der(data, offset):
    """(tag, content start, content end) of the DER element at offset."""
    if offset + 2 > len(data):
        raise SigningError("a DER element runs beyond its record")
    tag, first, pos = data[offset], data[offset + 1], offset + 2
    if first < 0x80:
        length = first
    else:
        count = first & 0x7F
        if not 1 <= count <= 4 or pos + count > len(data):
            raise SigningError("a DER length is malformed")
        length = int.from_bytes(data[pos:pos + count], "big")
        pos += count
    if pos + length > len(data):
        raise SigningError("a DER element runs beyond its record")
    return tag, pos, pos + length


def _children(data, start, end):
    items, offset = [], start
    while offset < end:
        item = _der(data[:end], offset)
        items.append(item)
        offset = item[2]
    return items


def _expect(item, tag, what):
    if item[0] != tag:
        raise SigningError(f"{what}: DER tag {_hex(item[0])}, not {_hex(tag)}")
    return item


def certificate_bits(der):
    """The RSA modulus size in bits of the subject public key of an X.509 certificate in DER."""
    cert = _expect(_der(der, 0), 0x30, "certificate")
    parts = _children(der, cert[1], cert[2])
    if not parts:
        raise SigningError("certificate: empty")
    tbs = _expect(parts[0], 0x30, "certificate body")
    fields = _children(der, tbs[1], tbs[2])
    if fields and fields[0][0] == 0xA0:
        fields = fields[1:]
    if len(fields) < 6:
        raise SigningError("certificate: no subject public key")
    spki = _children(der, *_expect(fields[5], 0x30, "subject public key")[1:])
    if len(spki) != 2:
        raise SigningError("certificate: malformed subject public key")
    algorithm = _children(der, *_expect(spki[0], 0x30, "key algorithm")[1:])
    if not algorithm or der[algorithm[0][1]:algorithm[0][2]] != RSA_OID:
        raise SigningError("certificate: the subject public key is not RSA")
    bits = _expect(spki[1], 0x03, "public key")
    if bits[2] - bits[1] < 2 or der[bits[1]] != 0:
        raise SigningError("certificate: malformed public key bits")
    key = _expect(_der(der, bits[1] + 1), 0x30, "RSA public key")
    numbers = _children(der, key[1], key[2])
    if not numbers:
        raise SigningError("certificate: no RSA modulus")
    modulus = _expect(numbers[0], 0x02, "RSA modulus")
    return int.from_bytes(der[modulus[1]:modulus[2]], "big").bit_length()


def signature_bytes(der):
    """The length of the signature of the first signer of a CMS SignedData in DER."""
    info = _children(der, *_expect(_der(der, 0), 0x30, "CMS content")[1:])
    if len(info) != 2:
        raise SigningError("CMS: not a SignedData content")
    explicit = _expect(info[1], 0xA0, "CMS content")
    signed = _children(der, *_expect(_der(der, explicit[1]), 0x30, "SignedData")[1:])
    if not signed:
        raise SigningError("CMS: empty SignedData")
    signers = _children(der, *_expect(signed[-1], 0x31, "signer infos")[1:])
    if not signers:
        raise SigningError("CMS: no signer")
    for item in _children(der, *_expect(signers[0], 0x30, "signer info")[1:]):
        if item[0] == 0x04:
            return item[2] - item[1]
    raise SigningError("CMS: the signer has no signature")


def srk_bits(table):
    """The RSA modulus size in bits of each key of a HAB SRK table (its body, after the table header)."""
    sizes, offset = [], 0
    while offset < len(table):
        tag, length, _ = _header(table, offset, "SRK table entry")
        if tag != SRK_ITEM_TAG:
            raise SigningError(f"SRK table entry {len(sizes)} has tag {_hex(tag)}; only RSA public keys are read")
        if length < 12:
            raise SigningError(f"SRK table entry {len(sizes)} is too short")
        modulus_length, exponent_length = struct.unpack_from(">HH", table, offset + 8)
        if 12 + modulus_length + exponent_length > length:
            raise SigningError(f"SRK table entry {len(sizes)} is shorter than its key")
        sizes.append(int.from_bytes(table[offset + 12:offset + 12 + modulus_length], "big").bit_length())
        offset += length
    if not sizes:
        raise SigningError("the SRK table holds no key")
    return sizes


def srk_table_file_bits(data):
    """The key sizes of an SRK table file as `nxpcrypto rot export` writes it."""
    tag, length, _ = _header(data, 0, "SRK table")
    if tag != CERT_TAG:
        raise SigningError(f"the SRK table has tag {_hex(tag)}, not {_hex(CERT_TAG)}")
    return srk_bits(data[4:length])


def _ivt(data, medium, layout):
    """The IVT words, the image start address and a function from address to file offset."""
    if medium not in LAYOUTS:
        raise SigningError(f"unknown medium {medium!r}")
    ivt_offset = LAYOUTS[medium]["ivt"]
    at = ivt_offset if layout == "image" else 0
    if len(data) < at + 32 or data[at] != IVT_TAG or data[at + 1:at + 3] != b"\x00\x20":
        raise SigningError(f"no IVT at file offset {_hex(at)}: not a {medium} image in the {layout} layout")
    entry, _, dcd, boot_data, self_ptr, csf, _ = struct.unpack_from("<7I", data, at + 4)
    start = self_ptr - ivt_offset
    base = start if layout == "image" else self_ptr
    return {"entry": entry, "dcd": dcd, "boot_data": boot_data, "self": self_ptr, "csf": csf, "start": start,
            "offset": lambda address: address - base}


def read_csf(data, medium, layout="image"):
    """The key sizes, signature lengths and image signature blocks in the CSF of a signed image."""
    ivt = _ivt(data, medium, layout)
    if ivt["csf"] == 0:
        raise SigningError("no CSF: the csf pointer of the IVT is zero")
    at = ivt["offset"](ivt["csf"])
    tag, length, _ = _header(data, at, "CSF header")
    if tag != CSF_TAG:
        raise SigningError(f"no CSF header at offset {_hex(at)} (tag {_hex(tag)})")
    region = data[at:]
    report = {"srk_bits": [], "srk_index": None, "csfk_bits": None, "img_bits": None, "signature_bytes": [],
              "blocks": [], "commands": []}
    offset = 4
    while offset < length:
        command, size, _ = _header(region[:length], offset, "CSF command")
        report["commands"].append(_hex(command))
        if command in (INSTALL_KEY, AUTHENTICATE):
            if size < 12:
                raise SigningError(f"CSF command {_hex(command)} at offset {_hex(offset)} is too short")
            first, second, source, target, location = struct.unpack_from(">4BI", region, offset + 4)
            if command == INSTALL_KEY and first == FORMAT_SRK:
                report["srk_bits"] = srk_bits(_record(region, location, CERT_TAG, "SRK table"))
                report["srk_index"] = source
            elif command == INSTALL_KEY and first == FORMAT_X509:
                bits = certificate_bits(_record(region, location, CERT_TAG, "certificate"))
                if target == TARGET_CSFK:
                    report["csfk_bits"] = bits
                elif target == TARGET_IMG:
                    report["img_bits"] = bits
            elif command == INSTALL_KEY:
                raise SigningError(f"an Install Key command uses format {_hex(first)}; only SRK and X.509 are read")
            elif second != FORMAT_CMS:
                raise SigningError(f"an Authenticate command uses signature format {_hex(second)}, not CMS")
            else:
                report["signature_bytes"].append(signature_bytes(_record(region, location, SIG_TAG, "signature")))
                if size > 12:
                    report["blocks"] = [struct.unpack_from(">II", region, offset + 12 + 8 * i)
                                        for i in range((size - 12) // 8)]
        offset += size
    missing = [name for name, value in (("an SRK table", report["srk_bits"]), ("a CSFK certificate",
               report["csfk_bits"]), ("an IMG certificate", report["img_bits"]),
               ("two signatures", len(report["signature_bytes"]) >= 2), ("image blocks", report["blocks"]))
               if not value]
    if missing:
        raise SigningError("the CSF lacks " + ", ".join(missing))
    return report


def key_size_problems(report, key_size):
    """Sentences for each key or signature in a read_csf report whose size is not key_size."""
    problems = []
    for index, bits in enumerate(report["srk_bits"]):
        if bits != key_size:
            problems.append(f"SRK {index} is RSA-{bits}, not RSA-{key_size}")
    for name in ("csfk", "img"):
        bits = report[f"{name}_bits"]
        if bits != key_size:
            problems.append(f"the {name.upper()} certificate holds an RSA-{bits} key, not RSA-{key_size}")
    for index, length in enumerate(report["signature_bytes"]):
        if length != key_size // 8:
            problems.append(f"signature {index} is {length} bytes, not {key_size // 8} (RSA-{key_size})")
    return problems


def split_image(data, medium):
    """The prefix, start, entry, DCD and payload of an unsigned Zephyr image, for signing."""
    layout = LAYOUTS[medium]
    ivt_offset, load = layout["ivt"], layout["load"]
    if len(data) <= load:
        raise SigningError(f"the image is {len(data)} bytes, not longer than its {_hex(load)}-byte header area")
    if data[ivt_offset] != IVT_TAG or data[ivt_offset + 1:ivt_offset + 3] != b"\x00\x20":
        raise SigningError(f"no IVT at {_hex(ivt_offset)}: not a {medium} image")
    entry, _, dcd, boot_data, self_ptr, csf, _ = struct.unpack_from("<7I", data, ivt_offset + 4)
    if csf:
        raise SigningError(f"the image already carries a CSF pointer {_hex(csf)}; sign the unsigned image")
    start = self_ptr - ivt_offset
    bd_start, _, plugin = struct.unpack_from("<III", data, ivt_offset + 0x20)
    if boot_data != self_ptr + 0x20 or bd_start != start:
        raise SigningError(f"the self pointer {_hex(self_ptr)}, the boot data pointer {_hex(boot_data)} and the "
                           f"boot data start {_hex(bd_start)} disagree")
    if plugin:
        raise SigningError("the boot data plugin flag is set")
    if not start + load <= entry < start + len(data):
        raise SigningError(f"the entry {_hex(entry)} is not in the payload [{_hex(start + load)}, "
                           f"{_hex(start + len(data))})")
    used = [(ivt_offset, ivt_offset + IVT_AND_BOOT_DATA)]
    dcd_bytes = b""
    if dcd:
        offset = dcd - start
        if not ivt_offset + IVT_AND_BOOT_DATA <= offset <= load - 4 or data[offset] != DCD_TAG:
            raise SigningError(f"no DCD at the dcd pointer {_hex(dcd)} inside the header area")
        length = struct.unpack_from(">H", data, offset + 1)[0]
        if length < 4 or offset + length > load:
            raise SigningError(f"the DCD at offset {_hex(offset)} declares {length} bytes, beyond the header area")
        dcd_bytes = bytes(data[offset:offset + length])
        used.append((offset, offset + length))
    for index in range(ivt_offset, load):
        if data[index] not in FILL and not any(low <= index < high for low, high in used):
            raise SigningError(f"the byte at {_hex(index)} in the header area is {_hex(data[index])}; it would be "
                               "lost, because signing keeps only the IVT, the boot data and the DCD of that area")
    return {"start": start, "entry": entry, "dcd": dcd_bytes, "payload": bytes(data[load:]),
            "prefix": bytes(data[:ivt_offset])}


def git_work_tree(path):
    """The top folder of the Git work tree that holds path (which need not exist), or None."""
    for folder in [Path(path).resolve(), *Path(path).resolve().parents]:
        if (folder / ".git").exists():
            return folder
    return None


def _pinned_version():
    for line in REQUIREMENTS.read_text().splitlines():
        if line.strip().startswith("spsdk=="):
            return line.split("==", 1)[1].strip()
    raise SigningError(f"no spsdk pin in {REQUIREMENTS}")


def _tool(name):
    path = shutil.which(name)
    if not path:
        raise FileNotFoundError(f"{name} is not on PATH; install SPSDK as tests/target/hab-requirements.txt says")
    code, out = _run([path, "--version"])
    pinned = _pinned_version()
    if code or not version_matches(out, pinned):
        raise FileNotFoundError(f"{name} is not SPSDK {pinned}: {out.strip()[:120]}")
    return path


def version_matches(output, pinned):
    """Whether `<tool> --version` output (`nxpimage, version 3.13.0`) names exactly the pinned version."""
    found = re.search(r"\bversion\s+(\S+)\s*$", output.strip())
    return found is not None and found.group(1) == pinned


def _run(argv, cwd=None):
    result = subprocess.run(argv, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=600)
    output = result.stdout
    if PEM_PRIVATE_KEY.search(output):  # never let key material reach a log
        output = "[output withheld: it contained private key material]"
    return result.returncode, output


def _covered(blocks, low, high):
    """Whether the address range [low, high) lies inside the union of the (address, length) blocks."""
    position = low
    for address, length in sorted(blocks):
        if address <= position < address + length:
            position = address + length
        if position >= high:
            return True
    return position >= high


def make_config(parts, medium, has_dcd, srk_index=0, signers=None, unlock_srk_revocation=False):
    """The `nxpimage hab export` config. It names the key set's copies in the work folder only, and the
    signer strings in signers ({"csf": ..., "img": ...}) in place of the key file copy of that role.
    srk_index is the SRK of the table that Install SRK selects; the CSF and IMG copies and signers must
    be the keys that this SRK issued. unlock_srk_revocation adds the Unlock command of a revocation image."""
    signers = signers or {}
    csf_signer = json.dumps(signers["csf"]) if "csf" in signers else f"type=file;file_path={CSF_KEY}"
    img_signer = json.dumps(signers["img"]) if "img" in signers else f"type=file;file_path={IMG_KEY}"
    layout = LAYOUTS[medium]
    lines = [
        "options:",
        "  flags: 8",
        f"  startAddress: {_hex(parts['start'])}",
        f"  ivtOffset: {_hex(layout['ivt'])}",
        f"  initialLoadSize: {_hex(layout['load'])}",
        f"  entryPointAddress: {_hex(parts['entry'])}",
        f"  family: {FAMILY}",
        "  signatureTimestamp: 01/01/2026 00:00:00",
    ]
    if has_dcd:
        lines.append("  DCDFilePath: dcd.bin")
    lines += [
        "inputImageFile: payload.bin",
        "output_format: bin",
        "sections:",
        "  - Header:",
        "      Header_Version: '4.2'",
        "      Header_HashAlgorithm: sha256",
        "      Header_Engine: ANY",
        "      Header_EngineConfiguration: 0",
        "      Header_CertificateFormat: x509",
        "      Header_SignatureFormat: CMS",
        "  - InstallSRK:",
        f"      InstallSRK_Table: {SRK_TABLE}",
        f"      InstallSRK_SourceIndex: {srk_index}",
        "  - InstallCSFK:",
        f"      InstallCSFK_File: {CSFK_CERT}",
        "      InstallCSFK_CertificateFormat: x509",
        "  - AuthenticateCSF:",
        "      AuthenticateCSF_EngineConfiguration: 0",
        "      AuthenticateCSF_CertificateFormat: x509",
        "      AuthenticateCSF_SignatureFormat: CMS",
        f"      Signer: {csf_signer}",
        "  - InstallKey:",
        f"      InstallKey_File: {IMG_CERT}",
        "      InstallKey_VerificationIndex: 0",
        "      InstallKey_TargetIndex: 2",
        "  - AuthenticateData:",
        "      AuthenticateData_VerificationIndex: 2",
        "      AuthenticateData_Engine: ANY",
        "      AuthenticateData_EngineConfiguration: 0",
        f"      Signer: {img_signer}",
    ]
    if unlock_srk_revocation:
        # Last, as in SPSDK 3.14.1 tests/nxpimage/data/hab/export/rt1040_srk_revoke_command/config.yaml; its
        # sch_hab.yaml allows Unlock after Authenticate CSF. The names are EngineEnum.OCOTP (constants.py) and
        # UnlockOCOTPFeaturesEnum.SRK_REVOKE (commands/cmd_unlock.py), which needs no UID.
        lines += ["  - Unlock:", "      Unlock_Engine: OCOTP", "      Unlock_Features: SRK REVOKE"]
    return "\n".join(lines) + "\n"


def _load(name, path):
    """Import a file as a module without writing __pycache__ beside it: test_boot_composition.py reads
    every file under zephyr/boot as UTF-8."""
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


def _load_checker():
    return _load("check_hab_structure_for_signing", CHECKER)


def _load_verifier():
    return _load("hab_verify_image_for_signing", VERIFIER)


def independent_check(device, medium, srk_hash, srk_index=0, unlock_srk_revocation=False):
    """None when zephyr/boot/hab_verify_image.py passes the signed device image for srk_hash and the SRK
    srk_index, else why not. It requires the Unlock command of a revocation image when unlock_srk_revocation is
    set and refuses any Unlock otherwise. A missing `cryptography` package raises FileNotFoundError, a missing
    tool."""
    verifier = _load_verifier()
    try:
        verifier.verify(device, medium, srk_hash, srk_index, unlock_srk_revocation)
    except verifier.Refused as error:
        return str(error)
    except verifier.ToolMissing as error:
        raise FileNotFoundError(str(error)) from error
    return None


def require_cryptography():
    """Raise FileNotFoundError, a missing tool, when the check after signing cannot import `cryptography`.
    The sign command calls it before `nxpimage hab export`, so that no key or signing service signs an
    image that could not be checked."""
    verifier = _load_verifier()
    try:
        verifier._crypto()
    except verifier.ToolMissing as error:
        raise FileNotFoundError(str(error)) from error


def signer_string(text):
    """An SPSDK signer string of a signature provider, for --csf-signer and --img-signer."""
    found = SIGNER.fullmatch(text)
    if not found:
        raise argparse.ArgumentTypeError("give an SPSDK signer string `type=<provider>;<name>=<value>...` without "
                                         "quotes, backslashes or control characters")
    names = [part.split("=", 1)[0] for part in text.split(";")]
    repeated = sorted({name for name in names if names.count(name) > 1})
    if repeated:
        raise argparse.ArgumentTypeError(f"the signer string names {', '.join(repeated)} more than once")
    if found.group(1) in FILE_SIGNER_TYPES:
        raise argparse.ArgumentTypeError(f"type={found.group(1)} signs with a key file; give key files with --keys")
    return text


def srk_hash_value(text):
    if not re.fullmatch(r"[0-9a-fA-F]{64}", text):
        raise argparse.ArgumentTypeError("give the SRK hash as 64 hexadecimal digits (SHA-256)")
    return bytes.fromhex(text)


def verify_signed(device, parts, medium, key_size, srk_index=0):
    """Problems of a signed device image against its unsigned parts: structure, key sizes, the SRK that
    Install SRK selects, and content."""
    layout = LAYOUTS[medium]
    ivt_offset, load = layout["ivt"], layout["load"]
    problems = []
    report = _load_checker().check_hab_structure(device, medium, "present",
                                                  dcd="present" if parts["dcd"] else "absent", layout="image")
    if not report["ok"]:
        failed = [f"{c['name']}: {c['detail']}" for c in report["checks"] if c["status"] == "fail"]
        problems.append(f"the structure checker reports {report['verdict']}: " + "; ".join(failed))
        return problems
    try:
        csf = read_csf(device, medium, "image")
    except SigningError as error:
        return problems + [f"the CSF cannot be read: {error}"]
    problems += key_size_problems(csf, key_size)
    if csf["srk_index"] != srk_index:
        problems.append(f"Install SRK selects SRK {csf['srk_index']}, not SRK {srk_index}")
    ivt = _ivt(device, medium, "image")
    if device[:ivt_offset] != parts["prefix"]:
        problems.append("the bytes before the IVT differ from the input")
    payload = parts["payload"]
    if device[load:load + len(payload)] != payload:
        problems.append("the payload differs from the input")
    if ivt["start"] != parts["start"] or ivt["entry"] != parts["entry"]:
        problems.append("the start or entry address differs from the input")
    if parts["dcd"]:
        offset = ivt["dcd"] - ivt["start"]
        if device[offset:offset + len(parts["dcd"])] != parts["dcd"]:
            problems.append("the DCD differs from the input")
    regions = [("the IVT and boot data", ivt["self"], ivt["self"] + IVT_AND_BOOT_DATA),
               ("the payload", parts["start"] + load, parts["start"] + load + len(payload))]
    if parts["dcd"]:
        regions.append(("the DCD", ivt["dcd"], ivt["dcd"] + len(parts["dcd"])))
    for name, low, high in regions:
        if not _covered(csf["blocks"], low, high):
            problems.append(f"the image signature blocks do not cover {name} [{_hex(low)}, {_hex(high)})")
    length = struct.unpack_from("<I", device, ivt_offset + 0x24)[0]
    if length != len(device):
        problems.append(f"the boot data length {length} differs from the image size {len(device)}")
    if medium == "emmc" and len(device) % SECTOR:
        problems.append(f"the eMMC image is {len(device)} bytes, not a multiple of {SECTOR}")
    return problems


def _refuse_in_work_tree(path, what):
    tree = git_work_tree(path)
    if tree is not None:
        print(f"refused: {what} {path} is inside the Git work tree {tree}; keep it outside every repository",
              file=sys.stderr)
        return True
    return False


def command_keys(args):
    output = Path(args.output).resolve()
    if _refuse_in_work_tree(output, "the key folder"):
        return 1
    if output.exists() and (not output.is_dir() or any(output.iterdir())):
        print(f"refused: {output} exists and is not an empty folder", file=sys.stderr)
        return 1
    if output.exists() and output.stat().st_mode & 0o777 != 0o700:
        print(f"refused: {output} has mode {output.stat().st_mode & 0o777:03o}; a key folder must be 700 "
              f"(chmod 700 it, or name a folder that does not exist yet)", file=sys.stderr)
        return 1
    nxpcrypto = _tool("nxpcrypto")
    output.mkdir(mode=0o700, parents=True, exist_ok=True)
    name = f"rsa{args.key_size}"
    code, out = _run([nxpcrypto, "pki-tree", "hab", "-k", name, "-o", str(output), "-ca", "-e", "pem"])
    if code:
        print(f"key creation failed:\n{out[-1500:]}", file=sys.stderr)
        return 1
    certificates = sorted((output / "crts").glob(f"SRK*_{name}_ca_cert.pem"))
    if len(certificates) != 4:
        print(f"key creation wrote {len(certificates)} SRK certificates, not 4", file=sys.stderr)
        return 1
    table = output / "srk_table.bin"
    argv = [nxpcrypto, "rot", "export", "-f", FAMILY, "-o", str(table)]
    for certificate in certificates:
        argv += ["-k", str(certificate)]
    code, out = _run(argv)
    if code or not table.is_file():
        print(f"SRK table export failed:\n{out[-1500:]}", file=sys.stderr)
        return 1
    sizes = srk_table_file_bits(table.read_bytes())
    if sizes != [args.key_size] * 4:
        print(f"the SRK table holds keys of {sizes} bits, not four of {args.key_size}", file=sys.stderr)
        return 1
    print(f"{output}: throwaway RSA-{args.key_size} HAB key set (four SRKs and their SRK table). "
          "Never commit it, never program it, and delete the folder when the task ends.")
    return 0


def _copy_private(source, target):
    """Copy source to the new file target, created with mode 600 so that no copy of a key is wider."""
    descriptor = os.open(target, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(descriptor, "wb") as stream:
        stream.write(source.read_bytes())


def first_error(output):
    """The first line of tool output that names an error, else its first line that is not a warning."""
    lines = [line.strip() for line in output.splitlines() if line.strip()]
    found = [line for line in lines if "Error" in line] or [line for line in lines if not line.startswith("WARNING")]
    return (found or ["no output"])[0][:200]


def _sign_copies(work, image, args, shown):
    """Check the key set's copies in work, sign with them, and return (device image, parts), or None
    after printing why it refused. `shown` maps each copy's name to its path in the key folder. A role
    with a signer string in args has no key copy, and its key is not checked before signing."""
    signers = _signers(args)
    pairs = [(key, certificate) for role, key, certificate in (("csf", CSF_KEY, CSFK_CERT), ("img", IMG_KEY, IMG_CERT))
             if role not in signers]
    # The key files are read only to see a PEM private-key header; their text is never printed.
    unreadable = [shown[key] for key, _ in pairs
                  if not PEM_PRIVATE_KEY.search((work / key).read_text(errors="replace"))]
    if unreadable:
        print(f"refused: {', '.join(unreadable)} holds no PEM private key; use the files that the keys "
              "command wrote", file=sys.stderr)
        return None
    try:
        sizes = srk_table_file_bits((work / SRK_TABLE).read_bytes())
        if sizes != [args.key_size] * len(sizes):
            raise SigningError(f"the SRK table holds keys of {sizes} bits, not {args.key_size}")
        parts = split_image(image, args.medium)
    except SigningError as error:
        print(f"refused: {error}", file=sys.stderr)
        return None
    nxpcrypto = _tool("nxpcrypto")
    for key, certificate in pairs:
        code, out = _run([nxpcrypto, "key", "verify", "-k1", str(work / key), "-k2", str(work / certificate)])
        if code == KEYS_DIFFER:
            print(f"refused: {shown[key]} does not match {shown[certificate]} ({first_error(out)}); use a key set "
                  "written by the keys command (docs/boot-hab-signing.md)", file=sys.stderr)
            return None
        if code:
            print(f"refused: {shown[key]} could not be checked against {shown[certificate]} ({first_error(out)}); "
                  "use an unencrypted key set written by the keys command (docs/boot-hab-signing.md)",
                  file=sys.stderr)
            return None
    require_cryptography()
    nxpimage = _tool("nxpimage")
    (work / "payload.bin").write_bytes(parts["payload"])
    if parts["dcd"]:
        (work / "dcd.bin").write_bytes(parts["dcd"])
    (work / "config.yaml").write_text(make_config(parts, args.medium, bool(parts["dcd"]), args.srk_index, signers,
                                                   args.unlock_srk_revocation))
    code, out = _run([nxpimage, "hab", "export", "-c", "config.yaml", "-o", "container.bin"], cwd=work)
    if code:
        print(f"nxpimage hab export failed:\n{out[-1500:]}", file=sys.stderr)
        return None
    code, out = _run([nxpimage, "hab", "parse", "-b", "container.bin", "-f", FAMILY, "-o", "parsed"], cwd=work)
    if code:
        print(f"nxpimage hab parse failed on the signed container:\n{out[-1500:]}", file=sys.stderr)
        return None
    return parts["prefix"] + (work / "container.bin").read_bytes(), parts


def _signers(args):
    """The signer string of each role that has one: {"csf": ..., "img": ...}."""
    return {role: text for role, text in (("csf", args.csf_signer), ("img", args.img_signer)) if text}


def command_sign(args):
    output = Path(args.output).resolve()
    keys = Path(args.keys).resolve()
    signers = _signers(args)
    if signers and args.srk_hash is None:
        print("error: --csf-signer and --img-signer need --srk-hash, the expected SRK hash from the fuse record "
              "(docs/boot-hab-signing.md)", file=sys.stderr)
        return 2
    if _refuse_in_work_tree(output, "the signed image") or _refuse_in_work_tree(keys, "the key folder"):
        return 1
    name, index = f"rsa{args.key_size}", args.srk_index
    # Each file of the key set and the name of its copy in the work folder. `nxpcrypto pki-tree hab` names
    # the CSF and IMG keys that SRK N issued CSF<N>_0 and IMG<N>_0 (SPSDK 3.14.1, spsdk/crypto/utils.py).
    # A role with a signer string needs no key file.
    key_set = [(keys / "srk_table.bin", SRK_TABLE),
               (keys / "crts" / f"CSF{index}_0_{name}_cert.pem", CSFK_CERT),
               (keys / "keys" / f"CSF{index}_0_{name}_key.pem", CSF_KEY),
               (keys / "crts" / f"IMG{index}_0_{name}_cert.pem", IMG_CERT),
               (keys / "keys" / f"IMG{index}_0_{name}_key.pem", IMG_KEY)]
    key_set = [(source, copy) for source, copy in key_set
               if not (copy == CSF_KEY and "csf" in signers or copy == IMG_KEY and "img" in signers)]
    missing = [str(source.relative_to(keys)) for source, _ in key_set if not source.is_file()]
    if missing:
        print(f"refused: {keys} holds no RSA-{args.key_size} key set made by the keys command with the keys of "
              f"SRK {index} (missing {', '.join(missing)})", file=sys.stderr)
        return 1
    image = Path(args.image).read_bytes()
    srk_hash, hash_source = args.srk_hash, "the given SRK hash"
    if srk_hash is None:
        table, verifier = (keys / "srk_table.bin").read_bytes(), _load_verifier()
        try:
            _, length, _ = _header(table, 0, "SRK table")
            srk_hash = verifier.srk_table_hash(table[4:length])
        except (SigningError, verifier.Refused) as error:
            print(f"refused: the SRK table of {keys} cannot be read: {error}", file=sys.stderr)
            return 1
        hash_source = "the SRK hash of the key set"
    # mkdtemp makes the folder with mode 700; the context removes it, and the key copies, on every exit.
    with tempfile.TemporaryDirectory(prefix="crux-hab-sign-") as folder:
        work = Path(folder)
        for source, copy in key_set:
            _copy_private(source, work / copy)
        signed = _sign_copies(work, image, args, {copy: str(source.relative_to(keys)) for source, copy in key_set})
    if signed is None:
        return 1
    device, parts = signed
    problems = verify_signed(device, parts, args.medium, args.key_size, args.srk_index)
    if args.max_size is not None and len(device) > args.max_size:
        problems.append(f"the signed image is {len(device)} bytes, over --max-size {args.max_size}")
    if not problems:
        # SPSDK signs with a key that does not match its certificate without an error, so the signatures
        # are checked independently before the image is written.
        refusal = independent_check(device, args.medium, srk_hash, args.srk_index, args.unlock_srk_revocation)
        if refusal:
            problems.append(f"the independent signature check failed: {refusal}")
    for problem in problems:
        print(f"signed image refused: {problem}", file=sys.stderr)
    if problems:
        return 1
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(device)
    print(f"{output}: {len(device)} bytes, sha256 {hashlib.sha256(device).hexdigest()}")
    print(f"HAB-signed for {args.medium} with SRK {args.srk_index} of an RSA-{args.key_size} set; the image has a "
          f"well-formed CSF, the structure is verified offline, and the signatures verify against {hash_source} "
          f"{srk_hash.hex()} (hab_verify_image.py).")
    if args.unlock_srk_revocation:
        print("Its CSF unlocks SRK revocation: this is a dedicated revocation image; never release it.")
    return 0


def command_inspect(args):
    data = Path(args.image).read_bytes()
    try:
        report = read_csf(data, args.medium, args.layout)
    except SigningError as error:
        print(f"CSF refused: {error}", file=sys.stderr)
        return 1
    print(f"SRK table: RSA-{', RSA-'.join(str(bits) for bits in report['srk_bits'])}")
    print(f"Install SRK selects SRK {report['srk_index']} of {len(report['srk_bits'])}")
    print(f"CSFK certificate: RSA-{report['csfk_bits']}; IMG certificate: RSA-{report['img_bits']}")
    print(f"signatures: {', '.join(str(length) for length in report['signature_bytes'])} bytes")
    print("image signature blocks: " + ", ".join(f"[{_hex(a)}, {_hex(a + n)})" for a, n in report["blocks"]))
    problems = key_size_problems(report, args.key_size)
    for problem in problems:
        print(f"key size problem: {problem}", file=sys.stderr)
    print(f"Result: {'sizes match' if not problems else 'sizes differ from'} RSA-{args.key_size} "
          "(no signature was verified)")
    return 1 if problems else 0


def main(argv=None):
    parser = argparse.ArgumentParser(prog="hab_sign_image.py", description=__doc__.splitlines()[0],
                                     allow_abbrev=False)
    sub = parser.add_subparsers(dest="command", required=True)
    sizes = {"type": int, "choices": KEY_SIZES, "required": True, "help": "RSA key size of the set in bits"}
    # A subparser does not take allow_abbrev from its parent.
    keys = sub.add_parser("keys", allow_abbrev=False,
                          help="create a throwaway HAB key set outside every repository")
    keys.add_argument("-o", "--output", required=True, help="an empty or new folder outside every Git work tree")
    keys.add_argument("--key-size", **sizes)
    sign = sub.add_parser("sign", allow_abbrev=False, help="HAB-sign an unsigned Zephyr MCUboot image")
    sign.add_argument("image")
    sign.add_argument("--medium", required=True, choices=sorted(LAYOUTS))
    sign.add_argument("--keys", required=True, help="a folder written by the keys command")
    sign.add_argument("--key-size", **sizes)
    sign.add_argument("-o", "--output", required=True, help="the signed image, outside every Git work tree")
    sign.add_argument("--max-size", type=lambda text: int(text, 0), help="refuse a signed image larger than this")
    sign.add_argument("--srk-index", type=int, choices=SRK_INDICES, default=0,
                      help="the SRK of the table that signs: its CSF and IMG keys are used (default 0)")
    sign.add_argument("--srk-hash", type=srk_hash_value,
                      help="the expected SRK hash for the check after signing, from the fuse record (64 hex digits)")
    sign.add_argument("--csf-signer", type=signer_string,
                      help="an SPSDK signer string of a signature provider for the CSF key (needs --srk-hash)")
    sign.add_argument("--img-signer", type=signer_string,
                      help="an SPSDK signer string of a signature provider for the IMG key (needs --srk-hash)")
    sign.add_argument("--unlock-srk-revocation", action="store_true",
                      help="add the CSF Unlock command for SRK revocation; for a dedicated revocation image only, "
                           "never for a release image")
    inspect = sub.add_parser("inspect", allow_abbrev=False,
                             help="read the key and signature sizes in the CSF of a signed image")
    inspect.add_argument("image")
    inspect.add_argument("--medium", required=True, choices=sorted(LAYOUTS))
    inspect.add_argument("--key-size", **sizes)
    inspect.add_argument("--layout", choices=("image", "container"), default="image")
    try:
        args = parser.parse_args(argv)
    except SystemExit as stop:
        return stop.code if isinstance(stop.code, int) else 2
    try:
        return {"keys": command_keys, "sign": command_sign, "inspect": command_inspect}[args.command](args)
    except FileNotFoundError as error:
        print(f"error: {error}", file=sys.stderr)
        return 2
    except subprocess.TimeoutExpired as error:
        command = " ".join([Path(error.cmd[0]).name, *error.cmd[1:3]])
        print(f"error: {command} did not finish within {error.timeout:g} s; nothing was written. Run it again, "
              "or check the SPSDK install (docs/boot-hab-signing.md)", file=sys.stderr)
        return 2
    except OSError as error:
        print(f"error: {error.filename}: {error.strerror}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
