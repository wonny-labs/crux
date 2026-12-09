#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tests of zephyr/boot/hab_verify_image.py that need only the standard library.

The verifier reads the CSF of a HAB-signed image and refuses, before any cryptographic step, an image
with no CSF, a CSF it cannot read, a CSF command it does not know, an image signature that leaves part
of the image uncovered, and an SRK table whose hash differs from the expected one. These tests use the
synthetic CSF of tests/build/test_hab_sign_image.py, whose certificates and signatures are shaped like
the real ones but are not valid; so every case here must fail before the signatures are checked.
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


def set_command_tag(image, medium, index, tag):
    """A copy of image whose CSF command number index (from 0) has the given tag."""
    data = bytearray(image)
    csf = struct.unpack_from("<I", data, IVT[medium] + 24)[0] - START[medium]
    offset = csf + 4
    for _ in range(index):
        offset += struct.unpack_from(">H", data, offset + 1)[0]
    data[offset] = tag
    return bytes(data)


class RefusedBeforeCryptography(unittest.TestCase):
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
        self.assert_fails(self.run(image), "unexpected CSF command 0xcc")

    def test_commands_out_of_the_srk_csfk_csf_order_are_refused(self):
        image = set_command_tag(signed_shape(), "nor", 2, 0xBE)  # an Install Key where the CSF is authenticated
        self.assert_fails(self.run(image), "order")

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

    def test_uncovered_bytes_that_are_not_fill_are_refused(self):
        data = bytearray(signed_shape())
        # Between the IVT and boot data block (0x40 bytes) and the payload block at the load offset.
        data[IVT["nor"] + 0x80] = 0x5A
        self.assert_fails(self.run(bytes(data)), "not covered by the image signature")

    def test_a_block_outside_the_file_is_refused(self):
        start, ivt, load = START["nor"], IVT["nor"], LOAD["nor"]
        image = signed_shape(blocks=[(start + ivt, 0x40), (start + load, 0x100000)])
        self.assert_fails(self.run(image), "outside the file")


class Usage(unittest.TestCase):
    def setUp(self):
        self.run = Run(self)

    def test_an_srk_hash_that_is_not_64_hex_digits_is_a_usage_error(self):
        for value in ("", "00" * 31, "zz" * 32, "00" * 33):
            with self.subTest(value=value):
                code, _, err = self.run(signed_shape(), srk_hash=value)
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
