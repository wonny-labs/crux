#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tests of zephyr/boot/hab_sign_image.py, the offline HAB signing step for a Zephyr-built MCUboot image.

The classes here use synthetic images built below and the standard library only, so they run
everywhere. The images have the layouts of the repository's MCUboot builds (see START and zephyr_image).
The signing tests that need the pinned SPSDK on PATH (tests/target/hab-requirements.txt) are in
hab_sign_image_spsdk/test_hab_signing.py and use the fixtures of this file; they are skipped without
SPSDK unless CRUX_REQUIRE_SPSDK=1.

A pass shows that the signed output is well formed and carries keys and signatures of the declared
size. It verifies no signature and says nothing about what a boot ROM accepts.
"""
import contextlib
import importlib.util
import io
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
TOOL = REPO / "zephyr/boot/hab_sign_image.py"
EMMC_TOOL = REPO / "zephyr/boot/make_emmc_boot_image.py"
CHECKER = REPO / "tests/target/check_hab_structure.py"
REQUIRED = os.environ.get("CRUX_REQUIRE_SPSDK") == "1"
HAVE_SPSDK = bool(shutil.which("nxpimage") and shutil.which("nxpcrypto"))


def load(name, path):
    """Import a file as a module without writing __pycache__ beside it: test_boot_composition.py reads
    every file under zephyr/boot as text, and this loads the tools there when the test is discovered."""
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


tool = load("hab_sign_image_under_test", TOOL)
# The eMMC MCUboot binary is built here exactly as tests/build/test_emmc_boot_image.py builds it.
emmc_shape = load("test_emmc_boot_image_shape_for_hab", REPO / "tests/build/test_emmc_boot_image.py")
emmc_tool = load("make_emmc_boot_image_for_hab", EMMC_TOOL)

# Image start, IVT offset and vector table offset of the repository's MCUboot builds: NOR runs in place
# from 0x60000000 (IVT 0x1000, vectors at 0x2000); the eMMC MCUboot runs from OCRAM2 at 0x20210000
# (mcuboot.overlay, mcuboot_sram) with its IVT at 0x400 and its vectors at ROM_START_OFFSET 0x2000
# (docs/boot-emmc-boot-path.md).
START = {"nor": 0x60000000, "emmc": emmc_shape.BASE}
IVT = {"nor": 0x1000, "emmc": emmc_shape.IVT_OFFSET}
VECTORS = {"nor": 0x2000, "emmc": emmc_shape.ROM_START_OFFSET}
# Where the tool splits the header area from the payload: the SPSDK initial load size of the medium.
LOAD = {"nor": 0x2000, "emmc": 0x1000}


# --- DER and HAB record builders for synthetic CSF content --------------------------------------

def der(tag, body):
    if len(body) < 0x80:
        head = bytes([len(body)])
    else:
        size = len(body).to_bytes((len(body).bit_length() + 7) // 8, "big")
        head = bytes([0x80 | len(size)]) + size
    return bytes([tag]) + head + body


def seq(*items):
    return der(0x30, b"".join(items))


def integer(value):
    return der(0x02, value)


RSA_OID = der(0x06, bytes.fromhex("2a864886f70d010101")) + der(0x05, b"")
SHA256_OID = der(0x06, bytes.fromhex("608648016503040201"))


def modulus(bits):
    return b"\x00\xc5" + b"\x5a" * (bits // 8 - 1)


def certificate(bits):
    """An X.509-shaped DER certificate whose subject public key is RSA with a modulus of `bits` bits."""
    spki = seq(seq(RSA_OID), der(0x03, b"\x00" + seq(integer(modulus(bits)), integer(b"\x01\x00\x01"))))
    tbs = seq(der(0xA0, integer(b"\x02")), integer(b"\x01"), seq(RSA_OID), seq(),
              seq(der(0x17, b"260101000000Z"), der(0x17, b"360101000000Z")), seq(), spki)
    return seq(tbs, seq(RSA_OID), der(0x03, b"\x00" + b"\x11" * (bits // 8)))


def cms(signature_bytes):
    """A CMS SignedData-shaped DER blob with one signer whose signature is `signature_bytes` long."""
    signer = seq(integer(b"\x01"), seq(seq(), integer(b"\x01")), seq(SHA256_OID),
                 der(0xA0, seq(der(0x06, b"\x2a"), der(0x31, b""))), seq(RSA_OID),
                 der(0x04, b"\x22" * signature_bytes))
    signed = seq(integer(b"\x01"), der(0x31, seq(SHA256_OID)), seq(der(0x06, bytes.fromhex("2a864886f70d010701"))),
                 der(0x31, signer))
    return seq(der(0x06, bytes.fromhex("2a864886f70d010702")), der(0xA0, signed))


def record(tag, param, body):
    return struct.pack(">BHB", tag, 4 + len(body), param) + body


def srk_table(bits, count=4):
    items = b""
    for _ in range(count):
        mod = modulus(bits)[1:]
        body = bytes(3) + struct.pack(">BHH", 0, len(mod), 3) + mod + b"\x01\x00\x01"
        items += record(0xE1, 0x21, body)
    return record(0xD7, 0x40, items)


def csf_blob(bits, csfk_bits=None, img_bits=None, csf_signature=None, img_signature=None, srk_bits=None,
             blocks=(), srk_index=0):
    """A CSF laid out as SPSDK 3.13.0 writes it: header, five commands, then the key and signature data.
    srk_index is the source index of Install SRK: the SRK of the table that the certificates chain to."""
    data = [srk_table(srk_bits or bits),
            record(0xD7, 0x42, certificate(csfk_bits or bits)),
            record(0xD8, 0x42, cms(csf_signature or bits // 8)),
            record(0xD7, 0x42, certificate(img_bits or bits)),
            record(0xD8, 0x42, cms(img_signature or bits // 8))]
    commands_size = 4 * 12 + 12 + 8 * len(blocks)
    offsets, offset = [], 4 + commands_size
    for item in data:
        offsets.append(offset)
        offset += len(item) + (-len(item) % 4)
    commands = [
        struct.pack(">BHB4BI", 0xBE, 12, 0x00, 0x03, 0x17, srk_index, 0, offsets[0]),
        struct.pack(">BHB4BI", 0xBE, 12, 0x02, 0x09, 0x00, 0, 1, offsets[1]),
        struct.pack(">BHB4BI", 0xCA, 12, 0x00, 1, 0xC5, 0, 0, offsets[2]),
        struct.pack(">BHB4BI", 0xBE, 12, 0x00, 0x09, 0x00, 0, 2, offsets[3]),
        struct.pack(">BHB4BI", 0xCA, 12 + 8 * len(blocks), 0x00, 2, 0xC5, 0, 0, offsets[4])
        + b"".join(struct.pack(">II", a, n) for a, n in blocks),
    ]
    head = struct.pack(">BHB", 0xD4, 4 + commands_size, 0x42) + b"".join(commands)
    blob = bytearray(head)
    for item, at in zip(data, offsets):
        blob += bytes(at - len(blob)) + item
    return bytes(blob)


def container(medium="nor", bits=3072, **csf_options):
    """A bare HAB container (IVT at file offset 0) with a CSF, as `nxpimage hab export` writes it."""
    start, ivt, load = START[medium], IVT[medium], LOAD[medium]
    blocks = csf_options.pop("blocks", [(start + ivt, 0x40), (start + load, 0x1000)])
    csf_offset = 0x2000
    csf = csf_blob(bits, blocks=blocks, **csf_options)
    data = bytearray(csf_offset) + csf
    data += bytes(-len(data) % 0x200)
    struct.pack_into("<4s7I", data, 0, bytes.fromhex("d1002040"), start + load + 1, 0, 0, start + ivt + 0x20,
                     start + ivt, start + ivt + csf_offset, 0)
    struct.pack_into("<III", data, 0x20, start, ivt + len(data), 0)
    return bytes(data)


def device_image(medium, data):
    prefix = bytearray(IVT[medium])
    if medium == "nor":
        prefix[0:4] = b"FCFB"
    return bytes(prefix) + data


# A DCD with one write command of two address and value pairs (24 bytes).
DCD = bytes.fromhex("d2001841") + bytes.fromhex("cc001404") + struct.pack(">IIII", 0x400FC068, 0xFFFFFFFF,
                                                                             0x400FC06C, 0xFFFFFFFF)


def entry_of(medium):
    """The IVT entry of a Zephyr build: the address of its vector table, as test_emmc_boot_image.py
    places it (soc/nxp/imxrt/imxrt10xx/soc.c of the pinned Zephyr, as that file reads it)."""
    return START[medium] + VECTORS[medium]


def zephyr_image(medium, payload_size=0x3000, dcd=DCD):
    """An unsigned MCUboot image in the layout that the pinned Zephyr writes, before signing.

    NOR: FCB at 0, IVT at 0x1000, boot data and DCD after it, vector table at 0x2000, all from
    0x60000000. eMMC: the binary of tests/build/test_emmc_boot_image.py (start 0x20210000, IVT at
    0x400, vector table at 0x2000) with this file's DCD, after make_emmc_boot_image.py has cleared the
    bytes before the IVT, set the boot data length and padded it to 512-byte sectors. That tool's
    output is what the signing step takes for eMMC.
    """
    start, ivt, vectors = START[medium], IVT[medium], VECTORS[medium]
    dcd_offset = ivt + 0x30
    if medium == "emmc":
        data = bytearray(emmc_shape.zephyr_image(program=payload_size, dcd_length=len(dcd)))
        data[dcd_offset:dcd_offset + len(dcd)] = dcd
        return emmc_tool.make_image(bytes(data))
    data = bytearray(vectors) + bytes(range(256)) * (payload_size // 256)
    data[0:4] = b"FCFB"
    data[dcd_offset:dcd_offset + len(dcd)] = dcd
    struct.pack_into("<4s7I", data, ivt, bytes.fromhex("d1002041"), entry_of(medium), 0,
                     start + dcd_offset if dcd else 0, start + ivt + 0x20, start + ivt, 0, 0)
    # Initial stack pointer and reset vector (Thumb bit set), as test_emmc_boot_image.py writes them.
    struct.pack_into("<II", data, vectors, start + 0x8000, entry_of(medium) + 0x101)
    data += bytes(-len(data) % 0x200)
    struct.pack_into("<III", data, ivt + 0x20, start, len(data), 0)
    return bytes(data)


# --- CSF reading and key sizes -------------------------------------------------------------------

class CsfInspection(unittest.TestCase):
    def test_reads_the_key_and_signature_sizes_of_each_set(self):
        for bits, other in ((3072, 2048), (2048, 3072)):
            with self.subTest(bits=bits):
                report = tool.read_csf(container(bits=bits), "nor", "container")
                self.assertEqual([bits] * 4, report["srk_bits"])
                self.assertEqual(bits, report["csfk_bits"])
                self.assertEqual(bits, report["img_bits"])
                self.assertEqual([bits // 8, bits // 8], report["signature_bytes"])
                self.assertEqual([], tool.key_size_problems(report, bits))
                self.assertNotEqual([], tool.key_size_problems(report, other))

    def test_reports_an_image_certificate_of_another_size(self):
        report = tool.read_csf(container(bits=3072, img_bits=2048), "nor", "container")
        problems = tool.key_size_problems(report, 3072)
        self.assertEqual(1, len(problems), problems)
        self.assertIn("IMG", problems[0])

    def test_reports_an_srk_table_of_another_size(self):
        report = tool.read_csf(container(bits=3072, srk_bits=2048), "nor", "container")
        self.assertIn("SRK", " ".join(tool.key_size_problems(report, 3072)))

    def test_reports_a_signature_of_another_size(self):
        report = tool.read_csf(container(bits=3072, img_signature=256), "nor", "container")
        self.assertIn("signature", " ".join(tool.key_size_problems(report, 3072)))

    def test_reads_the_blocks_of_the_image_signature(self):
        report = tool.read_csf(container("emmc"), "emmc", "container")
        self.assertEqual([(0x20210400, 0x40), (0x20211000, 0x1000)], report["blocks"])

    def test_reads_a_device_image_at_the_ivt_offset_of_its_medium(self):
        for medium in ("nor", "emmc"):
            with self.subTest(medium=medium):
                report = tool.read_csf(device_image(medium, container(medium)), medium, "image")
                self.assertEqual(3072, report["img_bits"])

    def test_refuses_an_image_without_a_csf(self):
        data = bytearray(container())
        struct.pack_into("<I", data, 24, 0)
        with self.assertRaisesRegex(tool.SigningError, "no CSF"):
            tool.read_csf(bytes(data), "nor", "container")

    def test_refuses_an_image_of_the_other_medium(self):
        with self.assertRaises(tool.SigningError):
            tool.read_csf(device_image("emmc", container("emmc")), "nor", "image")

    def test_a_cut_csf_is_refused_without_a_crash(self):
        data = container()
        csf = 0x2000
        for end in range(csf + 1, csf + len(csf_blob(3072)), 37):
            with self.subTest(end=end):
                with self.assertRaises(tool.SigningError):
                    tool.read_csf(data[:end], "nor", "container")

    def test_a_corrupt_record_tag_is_refused(self):
        data = bytearray(container())
        location = struct.unpack_from(">I", data, 0x2000 + 4 + 12 + 8)[0]
        data[0x2000 + location] = 0x00  # the CSFK certificate record no longer starts with its tag
        with self.assertRaises(tool.SigningError):
            tool.read_csf(bytes(data), "nor", "container")

    def test_inspect_command_exit_status(self):
        with tempfile.TemporaryDirectory(prefix="crux-hab-inspect-") as work:
            path = Path(work) / "signed.bin"
            path.write_bytes(container(bits=3072))
            base = ["inspect", str(path), "--medium", "nor", "--layout", "container"]
            self.assertEqual(0, tool.main(base + ["--key-size", "3072"]))
            self.assertEqual(1, tool.main(base + ["--key-size", "2048"]))
            self.assertEqual(2, tool.main(["inspect", str(Path(work) / "missing.bin"), "--medium", "nor",
                                           "--key-size", "3072"]))
            self.assertEqual(2, tool.main(base + ["--key-size", "1024"]))

    def test_reads_the_srk_index_that_install_srk_selects(self):
        for index in range(4):
            with self.subTest(index=index):
                self.assertEqual(index, tool.read_csf(container(srk_index=index), "nor", "container")["srk_index"])

    def test_inspect_names_the_srk_in_use(self):
        with tempfile.TemporaryDirectory(prefix="crux-hab-inspect-") as work:
            path = Path(work) / "signed.bin"
            path.write_bytes(container(srk_index=1))
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                code = tool.main(["inspect", str(path), "--medium", "nor", "--layout", "container",
                                  "--key-size", "3072"])
            self.assertEqual(0, code)
            self.assertIn("Install SRK selects SRK 1 of 4", out.getvalue())


# --- The Zephyr header and the signing input ------------------------------------------------------

class ZephyrHeader(unittest.TestCase):
    def test_the_emmc_fixture_has_the_layout_of_the_repositorys_emmc_mcuboot(self):
        overlay = (REPO / "zephyr/boot/boards/mimxrt1060_evk_mimxrt1062_qspi_B/emmc/mcuboot.overlay").read_text()
        ram = re.search(r"mcuboot_sram:[^{]*\{[^}]*reg = <(0x[0-9a-fA-F]+)", overlay)
        self.assertIsNotNone(ram, "mcuboot_sram node not found in the eMMC MCUboot overlay")
        self.assertEqual(int(ram.group(1), 16), START["emmc"])
        page = (REPO / "docs/boot-emmc-boot-path.md").read_text()
        self.assertIn("`ROM_START_OFFSET` (`0x2000`)", page)
        data = zephyr_image("emmc")
        self.assertEqual(START["emmc"], struct.unpack_from("<I", data, 0x400 + 0x20)[0])  # boot data start
        self.assertEqual(START["emmc"] + 0x2000, struct.unpack_from("<I", data, 0x400 + 4)[0])  # IVT entry
        self.assertNotEqual(0, struct.unpack_from("<I", data, 0x2004)[0])  # reset vector at 0x2000 + 4
        self.assertEqual(bytes(0x400), data[:0x400])  # cleared by make_emmc_boot_image.py

    def test_splits_the_header_from_the_payload(self):
        for medium in ("nor", "emmc"):
            with self.subTest(medium=medium):
                data = zephyr_image(medium)
                parts = tool.split_image(data, medium)
                self.assertEqual(START[medium], parts["start"])
                self.assertEqual(entry_of(medium), parts["entry"])
                self.assertEqual(DCD, parts["dcd"])
                self.assertEqual(data[LOAD[medium]:], parts["payload"])
                self.assertEqual(data[:IVT[medium]], parts["prefix"])

    def test_an_image_without_a_dcd_has_an_empty_dcd(self):
        self.assertEqual(b"", tool.split_image(zephyr_image("nor", dcd=b""), "nor")["dcd"])

    def test_refuses_an_image_that_already_has_a_csf(self):
        data = bytearray(zephyr_image("nor"))
        struct.pack_into("<I", data, 0x1000 + 24, 0x60008000)
        with self.assertRaisesRegex(tool.SigningError, "CSF"):
            tool.split_image(bytes(data), "nor")

    def test_refuses_header_bytes_that_signing_would_drop(self):
        data = bytearray(zephyr_image("nor"))
        data[0x1800] = 0x55
        with self.assertRaisesRegex(tool.SigningError, "lost"):
            tool.split_image(bytes(data), "nor")

    def test_accepts_erased_fill_in_the_header_area(self):
        data = bytearray(zephyr_image("emmc"))
        data[0x480:0x1000] = b"\xff" * (0x1000 - 0x480)
        self.assertEqual(DCD, tool.split_image(bytes(data), "emmc")["dcd"])

    def test_refuses_an_entry_inside_the_header_area(self):
        data = bytearray(zephyr_image("emmc"))
        struct.pack_into("<I", data, 0x400 + 4, 0x20210801)
        with self.assertRaisesRegex(tool.SigningError, "entry"):
            tool.split_image(bytes(data), "emmc")

    def test_refuses_an_image_of_the_other_medium(self):
        with self.assertRaisesRegex(tool.SigningError, "IVT"):
            tool.split_image(zephyr_image("emmc"), "nor")

    def test_refuses_a_self_pointer_that_disagrees_with_the_boot_data(self):
        data = bytearray(zephyr_image("nor"))
        struct.pack_into("<I", data, 0x1000 + 20, 0x60002000)
        with self.assertRaises(tool.SigningError):
            tool.split_image(bytes(data), "nor")


# --- Where keys and signed images may go ---------------------------------------------------------

class PathGuards(unittest.TestCase):
    def test_the_repository_is_a_git_work_tree(self):
        self.assertEqual(REPO, tool.git_work_tree(REPO / "build" / "not-yet-made" / "keys"))

    def test_a_temporary_folder_is_outside_every_work_tree(self):
        with tempfile.TemporaryDirectory(prefix="crux-hab-guard-") as work:
            self.assertIsNone(tool.git_work_tree(Path(work) / "keys"))

    def test_keys_are_refused_inside_a_work_tree(self):
        target = REPO / "build" / "crux-hab-guard-test-keys"
        self.assertEqual(1, tool.main(["keys", "-o", str(target), "--key-size", "3072"]))
        self.assertFalse(target.exists())

    def test_keys_are_refused_in_a_folder_that_is_not_empty(self):
        with tempfile.TemporaryDirectory(prefix="crux-hab-guard-") as work:
            (Path(work) / "other").write_text("x")
            self.assertEqual(1, tool.main(["keys", "-o", work, "--key-size", "3072"]))

    def test_a_signed_image_is_refused_inside_a_work_tree(self):
        with tempfile.TemporaryDirectory(prefix="crux-hab-guard-") as work:
            image = Path(work) / "mcuboot.bin"
            image.write_bytes(zephyr_image("nor"))
            output = REPO / "build" / "crux-hab-guard-test.bin"
            self.assertEqual(1, tool.main(["sign", str(image), "--medium", "nor", "--keys", work,
                                           "--key-size", "3072", "-o", str(output)]))
            self.assertFalse(output.exists())

    def test_a_key_set_of_another_size_is_refused_before_signing(self):
        with tempfile.TemporaryDirectory(prefix="crux-hab-guard-") as work:
            keys = Path(work) / "keys"
            for name in ("crts/CSF0_0_rsa2048_cert.pem", "keys/CSF0_0_rsa2048_key.pem",
                         "crts/IMG0_0_rsa2048_cert.pem", "keys/IMG0_0_rsa2048_key.pem"):
                (keys / name).parent.mkdir(parents=True, exist_ok=True)
                (keys / name).write_text("")
            (keys / "srk_table.bin").write_bytes(srk_table(2048))
            image = Path(work) / "mcuboot.bin"
            image.write_bytes(zephyr_image("nor"))
            output = Path(work) / "signed.bin"
            self.assertEqual(1, tool.main(["sign", str(image), "--medium", "nor", "--keys", str(keys),
                                           "--key-size", "3072", "-o", str(output)]))
            self.assertFalse(output.exists())

    def test_an_existing_empty_key_folder_must_be_private_to_its_owner(self):
        with tempfile.TemporaryDirectory(prefix="crux-hab-guard-") as work:
            folder = Path(work) / "keys"
            folder.mkdir(mode=0o755)
            folder.chmod(0o755)
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                self.assertEqual(1, tool.main(["keys", "-o", str(folder), "--key-size", "3072"]))
            self.assertIn("700", err.getvalue())
            self.assertEqual([], list(folder.iterdir()))

    def test_key_files_without_a_pem_private_key_header_are_refused_before_signing(self):
        with tempfile.TemporaryDirectory(prefix="crux-hab-guard-") as work:
            keys = Path(work) / "keys"
            for name in ("crts/CSF0_0_rsa3072_cert.pem", "keys/CSF0_0_rsa3072_key.pem",
                         "crts/IMG0_0_rsa3072_cert.pem", "keys/IMG0_0_rsa3072_key.pem"):
                (keys / name).parent.mkdir(parents=True, exist_ok=True)
                (keys / name).write_text("not a key\n")
            (keys / "srk_table.bin").write_bytes(srk_table(3072))
            image = Path(work) / "mcuboot.bin"
            image.write_bytes(zephyr_image("nor"))
            output = Path(work) / "signed.bin"
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                self.assertEqual(1, tool.main(["sign", str(image), "--medium", "nor", "--keys", str(keys),
                                               "--key-size", "3072", "-o", str(output)]))
            self.assertIn("PEM", err.getvalue())
            self.assertNotIn("not a key", err.getvalue())
            self.assertFalse(output.exists())


class PinnedVersion(unittest.TestCase):
    def test_the_version_must_equal_the_pin(self):
        self.assertTrue(tool.version_matches("nxpimage, version 3.13.0\n", "3.13.0"))
        for other in ("nxpimage, version 3.13.01", "nxpimage, version 13.13.0", "nxpimage, version 3.13",
                      "3.13.0", "nxpimage, version 3.13.0rc1"):
            with self.subTest(output=other):
                self.assertFalse(tool.version_matches(other, "3.13.0"))


def key_set_files(index=0):
    """The files of the keys command that signing with SRK `index` uses: `nxpcrypto pki-tree hab` names the
    CSF and IMG keys that SRK N issues CSF<N>_0 and IMG<N>_0 (SPSDK 3.14.1 spsdk/crypto/utils.py,
    generate_key_pair and generate_srk_keys)."""
    return ("srk_table.bin", f"crts/CSF{index}_0_rsa3072_cert.pem", f"keys/CSF{index}_0_rsa3072_key.pem",
            f"crts/IMG{index}_0_rsa3072_cert.pem", f"keys/IMG{index}_0_rsa3072_key.pem")


KEY_SET_FILES = key_set_files(0)


def fake_key_set(keys, indices=(0,)):
    """An RSA-3072 key folder in the layout of the keys command, with placeholder PEM text and a real
    synthetic SRK table. Only stand-ins for the SPSDK commands may be used with it. Each PEM file holds its
    own name, so a test can tell which file was used."""
    for index in indices:
        for name in key_set_files(index)[1:]:
            (keys / name).parent.mkdir(parents=True, exist_ok=True)
            label = "PRIVATE KEY" if name.startswith("keys/") else "CERTIFICATE"
            (keys / name).write_text(f"-----BEGIN {label}-----\n{name}\n-----END {label}-----\n")
    (keys / "srk_table.bin").write_bytes(srk_table(3072))


class StandInSigning(unittest.TestCase):
    """The sign command with stand-ins for the SPSDK commands, for cases that the pinned SPSDK does not
    produce on request: a failed parse, a key that SPSDK cannot load, a time-out, and the order of the
    checks. The project rule that every signed image must pass `nxpimage hab parse`, NOR and eMMC
    alike, is stated in docs/boot-hab-status.md (Offline signing step)."""

    def setUp(self):
        self._work = tempfile.TemporaryDirectory(prefix="crux-hab-stand-in-")
        self.addCleanup(self._work.cleanup)
        self.work = Path(self._work.name)
        self.keys = self.work / "keys"
        fake_key_set(self.keys)
        self.output = self.work / "signed.bin"
        self.calls = []

    def sign(self, stand_in, medium="nor", keys=None, extra=()):
        """Run the sign command with `stand_in(argv, cwd)` in place of each SPSDK command."""
        image = self.work / f"mcuboot.{medium}.bin"
        image.write_bytes(zephyr_image(medium))

        def record(argv, cwd=None):
            self.calls.append((list(argv), cwd))
            return stand_in(argv, cwd)

        err = io.StringIO()
        # The build-tests check has no `cryptography`; the check after signing is tested in
        # test_hab_sign_provider.py.
        with mock.patch.object(tool, "_tool", lambda name: name), mock.patch.object(tool, "_run", record), \
                mock.patch.object(tool, "require_cryptography", lambda: None), contextlib.redirect_stderr(err):
            code = tool.main(["sign", str(image), "--medium", medium, "--keys", str(keys or self.keys),
                              "--key-size", "3072", "-o", str(self.output), *extra])
        return code, err.getvalue()

    def exported(self, extra=(), medium="nor"):
        """The config and the work folder files that `nxpimage hab export` would read, for these options."""
        seen = {}

        def stand_in(argv, cwd):
            if "verify" in argv:
                return 0, "Keys match."
            if "export" in argv:
                seen["config"] = (Path(cwd) / "config.yaml").read_text()
                seen["files"] = {path.name: path.read_text(errors="replace") for path in Path(cwd).iterdir()}
                return 1, "stopped by the test"
            self.fail(f"{argv[:3]} ran after export failed")

        code, err = self.sign(stand_in, medium=medium, extra=extra)
        self.assertEqual(1, code, err)
        self.assertIn("config", seen, err)
        return seen

    def test_the_default_signs_with_srk_0_and_its_keys(self):
        seen = self.exported()
        self.assertIn("InstallSRK_SourceIndex: 0\n", seen["config"])
        self.assertIn("keys/CSF0_0_rsa3072_key.pem", seen["files"][tool.CSF_KEY])
        self.assertIn("crts/IMG0_0_rsa3072_cert.pem", seen["files"][tool.IMG_CERT])

    def test_the_default_config_is_the_srk_0_config(self):
        parts = tool.split_image(zephyr_image("nor"), "nor")
        default = tool.make_config(parts, "nor", True)
        self.assertEqual(default, tool.make_config(parts, "nor", True, srk_index=0))
        # Pinned: the default selects SRK 0, as every config did before --srk-index existed.
        self.assertEqual(["      InstallSRK_SourceIndex: 0"],
                         [line for line in default.splitlines() if "InstallSRK_SourceIndex" in line])

    # The whole config for zephyr_image(), as make_config wrote it before --unlock-srk-revocation existed. Only
    # the four addresses differ between the media.
    CONFIG_WITHOUT_UNLOCK = """\
options:
  flags: 8
  startAddress: {start}
  ivtOffset: {ivt}
  initialLoadSize: {load}
  entryPointAddress: {entry}
  family: mimxrt1060
  signatureTimestamp: 01/01/2026 00:00:00
  DCDFilePath: dcd.bin
inputImageFile: payload.bin
output_format: bin
sections:
  - Header:
      Header_Version: '4.2'
      Header_HashAlgorithm: sha256
      Header_Engine: ANY
      Header_EngineConfiguration: 0
      Header_CertificateFormat: x509
      Header_SignatureFormat: CMS
  - InstallSRK:
      InstallSRK_Table: srk_table.bin
      InstallSRK_SourceIndex: 0
  - InstallCSFK:
      InstallCSFK_File: csfk_cert.pem
      InstallCSFK_CertificateFormat: x509
  - AuthenticateCSF:
      AuthenticateCSF_EngineConfiguration: 0
      AuthenticateCSF_CertificateFormat: x509
      AuthenticateCSF_SignatureFormat: CMS
      Signer: type=file;file_path=csf_key.pem
  - InstallKey:
      InstallKey_File: img_cert.pem
      InstallKey_VerificationIndex: 0
      InstallKey_TargetIndex: 2
  - AuthenticateData:
      AuthenticateData_VerificationIndex: 2
      AuthenticateData_Engine: ANY
      AuthenticateData_EngineConfiguration: 0
      Signer: type=file;file_path=img_key.pem
"""
    CONFIG_ADDRESSES = {
        "nor": {"start": "0x60000000", "ivt": "0x1000", "load": "0x2000", "entry": "0x60002000"},
        "emmc": {"start": "0x20210000", "ivt": "0x400", "load": "0x1000", "entry": "0x20212000"},
    }

    def test_without_the_unlock_option_the_config_is_unchanged(self):
        for medium, addresses in self.CONFIG_ADDRESSES.items():
            with self.subTest(medium=medium):
                self.assertEqual(self.CONFIG_WITHOUT_UNLOCK.format(**addresses), self.exported(medium=medium)["config"])

    def test_the_unlock_option_adds_one_last_unlock_of_srk_revocation_only(self):
        for medium in ("nor", "emmc"):
            with self.subTest(medium=medium):
                default = self.exported(medium=medium)["config"]
                config = self.exported(medium=medium, extra=("--unlock-srk-revocation",))["config"]
                self.assertEqual(default + "  - Unlock:\n"
                                           "      Unlock_Engine: OCOTP\n"
                                           "      Unlock_Features: SRK REVOKE\n", config)

    def test_the_unlock_option_takes_no_engine_or_feature(self):
        for extra in (("--unlock-srk-revocation=SCS",), ("--unlock-srk-revocation", "SCS")):
            with self.subTest(extra=extra):
                code, err = self.sign(lambda argv, cwd: self.fail("ran"), extra=extra)
                self.assertEqual(2, code)
                self.assertIn("usage:", err)
                self.assertFalse(self.output.exists())

    def test_an_abbreviated_option_is_a_usage_error(self):
        """Only the whole name asks for the Unlock command, so --unlock or a slip such as --u does not."""
        for option in ("--u", "--unlock", "--unlock-srk"):
            with self.subTest(option=option):
                code, err = self.sign(lambda argv, cwd: self.fail("ran"), extra=(option,))
                self.assertEqual(2, code)
                self.assertIn(f"unrecognized arguments: {option}", err)
                self.assertFalse(self.output.exists())

    def test_the_other_commands_take_no_abbreviated_option(self):
        for argv in (["keys", "--out", str(self.work / "new-keys"), "--key-size", "3072"],
                     ["inspect", str(self.output), "--medium", "nor", "--key", "3072"]):
            with self.subTest(argv=argv[:2]):
                err = io.StringIO()
                with contextlib.redirect_stderr(err):
                    self.assertEqual(2, tool.main(argv))
                self.assertIn("usage:", err.getvalue())

    def test_an_srk_index_selects_that_srk_and_the_keys_it_issued(self):
        fake_key_set(self.keys, indices=(0, 1, 2, 3))
        for index in range(4):
            with self.subTest(index=index):
                seen = self.exported(extra=("--srk-index", str(index)))
                self.assertIn(f"InstallSRK_SourceIndex: {index}\n", seen["config"])
                self.assertIn(f"keys/CSF{index}_0_rsa3072_key.pem", seen["files"][tool.CSF_KEY])
                self.assertIn(f"crts/CSF{index}_0_rsa3072_cert.pem", seen["files"][tool.CSFK_CERT])
                self.assertIn(f"keys/IMG{index}_0_rsa3072_key.pem", seen["files"][tool.IMG_KEY])
                self.assertIn(f"crts/IMG{index}_0_rsa3072_cert.pem", seen["files"][tool.IMG_CERT])

    def test_a_key_folder_without_the_keys_of_the_chosen_srk_is_refused(self):
        def stand_in(argv, cwd):
            self.fail(f"{argv[:3]} ran for a key set without the keys of SRK 2")

        code, err = self.sign(stand_in, extra=("--srk-index", "2"))
        self.assertEqual(1, code)
        self.assertIn("crts/CSF2_0_rsa3072_cert.pem", err)
        self.assertIn("SRK 2", err)
        self.assertFalse(self.output.exists())

    def test_an_srk_index_outside_0_to_3_is_a_usage_error(self):
        for value in ("4", "-1", "x"):
            with self.subTest(value=value):
                code, _ = self.sign(lambda argv, cwd: self.fail("ran"), extra=("--srk-index", value))
                self.assertEqual(2, code)

    def test_a_failed_parse_is_refused_for_emmc_too(self):
        def stand_in(argv, cwd):
            if "export" in argv:
                (Path(cwd) / "container.bin").write_bytes(container("emmc"))
                return 0, ""
            if "parse" in argv:
                return 1, "SPSDKParsingError: SPSDK: Application offset could not be found\nSee debug log file: x"
            return 0, "Keys match."

        code, err = self.sign(stand_in, medium="emmc")
        self.assertEqual(1, code)
        self.assertIn("nxpimage hab parse failed", err)
        self.assertFalse(self.output.exists())

    def test_a_mismatched_key_is_refused_before_export(self):
        def stand_in(argv, cwd):
            if "verify" in argv:
                return 1, "SPSDKAppError: Keys are NOT a valid pair!"
            self.fail(f"{argv[:3]} ran after the key check failed")

        code, err = self.sign(stand_in)
        self.assertEqual(1, code)
        self.assertIn("keys/CSF0_0_rsa3072_key.pem does not match crts/CSF0_0_rsa3072_cert.pem", err)
        self.assertFalse(self.output.exists())

    def test_a_key_that_spsdk_cannot_load_is_reported_as_not_checked(self):
        # SPSDK 3.14.1 exits 2 for an encrypted or unreadable key, with its error first (after any
        # warning) and the debug log path last.
        loading = "SPSDKError: SPSDK: Unable to load secret file 'csf_key.pem'."

        def stand_in(argv, cwd):
            if "verify" in argv:
                return 2, f"WARNING:spsdk.utils.database:cache rebuilt\n{loading}\n  2. Private key: encrypted\n" \
                          "See debug log file: /home/user/spsdk/debug.log for more info"
            self.fail(f"{argv[:3]} ran after the key check failed")

        code, err = self.sign(stand_in)
        self.assertEqual(1, code)
        self.assertIn("could not be checked", err)
        self.assertIn(loading, err)
        self.assertNotIn("does not match", err)
        self.assertNotIn("debug log", err)
        self.assertEqual(1, len(err.strip().splitlines()), err)
        self.assertFalse(self.output.exists())

    def test_a_tool_time_out_is_one_line_writes_nothing_and_removes_the_key_copies(self):
        folders = []

        def stand_in(argv, cwd):
            if "verify" in argv:
                folders.append(Path(argv[argv.index("-k1") + 1]).parent)
                return 0, "Keys match."
            raise subprocess.TimeoutExpired(argv, 600)

        code, err = self.sign(stand_in)
        self.assertEqual(2, code)
        self.assertIn("did not finish within 600 s", err)
        self.assertNotIn("Traceback", err)
        self.assertEqual(1, len(err.strip().splitlines()), err)
        self.assertFalse(self.output.exists())
        self.assertTrue(folders)
        self.assertFalse(any(folder.exists() for folder in folders), folders)

    def test_signing_uses_checked_copies_of_the_keys_whatever_the_folder_name(self):
        # `;` and `=` split SPSDK's `type=file;file_path=...` string, and ` #` starts a YAML comment, so
        # a key folder path written into the config could name other files than the ones checked.
        keys = self.work / "odd;file_path=x #name" / "keys"
        shutil.copytree(self.keys, keys)
        seen = {"verified": [], "modes": {}}

        def stand_in(argv, cwd):
            if "verify" in argv:
                for flag in ("-k1", "-k2"):
                    path = Path(argv[argv.index(flag) + 1])
                    seen["verified"].append(path)
                    seen["modes"][path.name] = path.stat().st_mode & 0o777
                return 0, "Keys match."
            if "export" in argv:
                seen["folder"] = Path(cwd)
                seen["config"] = (Path(cwd) / "config.yaml").read_text()
                seen["files"] = {path.name: path.read_bytes() for path in Path(cwd).iterdir()}
                return 1, "stopped by the test"
            self.fail(f"{argv[:3]} ran after export failed")

        code, _ = self.sign(stand_in, keys=keys)
        self.assertEqual(1, code)
        config, folder = seen["config"], seen["folder"]
        self.assertNotIn("odd;file_path", config)
        self.assertNotIn(str(keys), config)
        values = re.findall(r"^\s*(?:InstallSRK_Table|InstallCSFK_File|InstallKey_File): (.+)$", config, re.M)
        values += re.findall(r"^\s*Signer: type=file;file_path=(.+)$", config, re.M)
        self.assertEqual(5, len(values), config)
        originals = {(keys / name).read_bytes() for name in KEY_SET_FILES}
        for value in values:
            with self.subTest(value=value):
                self.assertNotIn("/", value)
                self.assertIn(value, seen["files"])
                self.assertIn(seen["files"][value], originals)
        self.assertEqual(4, len(seen["verified"]))
        self.assertTrue(all(path.parent == folder for path in seen["verified"]), seen["verified"])
        self.assertTrue(all(path.name in values for path in seen["verified"]), seen["verified"])
        private_keys = {(keys / name).read_bytes() for name in KEY_SET_FILES if name.startswith("keys/")}
        private = [name for name in seen["modes"] if seen["files"][name] in private_keys]
        self.assertEqual(2, len(private), seen["modes"])
        self.assertTrue(all(seen["modes"][name] == 0o600 for name in private), seen["modes"])
        self.assertFalse(folder.exists())


class ProcedurePage(unittest.TestCase):
    """docs/boot-hab-signing.md: the file names do not name the medium, so the folders must."""

    def setUp(self):
        blocks = (REPO / "docs/boot-hab-signing.md").read_text(encoding="utf-8").split("```")[1::2]
        lines = "".join(blocks).replace("\\\n", " ").splitlines()
        self.signings = [line for line in lines if "hab_sign_image.py sign " in line]
        self.lines = lines

    def test_the_emmc_input_is_the_bootable_image_that_the_tool_names(self):
        inputs = [line.split(" sign ")[1].split()[0] for line in self.signings if "--medium emmc" in line]
        self.assertEqual(["mcuboot.bootable.bin"], inputs)
        self.assertIn(" mcuboot.bootable.bin ", tool.__doc__)

    def test_nor_and_emmc_signings_write_the_same_name_into_their_own_folder(self):
        outputs = {medium: {re.search(r'-o "([^"]+)"', line).group(1) for line in self.signings
                            if f"--medium {medium}" in line and "--unlock-srk-revocation" not in line}
                   for medium in ("nor", "emmc")}
        self.assertEqual({"nor": {"$OUT/nor/mcuboot.hab-signed.bin"}, "emmc": {"$OUT/emmc/mcuboot.hab-signed.bin"}},
                         outputs)

    def test_extract_overwrites_no_signed_image_and_its_copies_are_the_ones_verified(self):
        extract = [line for line in self.lines if "make_boot_partition_image.py extract " in line]
        self.assertEqual(1, len(extract))
        copies = re.findall(r'--(?:primary|secondary) "([^"]+)"', extract[0])
        self.assertEqual(2, len(set(copies)))
        usage = (REPO / "zephyr/boot/make_boot_partition_image.py").read_text(encoding="utf-8")
        inputs = re.search(r"^  make <([^>]+)> <([^>]+)>", usage, re.MULTILINE).groups()
        signed = {re.search(r'-o "([^"]+)"', line).group(1) for line in self.signings}
        signed |= {f"$OUT/emmc/{name}" for name in inputs}
        self.assertEqual(set(), set(copies) & signed)
        # extract creates no folder, so the page must, before it.
        for folder in {copy.rpartition("/")[0] for copy in copies}:
            self.assertIn(f'mkdir -p "{folder}"', self.lines[:self.lines.index(extract[0])])
        for copy in copies:
            self.assertTrue(any(f'hab_verify_image.py "{copy}"' in line for line in self.lines), copy)


class ToolOutputGuard(unittest.TestCase):
    """SPSDK output that holds a PEM private key never reaches the console or a log."""

    def run_printing(self, text):
        return tool._run([sys.executable, "-c", f"print({text!r})"])

    def test_each_pem_private_key_header_is_withheld(self):
        for label in ("PRIVATE KEY", "RSA PRIVATE KEY", "ENCRYPTED PRIVATE KEY", "EC PRIVATE KEY"):
            with self.subTest(label=label):
                code, out = self.run_printing(f"saved\n-----BEGIN {label}-----\nMIIE\n-----END {label}-----")
                self.assertEqual(0, code)
                self.assertNotIn("MIIE", out)
                self.assertIn("withheld", out)

    def test_other_output_passes_through(self):
        code, out = self.run_printing("-----BEGIN CERTIFICATE-----\nkeys/CSF1_1_key.pem written")
        self.assertEqual(0, code)
        self.assertIn("CSF1_1_key.pem written", out)


# The signing tests that need the pinned SPSDK are in hab_sign_image_spsdk/test_hab_signing.py, where
# the hab-signing CI check selects them.


if __name__ == "__main__":
    unittest.main()
