#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tests of zephyr/boot/hab_sign_image.py, the offline HAB signing step for a Zephyr-built MCUboot image.

The classes CsfInspection, ZephyrHeader and PathGuards use synthetic images built below and the
standard library only, so they run everywhere. ThrowawaySigning needs `nxpcrypto` and `nxpimage` from
SPSDK 3.13.0 on PATH (tests/target/hab-requirements.txt): it creates throwaway RSA-3072 and RSA-2048
key sets in a temporary directory outside the repository, signs Zephyr-shaped NOR and eMMC images with
each, checks the results and deletes everything. It is skipped without SPSDK unless CRUX_REQUIRE_SPSDK=1.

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

REPO = Path(__file__).resolve().parents[2]
TOOL = REPO / "zephyr/boot/hab_sign_image.py"
EMMC_TOOL = REPO / "zephyr/boot/make_emmc_boot_image.py"
CHECKER = REPO / "tests/target/check_hab_structure.py"
REQUIRED = os.environ.get("CRUX_REQUIRE_SPSDK") == "1"
HAVE_SPSDK = bool(shutil.which("nxpimage") and shutil.which("nxpcrypto"))


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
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
             blocks=()):
    """A CSF laid out as SPSDK 3.13.0 writes it: header, five commands, then the key and signature data."""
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
        struct.pack(">BHB4BI", 0xBE, 12, 0x00, 0x03, 0x17, 0, 0, offsets[0]),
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


class ParseLimit(unittest.TestCase):
    """SPSDK 3.13.0 `hab parse` looks for the vector table only at fixed container offsets
    (spsdk/image/hab/segments/seg_app.py), and the eMMC MCUboot's sits at container offset 0x1c00."""

    LIMIT = "SPSDKParsingError: SPSDK: Application offset could not be found\nSee debug log file: x"

    def test_only_the_emmc_application_search_failure_is_a_known_limit(self):
        self.assertTrue(tool.parse_limit_known("emmc", self.LIMIT))
        self.assertFalse(tool.parse_limit_known("nor", self.LIMIT))
        self.assertFalse(tool.parse_limit_known("emmc", "SPSDKParsingError: SPSDK: Invalid CSF header"))
        self.assertFalse(tool.parse_limit_known("emmc", self.LIMIT + "\nSPSDKError: another failure"))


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


# --- Signing with the pinned SPSDK ----------------------------------------------------------------

@unittest.skipUnless(HAVE_SPSDK or REQUIRED,
                     "SPSDK (nxpimage, nxpcrypto) is not installed; see tests/target/hab-requirements.txt")
class ThrowawaySigning(unittest.TestCase):
    SIZES = (3072, 2048)

    @classmethod
    def setUpClass(cls):
        if not HAVE_SPSDK:
            raise AssertionError("CRUX_REQUIRE_SPSDK=1 but nxpimage or nxpcrypto is not on PATH")
        cls.checker = load("check_hab_structure_sign_image", CHECKER)
        cls._tmp = tempfile.TemporaryDirectory(prefix="crux-hab-throwaway-")
        cls.addClassCleanup(cls._tmp.cleanup)
        cls.work = Path(cls._tmp.name).resolve()
        if tool.git_work_tree(cls.work) is not None:
            raise AssertionError("the throwaway key directory must be outside every Git work tree")
        for bits in cls.SIZES:
            if tool.main(["keys", "-o", str(cls.work / f"rsa{bits}"), "--key-size", str(bits)]) != 0:
                raise AssertionError(f"creating the RSA-{bits} key set failed")
        cls.inputs = {"nor": zephyr_image("nor"), "emmc": zephyr_image("emmc")}
        for medium, data in cls.inputs.items():
            (cls.work / f"{medium}.bin").write_bytes(data)

    def sign(self, medium, bits, keys_bits=None):
        output = self.work / f"{medium}-rsa{bits}.signed.bin"
        code = tool.main(["sign", str(self.work / f"{medium}.bin"), "--medium", medium,
                          "--keys", str(self.work / f"rsa{keys_bits or bits}"), "--key-size", str(bits),
                          "-o", str(output)])
        return code, output

    def test_each_set_signs_each_medium_with_its_key_size(self):
        for medium in ("nor", "emmc"):
            for bits in self.SIZES:
                with self.subTest(medium=medium, bits=bits):
                    code, output = self.sign(medium, bits)
                    self.assertEqual(0, code)
                    signed = output.read_bytes()
                    report = self.checker.check_hab_structure(signed, medium, "present", dcd="present",
                                                              layout="image")
                    self.assertTrue(report["ok"], report)
                    self.assertIs(False, report["signature_verified"])
                    csf = tool.read_csf(signed, medium, "image")
                    self.assertEqual([], tool.key_size_problems(csf, bits))
                    other = 2048 if bits == 3072 else 3072
                    self.assertNotEqual([], tool.key_size_problems(csf, other))

    def test_the_prefix_payload_and_dcd_reproduce_byte_for_byte(self):
        for medium in ("nor", "emmc"):
            with self.subTest(medium=medium):
                code, output = self.sign(medium, 3072)
                self.assertEqual(0, code)
                signed, unsigned = output.read_bytes(), self.inputs[medium]
                load_offset = LOAD[medium]
                self.assertEqual(unsigned[:IVT[medium]], signed[:IVT[medium]])
                self.assertEqual(unsigned[load_offset:], signed[load_offset:len(unsigned)])
                parts = tool.split_image(unsigned, medium)
                dcd = struct.unpack_from("<I", signed, IVT[medium] + 12)[0] - START[medium]
                self.assertEqual(parts["dcd"], signed[dcd:dcd + len(parts["dcd"])])
                self.assertEqual(parts["entry"], struct.unpack_from("<I", signed, IVT[medium] + 4)[0])

    def test_the_emmc_parse_limit_is_reported_and_the_other_checks_run(self):
        output = self.work / "emmc-parse-note.signed.bin"
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = tool.main(["sign", str(self.work / "emmc.bin"), "--medium", "emmc", "--keys",
                              str(self.work / "rsa3072"), "--key-size", "3072", "-o", str(output)])
        self.assertEqual(0, code)
        self.assertIn("nxpimage hab parse cannot read this layout", err.getvalue())
        # The checks after the parse still decide: a wrong declared size is still refused.
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(1, tool.main(["sign", str(self.work / "emmc.bin"), "--medium", "emmc", "--keys",
                                           str(self.work / "rsa3072"), "--key-size", "2048", "-o",
                                           str(self.work / "emmc-wrong.bin")]))

    def test_the_emmc_image_stays_a_whole_number_of_sectors(self):
        code, output = self.sign("emmc", 2048)
        self.assertEqual(0, code)
        signed = output.read_bytes()
        self.assertEqual(0, len(signed) % 512)
        self.assertEqual(len(signed), struct.unpack_from("<I", signed, 0x400 + 0x20 + 4)[0])

    def test_inspect_command_reports_the_key_size(self):
        code, output = self.sign("nor", 2048)
        self.assertEqual(0, code)
        base = ["inspect", str(output), "--medium", "nor"]
        self.assertEqual(0, tool.main(base + ["--key-size", "2048"]))
        self.assertEqual(1, tool.main(base + ["--key-size", "3072"]))

    def test_controls_unsigned_input_and_zeroed_csf_pointer(self):
        for medium in ("nor", "emmc"):
            with self.subTest(medium=medium):
                unsigned = self.inputs[medium]
                self.assertTrue(self.checker.check_hab_structure(unsigned, medium, "absent")["ok"])
                code, output = self.sign(medium, 3072)
                self.assertEqual(0, code)
                zeroed = bytearray(output.read_bytes())
                struct.pack_into("<I", zeroed, IVT[medium] + 24, 0)
                report = self.checker.check_hab_structure(bytes(zeroed), medium, "present")
                self.assertFalse(report["ok"])

    def test_verification_rejects_a_changed_payload_byte(self):
        for medium in ("nor", "emmc"):
            with self.subTest(medium=medium):
                code, output = self.sign(medium, 3072)
                self.assertEqual(0, code)
                parts = tool.split_image(self.inputs[medium], medium)
                self.assertEqual([], tool.verify_signed(output.read_bytes(), parts, medium, 3072))
                changed = bytearray(output.read_bytes())
                changed[LOAD[medium] + 0x10] ^= 0xFF
                problems = tool.verify_signed(bytes(changed), parts, medium, 3072)
                self.assertIn("the payload differs from the input", problems)

    def test_verification_rejects_a_key_size_other_than_declared(self):
        code, output = self.sign("emmc", 3072)
        self.assertEqual(0, code)
        parts = tool.split_image(self.inputs["emmc"], "emmc")
        problems = tool.verify_signed(output.read_bytes(), parts, "emmc", 2048)
        self.assertTrue(any("not RSA-2048" in problem for problem in problems), problems)

    def test_a_declared_size_other_than_the_set_is_refused(self):
        code, output = self.sign("nor", 2048, keys_bits=3072)
        self.assertEqual(1, code)
        self.assertFalse(output.exists())

    def test_keys_stay_outside_the_repository(self):
        self.assertTrue(any((self.work / "rsa3072").rglob("*_key.pem")))
        tracked = subprocess.run(["git", "-C", str(REPO), "ls-files", "--others", "--cached", "--exclude-standard"],
                                 stdout=subprocess.PIPE, text=True, check=True).stdout.splitlines()
        self.assertEqual([], [p for p in tracked if p.endswith(("_key.pem", "_cert.pem", "srk_table.bin"))])


if __name__ == "__main__":
    unittest.main()
