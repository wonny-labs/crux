#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tests of zephyr/boot/hab_verify_image.py that need only the standard library.

The verifier reads the CSF of a HAB-signed image and refuses, before any cryptographic step, an image with no
CSF, a CSF it cannot read, a CSF command it does not know, a command whose format, flags, key slot or blocks
differ from the signing step's, an image signature that leaves part of the image uncovered, a boot data start
that disagrees with the self pointer, and an SRK table whose hash differs from the expected one. These tests use
the synthetic CSF of tests/build/test_hab_sign_image.py, whose certificates and signatures are shaped like the
real ones but are not valid; so every case here must fail before the signatures are checked. The exception is
BytesAfterTheCsfCommands, which replaces the signature functions to reach the last check.
The signature, certificate and chain checks need real signed images and are tested in
hab_verify_image_spsdk/test_hab_signing.py with the pinned SPSDK.
"""
import contextlib
import hashlib
import importlib.util
import io
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
VERIFIER = REPO / "zephyr/boot/hab_verify_image.py"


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


shared = load("test_hab_sign_image_shared_for_verify", REPO / "tests/build/test_hab_sign_image.py")
verifier = load("hab_verify_image_under_test", VERIFIER)
partition = load("make_boot_partition_image_for_verify", REPO / "zephyr/boot/make_boot_partition_image.py")
START, IVT, LOAD = shared.START, shared.IVT, shared.LOAD


def table_hash(table_record):
    """The SRK hash as SPSDK 3.14.1 SrkTable.export_fuses computes it: SHA-256 over the SHA-256 of each
    entry. Written here from that source so that the test does not reuse the verifier's code."""
    digests, offset, body = b"", 4, table_record
    while offset < len(body):
        length = struct.unpack_from(">H", body, offset + 1)[0]
        digests += hashlib.sha256(body[offset:offset + length]).digest()
        offset += length
    return hashlib.sha256(digests).digest()


FAKE_SRK_HASH = table_hash(shared.srk_table(3072)).hex()


class Run:
    """Runs the verifier's main with arguments and captures exit status, stdout and stderr."""

    def __init__(self, test):
        self.test = test
        self.tmp = tempfile.TemporaryDirectory(prefix="crux-hab-verify-")
        test.addCleanup(self.tmp.cleanup)

    def __call__(self, image, medium="nor", srk_hash=FAKE_SRK_HASH, extra=()):
        path = Path(self.tmp.name) / "image.bin"
        path.write_bytes(image)
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = verifier.main([str(path), "--medium", medium, "--srk-hash", srk_hash, *extra])
        return code, out.getvalue(), err.getvalue()


def signed_shape(medium="nor", **options):
    return shared.device_image(medium, shared.container(medium, **options))


def command_offset(image, medium, index):
    """The file offset of CSF command number index (from 0)."""
    offset = struct.unpack_from("<I", image, IVT[medium] + 24)[0] - START[medium] + 4
    for _ in range(index):
        offset += struct.unpack_from(">H", image, offset + 1)[0]
    return offset


def set_command_byte(image, medium, index, position, value):
    """A copy of image with byte number position of CSF command number index set to value."""
    data = bytearray(image)
    data[command_offset(image, medium, index) + position] = value
    return bytes(data)


def set_command_tag(image, medium, index, tag):
    """A copy of image whose CSF command number index (from 0) has the given tag."""
    return set_command_byte(image, medium, index, 0, tag)


def csf_from(commands, data, extra=b"", position=None):
    """A CSF with the given commands, each (tag, flags, four field bytes, index into data, blocks), followed by
    the records of data at 4-byte aligned offsets, as test_hab_sign_image.csf_blob lays them out. extra holds raw
    command bytes that go before command number position, or after the last command."""
    size = sum(12 + 8 * len(blocks) for *_, blocks in commands) + len(extra)
    offsets, offset = [], 4 + size
    for item in data:
        offsets.append(offset)
        offset += len(item) + (-len(item) % 4)
    packed = [struct.pack(">BHB4BI", tag, 12 + 8 * len(blocks), flags, *fields, offsets[index])
              + b"".join(struct.pack(">II", a, n) for a, n in blocks)
              for tag, flags, fields, index, blocks in commands]
    packed.insert(len(packed) if position is None else position, extra)
    body = b"".join(packed)
    blob = bytearray(struct.pack(">BHB", 0xD4, 4 + size, 0x42) + body)
    for item, at in zip(data, offsets):
        blob += bytes(at - len(blob)) + item
    return bytes(blob)


def nor_image_with_csf(csf):
    """A NOR device image laid out as test_hab_sign_image.container and device_image make it, with this CSF."""
    start, ivt, load, csf_offset = START["nor"], IVT["nor"], LOAD["nor"], 0x2000
    data = bytearray(csf_offset) + csf
    data += bytes(-len(data) % 0x200)
    struct.pack_into("<4s7I", data, 0, bytes.fromhex("d1002040"), start + load + 1, 0, 0, start + ivt + 0x20,
                     start + ivt, start + ivt + csf_offset, 0)
    struct.pack_into("<III", data, 0x20, start, ivt + len(data), 0)
    return shared.device_image("nor", bytes(data))


def image_with_blocks(csf_blocks, image_blocks, extra=b"", position=None):
    """The five commands of the signing step, with these blocks on the Authenticate CSF and the image
    Authenticate Data commands, and with the raw command bytes extra as csf_from places them."""
    data = [shared.srk_table(3072), shared.record(0xD7, 0x42, shared.certificate(3072)),
            shared.record(0xD8, 0x42, shared.cms(384)), shared.record(0xD7, 0x42, shared.certificate(3072)),
            shared.record(0xD8, 0x42, shared.cms(384))]
    commands = [(0xBE, 0x00, (0x03, 0x17, 0, 0), 0, ()), (0xBE, 0x02, (0x09, 0x00, 0, 1), 1, ()),
                (0xCA, 0x00, (1, 0xC5, 0, 0), 2, csf_blocks), (0xBE, 0x00, (0x09, 0x00, 0, 2), 3, ()),
                (0xCA, 0x00, (2, 0xC5, 0, 0), 4, image_blocks)]
    return nor_image_with_csf(csf_from(commands, data, extra, position))


# The one Unlock command that a revocation image carries, written out field by field from public sources:
# tag HAB_CMD_UNLK 0xB2, big-endian length 8, engine HAB_ENG_OCOTP 0x21, then the 32-bit big-endian feature word
# HAB_OCOTP_UNLOCK_SRK_REVOKE 0x02 (NXP Code Signing Tool source, BSD-3-Clause, hab_types.h and csf_cmd_misc.c;
# SPSDK 3.14.1 spsdk/image/hab/commands/cmd_unlock.py and hab_header.py).
SRK_REVOCATION = bytes([0xB2]) + bytes([0x00, 0x08]) + bytes([0x21]) + bytes([0x00, 0x00, 0x00, 0x02])


def unlock(engine=0x21, features=0x02, tail=b"", length=None):
    """An Unlock command for this engine and feature word, followed by tail, such as a UID."""
    size = 8 + len(tail) if length is None else length
    return struct.pack(">BHBI", 0xB2, size, engine, features) + tail


def image_with_unlock(extra=SRK_REVOCATION, position=None):
    """The synthetic signed image of signed_shape() with raw command bytes added to its CSF."""
    start, ivt, load = START["nor"], IVT["nor"], LOAD["nor"]
    return image_with_blocks((), [(start + ivt, 0x40), (start + load, 0x1000)], extra, position)


# Byte positions inside a CSF command: 3 flags, then the four field bytes.
FLAGS, FIELD1, FIELD2, FIELD3, FIELD4 = 3, 4, 5, 6, 7


def image_with_extra_pair():
    """The five commands of the signing step plus a second Install Key and Authenticate Data pair."""
    start, ivt, load = START["nor"], IVT["nor"], LOAD["nor"]
    blocks = [(start + ivt, 0x40), (start + load, 0x1000)]
    data = [shared.srk_table(3072), shared.record(0xD7, 0x42, shared.certificate(3072)),
            shared.record(0xD8, 0x42, shared.cms(384)), shared.record(0xD7, 0x42, shared.certificate(3072)),
            shared.record(0xD8, 0x42, shared.cms(384)), shared.record(0xD7, 0x42, shared.certificate(3072)),
            shared.record(0xD8, 0x42, shared.cms(384))]
    commands = [(0xBE, 0x00, (0x03, 0x17, 0, 0), 0, ()), (0xBE, 0x02, (0x09, 0x00, 0, 1), 1, ()),
                (0xCA, 0x00, (1, 0xC5, 0, 0), 2, ()), (0xBE, 0x00, (0x09, 0x00, 0, 2), 3, ()),
                (0xCA, 0x00, (2, 0xC5, 0, 0), 4, blocks), (0xBE, 0x00, (0x09, 0x00, 2, 3), 5, ()),
                (0xCA, 0x00, (3, 0xC5, 0, 0), 6, blocks)]
    return nor_image_with_csf(csf_from(commands, data))


class FailLine(unittest.TestCase):
    """Runs the verifier and checks its one FAIL line. It holds no test itself."""

    def setUp(self):
        self.run = Run(self)

    def assert_fails(self, result, phrase):
        code, out, err = result
        self.assertEqual(1, code, err)
        self.assertEqual("", out)
        lines = err.strip().splitlines()
        self.assertEqual(1, len(lines), err)
        self.assertTrue(lines[0].startswith("FAIL: "), err)
        self.assertIn(phrase, lines[0])
        self.assertIn("do not release", lines[0])


class RefusedBeforeCryptography(FailLine):
    def test_an_unsigned_image_has_no_csf(self):
        for medium in ("nor", "emmc"):
            with self.subTest(medium=medium):
                self.assert_fails(self.run(shared.zephyr_image(medium), medium), "no CSF")

    def test_a_zeroed_csf_pointer_is_no_csf(self):
        data = bytearray(signed_shape())
        struct.pack_into("<I", data, IVT["nor"] + 24, 0)
        self.assert_fails(self.run(bytes(data)), "no CSF")

    def test_a_csf_pointer_beyond_the_file_is_refused(self):
        data = bytearray(signed_shape())
        struct.pack_into("<I", data, IVT["nor"] + 24, START["nor"] + len(data) + 0x100)
        self.assert_fails(self.run(bytes(data)), "CSF")

    def test_a_csf_header_with_another_tag_is_refused(self):
        data = bytearray(signed_shape())
        csf = struct.unpack_from("<I", data, IVT["nor"] + 24)[0] - START["nor"]
        data[csf] = 0x00
        self.assert_fails(self.run(bytes(data)), "CSF header")

    def test_a_truncated_csf_is_refused(self):
        data = signed_shape()
        csf = struct.unpack_from("<I", data, IVT["nor"] + 24)[0] - START["nor"]
        self.assert_fails(self.run(data[:csf + 20]), "CSF")

    def test_a_medium_whose_ivt_offset_does_not_match_is_refused(self):
        self.assert_fails(self.run(signed_shape("nor"), "emmc"), "IVT")

    def test_an_unknown_csf_command_is_refused(self):
        image = set_command_tag(signed_shape(), "nor", 3, 0xCC)  # 0xCC: a Write Data command in HAB
        self.assert_fails(self.run(image), "unexpected CSF command 0xcc at CSF offset 0x28; only Install Key and "
                                           "Authenticate Data are accepted")

    def test_commands_out_of_the_srk_csfk_csf_order_are_refused(self):
        image = set_command_tag(signed_shape(), "nor", 2, 0xBE)  # an Install Key where the CSF is authenticated
        self.assert_fails(self.run(image), "order")

    def test_the_builder_reproduces_the_five_command_csf(self):
        """Guard for the builder of the next test: with the same five commands it writes the same CSF."""
        start, ivt, load = START["nor"], IVT["nor"], LOAD["nor"]
        expected = shared.csf_blob(3072, blocks=[(start + ivt, 0x40), (start + load, 0x1000)])
        five = csf_from([(0xBE, 0x00, (0x03, 0x17, 0, 0), 0, ()), (0xBE, 0x02, (0x09, 0x00, 0, 1), 1, ()),
                         (0xCA, 0x00, (1, 0xC5, 0, 0), 2, ()), (0xBE, 0x00, (0x09, 0x00, 0, 2), 3, ()),
                         (0xCA, 0x00, (2, 0xC5, 0, 0), 4, [(start + ivt, 0x40), (start + load, 0x1000)])],
                        [shared.srk_table(3072), shared.record(0xD7, 0x42, shared.certificate(3072)),
                         shared.record(0xD8, 0x42, shared.cms(384)), shared.record(0xD7, 0x42, shared.certificate(3072)),
                         shared.record(0xD8, 0x42, shared.cms(384))])
        self.assertEqual(expected, five)
        self.assertEqual(signed_shape(), nor_image_with_csf(five))
        self.assertEqual(signed_shape(), image_with_blocks((), [(start + ivt, 0x40), (start + load, 0x1000)]))

    def test_a_second_install_key_and_authenticate_pair_is_refused(self):
        self.assert_fails(self.run(image_with_extra_pair()), "order")

    def test_an_img_key_installed_from_a_slot_other_than_the_srk_is_refused(self):
        image = set_command_byte(signed_shape(), "nor", 3, 6, 2)  # the source slot of the IMG Install Key
        self.assert_fails(self.run(image), "from slot 0")

    def assert_field_refused(self, index, cases, phrase):
        for name, position, value in cases:
            with self.subTest(field=name):
                self.assert_fails(self.run(set_command_byte(signed_shape(), "nor", index, position, value)), phrase)

    def test_an_install_srk_with_another_format_flag_hash_or_slot_is_refused(self):
        self.assert_field_refused(0, [("format", FIELD1, 0x09), ("flags", FLAGS, 0x02),
                                      ("hash algorithm", FIELD2, 0x00), ("target slot", FIELD4, 1)],
                                  "not an Install SRK with SHA-256 into key slot 0")

    def test_an_install_csfk_with_another_format_flag_or_slot_is_refused(self):
        self.assert_field_refused(1, [("format", FIELD1, 0x03), ("flags", FLAGS, 0x00),
                                      ("source slot", FIELD3, 1), ("target slot", FIELD4, 2)],
                                  "not an Install CSFK of an X.509 certificate into key slot 1")

    def test_an_authenticate_csf_with_another_flag_format_or_key_is_refused(self):
        self.assert_field_refused(2, [("flags", FLAGS, 0x01), ("format", FIELD2, 0x00), ("key slot", FIELD1, 2)],
                                  "is not an Authenticate CSF without blocks")

    def test_an_authenticate_csf_with_blocks_is_refused(self):
        start, ivt, load = START["nor"], IVT["nor"], LOAD["nor"]
        blocks = [(start + ivt, 0x40), (start + load, 0x1000)]
        self.assert_fails(self.run(image_with_blocks(blocks, blocks)), "is not an Authenticate CSF without blocks")

    def test_an_img_install_key_with_another_format_flag_or_target_slot_is_refused(self):
        self.assert_field_refused(3, [("format", FIELD1, 0x03), ("flags", FLAGS, 0x02), ("target slot", FIELD4, 6)],
                                  "does not install an X.509 IMG key into slots 2 to 5")

    def test_an_image_authenticate_data_with_another_flag_format_or_key_is_refused(self):
        self.assert_field_refused(4, [("flags", FLAGS, 0x01), ("format", FIELD2, 0x00), ("key slot", FIELD1, 3)],
                                  "is not an image Authenticate Data with blocks")

    def test_an_image_authenticate_data_without_blocks_is_refused(self):
        self.assert_fails(self.run(image_with_blocks((), ())), "is not an image Authenticate Data with blocks")

    def test_an_install_srk_index_beyond_the_table_is_refused(self):
        image = set_command_byte(signed_shape(), "nor", 0, FIELD3, 4)  # the table holds SRK 0 to 3
        self.assert_fails(self.run(image), "selects SRK 4, but the table holds 4")

    def test_an_image_that_installs_another_srk_than_expected_is_refused(self):
        for index, expected in ((1, None), (1, "0"), (0, "1"), (3, "2")):
            with self.subTest(index=index, expected=expected):
                extra = () if expected is None else ("--srk-index", expected)
                image = set_command_byte(signed_shape(), "nor", 0, FIELD3, index)
                self.assert_fails(self.run(image, extra=extra),
                                  f"Install SRK selects SRK {index}, not the expected SRK {expected or 0}")

    def test_the_expected_srk_index_lets_its_image_reach_the_signature_checks(self):
        """With --srk-index 1 an SRK 1 image passes every check before the cryptographic ones. The synthetic
        certificates are not valid, so the run still fails, or stops for lack of `cryptography`."""
        image = set_command_byte(signed_shape(), "nor", 0, FIELD3, 1)
        code, out, err = self.run(image, extra=("--srk-index", "1"))
        self.assertIn(code, (1, 2), err)
        self.assertNotIn("Install SRK selects", err)
        self.assertEqual("", out)

    def test_an_srk_table_hash_other_than_the_expected_one_is_refused(self):
        other = hashlib.sha256(b"another root of trust").hexdigest()
        self.assert_fails(self.run(signed_shape(), srk_hash=other), "SRK table hash")

    def test_an_image_signature_that_leaves_the_ivt_uncovered_is_refused(self):
        start, load = START["nor"], LOAD["nor"]
        image = signed_shape(blocks=[(start + load, 0x1000)])
        self.assert_fails(self.run(image), "not covered by the image signature")

    def test_an_image_signature_that_leaves_the_entry_uncovered_is_refused(self):
        start, ivt = START["nor"], IVT["nor"]
        image = signed_shape(blocks=[(start + ivt, 0x40)])
        self.assert_fails(self.run(image), "not covered by the image signature")

    def test_an_image_signature_that_leaves_the_boot_data_uncovered_is_refused(self):
        start, ivt, load = START["nor"], IVT["nor"], LOAD["nor"]
        image = signed_shape(blocks=[(start + ivt, 0x20), (start + load, 0x1000)])  # the IVT only, not 0x20 on
        self.assert_fails(self.run(image), "the boot data [")

    def test_an_image_signature_that_leaves_the_dcd_uncovered_is_refused(self):
        start, ivt = START["nor"], IVT["nor"]
        data = bytearray(signed_shape())
        struct.pack_into("<I", data, ivt + 12, start + ivt + 0x30)  # the IVT's DCD pointer
        data[ivt + 0x30:ivt + 0x30 + len(shared.DCD)] = shared.DCD  # 24 bytes; the first block ends at 0x40
        self.assert_fails(self.run(bytes(data)), "the DCD [")

    def test_a_boot_data_start_other_than_the_address_of_file_offset_0_is_refused(self):
        """The ROM loads the image to the boot data start; the CSF names addresses counted from the self pointer."""
        for medium in ("nor", "emmc"):
            for delta in (-0x1000, -4, 4, 0x1000):
                with self.subTest(medium=medium, delta=delta):
                    data = bytearray(signed_shape(medium))
                    struct.pack_into("<I", data, IVT[medium] + 0x20, START[medium] + delta)
                    self.assert_fails(self.run(bytes(data), medium),
                                      f"the boot data start {hex(START[medium] + delta)} is not {hex(START[medium])}")

    def test_the_boot_data_start_is_read_where_the_boot_data_pointer_says(self):
        """The ROM follows the pointer, so a correct start in the usual place does not hide another one."""
        start, ivt = START["nor"], IVT["nor"]
        data = bytearray(signed_shape())
        struct.pack_into("<I", data, ivt + 16, start + ivt + 0x30)
        struct.pack_into("<3I", data, ivt + 0x30, start + 0x2000, len(data), 0)
        self.assert_fails(self.run(bytes(data)), "the boot data start 0x60002000 is not 0x60000000")

    def test_a_boot_data_pointer_outside_the_file_is_refused(self):
        start, ivt = START["nor"], IVT["nor"]
        end = start + len(signed_shape())
        for name, pointer in (("zero", 0), ("below the image", start - 4), ("at the end", end - 8)):
            with self.subTest(pointer=name):
                data = bytearray(signed_shape())
                struct.pack_into("<I", data, ivt + 16, pointer)
                self.assert_fails(self.run(bytes(data)), f"the boot data pointer {hex(pointer)} lies outside the file")

    def test_uncovered_bytes_that_are_not_fill_are_refused(self):
        data = bytearray(signed_shape())
        # Between the IVT and boot data block (0x40 bytes) and the payload block at the load offset.
        data[IVT["nor"] + 0x80] = 0x5A
        self.assert_fails(self.run(bytes(data)), "not covered by the image signature")

    def test_a_block_outside_the_file_is_refused(self):
        start, ivt, load = START["nor"], IVT["nor"], LOAD["nor"]
        image = signed_shape(blocks=[(start + ivt, 0x40), (start + load, 0x100000)])
        self.assert_fails(self.run(image), "outside the file")


def csf_end(image, medium):
    """The file offset after the last record of a CSF of signed_shape(): the image signature."""
    csf = struct.unpack_from("<I", image, IVT[medium] + 24)[0] - START[medium]
    record = csf + struct.unpack_from(">I", image, command_offset(image, medium, 4) + 8)[0]
    return record + struct.unpack_from(">H", image, record + 1)[0]


SHA256, SHA512 = shared.SHA256_OID, shared.der(0x06, bytes.fromhex("608648016503040203"))
ISSUER = shared.seq(shared.der(0x31, shared.seq(shared.der(0x06, b"\x55\x04\x03"), shared.der(0x0C, b"SRK"))))
SIGNER_ID = shared.seq(ISSUER, shared.integer(b"\x07"))


def cms(version=1, digests=(SHA256,), after_content=(), after_signers=(), signer_version=1, signer=SIGNER_ID,
        after_signature=(), content_tag=0x06, tail=b""):
    """A CMS SignedData in the one form that the verifier reads (RFC 5652 sections 5.1 and 5.3). The options
    change a field, or add elements where the RFC allows an optional field."""
    der, seq, integer = shared.der, shared.seq, shared.integer
    attributes = [seq(der(0x06, verifier.OID_CONTENT_TYPE), der(0x31, der(0x06, verifier.OID_DATA))),
                  seq(der(0x06, verifier.OID_MESSAGE_DIGEST), der(0x31, der(0x04, bytes(32))))]
    info = seq(integer(bytes([signer_version])), signer, seq(SHA256), der(0xA0, b"".join(attributes)),
               seq(shared.RSA_OID), der(0x04, b"\x22" * 384), *after_signature)
    signed = seq(integer(bytes([version])), der(0x31, b"".join(seq(item) for item in digests)),
                 seq(der(content_tag, verifier.OID_DATA)), *after_content, der(0x31, info), *after_signers)
    return seq(der(0x06, verifier.OID_SIGNED_DATA), der(0xA0, signed)) + tail


class BytesAfterTheCsfCommands(FailLine):
    """From the CSF to the end of the file: the CSF commands, the records they name, signed bytes or fill.

    This check runs after the signature checks. The synthetic keys and signatures are not valid and the
    `cryptography` package may be missing, so setUp replaces the three functions that need them. Everything else
    is the real code. hab_verify_image_spsdk/test_hab_signing.py runs the same cases on real signatures.
    """

    def setUp(self):
        super().setUp()
        for name in ("srk_public_key", "verify_certificate", "verify_cms"):
            patch = mock.patch.object(verifier, name)
            patch.start()
            self.addCleanup(patch.stop)

    def assert_passes(self, result):
        code, out, err = result
        self.assertEqual((0, ""), (code, err))
        self.assertTrue(out.startswith("PASS: "), out)

    def test_zero_or_erased_fill_after_the_last_record_passes(self):
        for medium in ("nor", "emmc"):
            image = signed_shape(medium)
            for name, data in (("as signed", image), ("more zeros", image + bytes(0x400)),
                               ("erased", image[:csf_end(image, medium)] + b"\xff" * 0x400)):
                with self.subTest(medium=medium, fill=name):
                    self.assert_passes(self.run(data, medium))

    def test_the_commands_of_a_revocation_image_pass(self):
        self.assert_passes(self.run(image_with_unlock(), extra=REVOCATION))

    def test_a_byte_that_is_not_fill_after_the_last_record_is_refused(self):
        for medium in ("nor", "emmc"):
            image = signed_shape(medium)
            for offset in (csf_end(image, medium), len(image) - 1):
                with self.subTest(medium=medium, offset=hex(offset)):
                    data = bytearray(image)
                    data[offset] = 0x5A
                    self.assert_fails(self.run(bytes(data), medium), f"the byte at offset {hex(offset)} is 0x5a and is "
                                                                     "neither signed nor part of the CSF")

    def test_a_byte_that_is_not_fill_between_two_records_is_refused(self):
        """No signature covers the bytes between the records, so they follow the same rule."""
        start, ivt, load_at = START["nor"], IVT["nor"], LOAD["nor"]
        blocks = [(start + ivt, 0x40), (start + load_at, 0x1000)]
        csf = bytearray(shared.csf_blob(3072, blocks=blocks))
        last = struct.unpack_from(">I", csf, 4 + 4 * 12 + 8)[0]  # the location of the image signature
        struct.pack_into(">I", csf, 4 + 4 * 12 + 8, last + 0x20)
        for gap, phrase in ((bytes(0x20), None), (bytes(0x1F) + b"\x5a", "is 0x5a and is neither signed")):
            with self.subTest(gap=gap[-1]):
                result = self.run(nor_image_with_csf(bytes(csf[:last]) + gap + bytes(csf[last:])))
                self.assert_passes(result) if phrase is None else self.assert_fails(result, phrase)

    def test_signed_bytes_after_the_csf_pass(self):
        start, ivt, load_at = START["nor"], IVT["nor"], LOAD["nor"]
        plain = signed_shape()
        blocks = [(start + ivt, 0x40), (start + load_at, 0x1000)]
        after = signed_shape(blocks=blocks + [(start + len(plain), 0x10)]) + b"\x5a" * 0x10
        self.assertEqual(len(plain) + 0x10, len(after))
        self.assert_passes(self.run(after))
        self.assert_fails(self.run(after + b"\x5a"), f"the byte at offset {hex(len(after))} is 0x5a")

    def test_a_record_that_overlaps_the_next_one_is_refused(self):
        for index in (1, 2, 3):
            with self.subTest(record=index):
                image = bytearray(signed_shape())
                csf = struct.unpack_from("<I", image, IVT["nor"] + 24)[0] - START["nor"]
                location, following = (struct.unpack_from(">I", image, command_offset(image, "nor", i) + 8)[0]
                                       for i in (index, index + 1))
                struct.pack_into(">H", image, csf + location + 1, following - location + 1)
                self.assert_fails(self.run(bytes(image)), "overlaps")

    def test_a_record_that_starts_inside_the_commands_is_refused(self):
        """The bytes D7 00 05 of the IMG Install Key, a hash byte that is not read and slot 5, read as a record."""
        image = bytearray(signed_shape())
        for index, position, value in ((3, FIELD2, 0xD7), (3, FIELD4, 5), (4, FIELD1, 5)):
            image[command_offset(image, "nor", index) + position] = value
        csf = struct.unpack_from("<I", image, IVT["nor"] + 24)[0] - START["nor"]
        old, following = (struct.unpack_from(">I", image, command_offset(image, "nor", i) + 8)[0] for i in (1, 2))
        image[csf + old:csf + following] = bytes(following - old)
        struct.pack_into(">I", image, command_offset(image, "nor", 1) + 8,
                         command_offset(image, "nor", 3) + FIELD2 - csf)
        self.assert_fails(self.run(bytes(image)), "overlaps")

    def test_only_fill_may_follow_the_cms_signature_in_its_record(self):
        for tail in (b"", bytes(3), b"\xff"):
            with self.subTest(tail=tail.hex()):
                self.assertEqual(b"\x22" * 384, verifier.parse_cms(cms(tail=tail))["signature"])
        with self.assertRaisesRegex(verifier.Refused, "bytes after the CMS signature"):
            verifier.parse_cms(cms(tail=b"\x00\x5a"))

    def test_a_cms_signature_with_another_field_than_the_signing_step_writes_is_refused(self):
        """No signature covers these fields, so a signature record could carry other data in them."""
        extra = shared.der(0x04, b"\x5a" * 0x4000)
        cases = [("certificates", {"after_content": [shared.der(0xA0, extra)]}, "SignedData has 5 fields, not 4"),
                 ("revocation lists", {"after_content": [shared.der(0xA1, extra)]}, "SignedData has 5 fields, not 4"),
                 ("both", {"after_content": [shared.der(0xA0, extra), shared.der(0xA1, extra)]},
                  "SignedData has 6 fields, not 4"),
                 ("a field after the signers", {"after_signers": [extra]}, "SignedData has 5 fields, not 4"),
                 ("unsigned attributes", {"after_signature": [shared.der(0xA1, extra)]}, "signer has 7 fields, not 6"),
                 ("a second digest algorithm", {"digests": (SHA256, SHA512)}, "digest algorithms are not SHA-256 alone"),
                 ("another digest algorithm", {"digests": (SHA512,)}, "digest algorithms are not SHA-256 alone"),
                 ("no digest algorithm", {"digests": ()}, "digest algorithms are not SHA-256 alone"),
                 ("SignedData version 3", {"version": 3}, "SignedData version is not 1"),
                 ("signer version 3", {"signer_version": 3}, "signer version is not 1")]
        for name, options, phrase in cases:
            with self.subTest(case=name):
                with self.assertRaisesRegex(verifier.Refused, phrase):
                    verifier.parse_cms(cms(**options))

    def test_a_content_type_that_is_not_an_object_identifier_is_refused(self):
        """RFC 5652 section 5.2: eContentType is an OBJECT IDENTIFIER. No signature covers its tag."""
        for tag in (0x04, 0x0C, 0x80, 0x86):
            with self.subTest(tag=hex(tag)):
                with self.assertRaisesRegex(verifier.Refused, "signed content type is not id-data"):
                    verifier.parse_cms(cms(content_tag=tag))

    def test_the_signer_identifier_must_name_the_verifying_certificate(self):
        der, seq, integer = shared.der, shared.seq, shared.integer
        tbs = seq(der(0xA0, integer(b"\x02")), integer(b"\x07"), seq(shared.RSA_OID), ISSUER)
        certificate = seq(tbs, seq(), der(0x03, b"\x00"))
        verifier.check_signer(verifier.parse_cms(cms()), certificate, "image")
        for name, signer in (("another serial number", seq(ISSUER, integer(b"\x08"))),
                             ("another issuer", seq(seq(), integer(b"\x07"))),
                             ("a further field", seq(ISSUER, integer(b"\x07"), der(0x04, b"\x5a" * 0x4000))),
                             ("a key identifier", der(0x80, b"\x5a" * 0x4000))):
            with self.subTest(signer=name):
                with self.assertRaisesRegex(verifier.Refused, "image signature names another signer"):
                    verifier.check_signer(verifier.parse_cms(cms(signer=signer)), certificate, "image")

    def test_a_boot_partition_image_with_two_copies_is_refused(self):
        copies = []
        for marker in (1, 2):
            copy = bytearray(signed_shape("emmc"))
            struct.pack_into("<5I", copy, 0x200, 0, 0, 0x00112233, 0x40, 0)  # the secondary image table
            copy[0x1400] = marker
            copies.append(bytes(copy))
        for copy in copies:
            self.assert_passes(self.run(copy, "emmc"))
        self.assert_fails(self.run(partition.assemble(*copies, 0x10000), "emmc"),
                          "make_boot_partition_image.py extract")


REVOCATION = ("--unlock-srk-revocation",)


class UnlockCommand(FailLine):
    """An Unlock command is refused, except the one of a revocation image when the caller asks for it."""

    def test_the_unlock_builder_writes_the_expected_bytes(self):
        """Guard for the refusals below: they differ from the accepted command only in what each test names."""
        self.assertEqual(SRK_REVOCATION, unlock())
        self.assertEqual(signed_shape(), image_with_unlock(b""))

    def test_every_unlock_is_refused_by_default(self):
        for name, extra in (("SRK revocation", SRK_REVOCATION), ("CAAM", unlock(engine=0x1D, features=1)),
                            ("a UID", unlock(features=1, tail=bytes(8)))):
            with self.subTest(unlock=name):
                self.assert_fails(self.run(image_with_unlock(extra)), "an Unlock command at CSF offset")

    def test_the_srk_revocation_unlock_reaches_the_signature_checks_with_the_flag(self):
        """Every check before the cryptographic ones passes. The synthetic keys are not valid, so the run still
        fails there, or stops for lack of `cryptography`."""
        code, out, err = self.run(image_with_unlock(), extra=REVOCATION)
        self.assertIn(code, (1, 2), err)
        self.assertRegex(err, "package `cryptography` is not installed|SRK 0 is not a valid|CSFK certificate")
        self.assertEqual("", out)

    def test_an_image_without_an_unlock_is_refused_with_the_flag(self):
        self.assert_fails(self.run(signed_shape(), extra=REVOCATION), "holds no Unlock command")

    def test_an_unlock_of_another_engine_is_refused_with_the_flag(self):
        for engine in (0x00, 0x0C, 0x1D, 0x1E, 0x20, 0x23, 0xFF):
            with self.subTest(engine=hex(engine)):
                self.assert_fails(self.run(image_with_unlock(unlock(engine=engine)), extra=REVOCATION),
                                  f"unlocks engine {hex(engine)}, not OCOTP")

    def test_other_or_additional_feature_bits_are_refused_with_the_flag(self):
        single_bits = [1 << bit for bit in range(32) if bit != 1]
        for features in [0, 0xFFFFFFFF, *single_bits, *(0x02 | bit for bit in single_bits)]:
            with self.subTest(features=hex(features)):
                self.assert_fails(self.run(image_with_unlock(unlock(features=features)), extra=REVOCATION),
                                  f"has the feature word {hex(features)}, not SRK revocation alone")

    def test_a_uid_or_another_length_is_refused_with_the_flag(self):
        cases = [("a UID", unlock(tail=bytes(range(8))), 16), ("a zero UID", unlock(tail=bytes(8)), 16),
                 ("one more word", unlock(tail=bytes(4)), 12), ("one more byte", unlock(tail=b"\x00"), 9),
                 ("no feature word", SRK_REVOCATION[:1] + b"\x00\x04\x21", 4),
                 ("a short feature word", SRK_REVOCATION[:1] + b"\x00\x07\x21" + bytes(3), 7)]
        for name, extra, length in cases:
            with self.subTest(case=name):
                self.assert_fails(self.run(image_with_unlock(extra), extra=REVOCATION), f"has length {length}, not 8")

    def test_an_unlock_length_beyond_the_commands_or_below_a_header_is_refused_with_the_flag(self):
        for length in (0, 3, 0x10, 0xFFFF):
            with self.subTest(length=length):
                self.assert_fails(self.run(image_with_unlock(unlock(length=length)), extra=REVOCATION),
                                  f"declares {length} bytes")

    def test_a_second_unlock_is_refused_with_the_flag(self):
        self.assert_fails(self.run(image_with_unlock(SRK_REVOCATION * 2), extra=REVOCATION),
                          "in this order: found Install Key, Install Key, Authenticate Data, Install Key, "
                          "Authenticate Data, Unlock, Unlock; do not release")
        self.assert_fails(self.run(image_with_unlock(SRK_REVOCATION + unlock(features=4)), extra=REVOCATION),
                          "has the feature word 0x4")

    def test_an_unlock_before_the_last_command_is_refused_with_the_flag(self):
        for position in range(5):
            with self.subTest(position=position):
                names = ["Install Key", "Install Key", "Authenticate Data", "Install Key", "Authenticate Data"]
                names.insert(position, "Unlock")
                self.assert_fails(self.run(image_with_unlock(position=position), extra=REVOCATION),
                                  f"in this order: found {', '.join(names)}; do not release")

    def test_the_other_checks_stay_in_force_with_the_flag(self):
        image = image_with_unlock()
        other = hashlib.sha256(b"another root of trust").hexdigest()
        self.assert_fails(self.run(image, srk_hash=other, extra=REVOCATION), "SRK table hash")
        self.assert_fails(self.run(set_command_byte(image, "nor", 0, FIELD3, 1), extra=REVOCATION),
                          "Install SRK selects SRK 1, not the expected SRK 0")
        self.assert_fails(self.run(set_command_tag(image, "nor", 3, 0xCC), extra=REVOCATION),
                          "unexpected CSF command 0xcc at CSF offset 0x28; only Install Key, Authenticate Data and the "
                          "SRK-revocation Unlock are accepted")
        self.assert_fails(self.run(set_command_byte(image, "nor", 4, FIELD1, 3), extra=REVOCATION),
                          "is not an image Authenticate Data with blocks")

    def test_an_abbreviated_flag_is_a_usage_error(self):
        for option in ("--u", "--unlock", "--unlock-srk"):
            with self.subTest(option=option):
                code, out, err = self.run(image_with_unlock(), extra=(option,))
                self.assertEqual(2, code, err)
                self.assertIn(f"unrecognized arguments: {option}", err)
                self.assertEqual("", out)

    def test_the_flag_takes_no_engine_or_feature(self):
        for extra in (("--unlock-srk-revocation=SCS",), ("--unlock-srk-revocation", "SCS")):
            with self.subTest(extra=extra):
                code, out, err = self.run(image_with_unlock(), extra=extra)
                self.assertEqual(2, code, err)
                self.assertIn("usage:", err)
                self.assertEqual("", out)


class Usage(unittest.TestCase):
    def setUp(self):
        self.run = Run(self)

    def test_an_srk_hash_that_is_not_64_hex_digits_is_a_usage_error(self):
        for value in ("", "00" * 31, "zz" * 32, "00" * 33):
            with self.subTest(value=value):
                code, _, err = self.run(signed_shape(), srk_hash=value)
                self.assertEqual(2, code, err)

    def test_an_srk_index_outside_0_to_3_is_a_usage_error(self):
        for value in ("4", "-1", "one"):
            with self.subTest(value=value):
                code, _, err = self.run(signed_shape(), extra=("--srk-index", value))
                self.assertEqual(2, code, err)

    def test_an_unreadable_image_is_exit_status_2(self):
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = verifier.main([str(REPO / "no-such-image.bin"), "--medium", "nor", "--srk-hash", FAKE_SRK_HASH])
        self.assertEqual(2, code)
        self.assertIn("no-such-image.bin", err.getvalue())

    def test_the_srk_table_hash_follows_the_spsdk_definition(self):
        table = shared.srk_table(2048)
        self.assertEqual(table_hash(table), verifier.srk_table_hash(table[4:]))


if __name__ == "__main__":
    unittest.main()
