#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tests of zephyr/boot/hab_fuse_record.py that need only the standard library.

The fuse record of a HAB key set holds the SRK hash, the number of SRKs and the SHA-256 of each SRK
table entry. These tests write records from the synthetic SRK tables of tests/build/test_hab_sign_image.py
and check the record, its refusals, and the refusals of the verify step that come before a signature
check. The verify step on real signed images is tested in hab_fuse_record_spsdk/test_hab_signing.py
with the pinned SPSDK.
"""
import contextlib
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
TOOL = REPO / "zephyr/boot/hab_fuse_record.py"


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


shared = load("test_hab_sign_image_shared_for_fuse_record", REPO / "tests/build/test_hab_sign_image.py")
tool = load("hab_fuse_record_under_test", TOOL)

# The fields of a record, and nothing else: no fuse position, word, bank or address.
FIELDS = {"record", "version", "srk_hash", "srk_count", "srk_entry_sha256"}


def entries(table_record):
    """The raw bytes of each entry of an SRK table record, read here from the HAB layout (tag, big-endian
    length, parameter) so that the test does not reuse the tool's parser."""
    found, offset = [], 4
    while offset < len(table_record):
        length = struct.unpack_from(">H", table_record, offset + 1)[0]
        found.append(table_record[offset:offset + length])
        offset += length
    return found


def table_with_moduli(count, seed):
    """An RSA-3072 SRK table of `count` entries whose moduli differ by seed, so that two sets differ."""
    items = b""
    for index in range(count):
        mod = bytes([0xC0 | seed, index]) + bytes([0x5A ^ seed]) * 382
        body = bytes(3) + struct.pack(">BHH", 0, len(mod), 3) + mod + b"\x01\x00\x01"
        items += shared.record(0xE1, 0x21, body)
    return shared.record(0xD7, 0x40, items)


class Run:
    """Runs the tool's main and captures exit status, stdout and stderr."""

    def __init__(self, test):
        self.tmp = tempfile.TemporaryDirectory(prefix="crux-hab-fuse-record-")
        test.addCleanup(self.tmp.cleanup)
        self.work = Path(self.tmp.name)

    def __call__(self, *argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = tool.main([str(item) for item in argv])
        return code, out.getvalue(), err.getvalue()

    def write(self, table, name="record.json"):
        source = self.work / f"{name}.srk_table.bin"
        source.write_bytes(table)
        output = self.work / name
        return (*self("write", source, "-o", output), output)


class WriteRecord(unittest.TestCase):
    def setUp(self):
        self.run = Run(self)

    def test_the_record_holds_the_srk_hash_the_count_and_each_entry_digest(self):
        table = shared.srk_table(3072)
        code, out, err, path = self.run.write(table)
        self.assertEqual(0, code, err)
        record = json.loads(path.read_text())
        self.assertEqual(FIELDS, set(record))
        digests = [hashlib.sha256(entry).digest() for entry in entries(table)]
        self.assertEqual(hashlib.sha256(b"".join(digests)).hexdigest(), record["srk_hash"])
        self.assertEqual(4, record["srk_count"])
        self.assertEqual([digest.hex() for digest in digests], record["srk_entry_sha256"])
        self.assertEqual(1, record["version"])
        self.assertIn(record["srk_hash"], out)

    def test_a_table_of_one_srk_gives_a_count_of_one(self):
        code, _, err, path = self.run.write(shared.srk_table(3072, count=1))
        self.assertEqual(0, code, err)
        self.assertEqual(1, json.loads(path.read_text())["srk_count"])

    def test_two_key_sets_give_two_records(self):
        _, _, _, first = self.run.write(table_with_moduli(4, 1), "first.json")
        _, _, _, second = self.run.write(table_with_moduli(4, 2), "second.json")
        self.assertNotEqual(json.loads(first.read_text())["srk_hash"], json.loads(second.read_text())["srk_hash"])

    def test_neither_the_record_nor_the_output_holds_key_material_or_a_fuse_position(self):
        table = table_with_moduli(4, 3)
        code, out, err, path = self.run.write(table)
        self.assertEqual(0, code, err)
        text = path.read_text() + out + err
        for entry in entries(table):
            modulus_length = struct.unpack_from(">H", entry, 8)[0]
            modulus = entry[12:12 + modulus_length]
            self.assertNotIn(modulus.hex(), text.lower())
            self.assertNotIn(modulus[:16].hex(), text.lower())
        self.assertNotIn("PRIVATE", text)
        # The record names no fuse position. (Only the record is read here: the output names a temporary
        # path, whose random letters could hold any of these.)
        for word in ("BEGIN", "OTP", "fuse word", "bank", "0x"):
            with self.subTest(word=word):
                self.assertNotIn(word.lower(), path.read_text().lower())

    def test_an_existing_record_is_not_overwritten(self):
        _, _, _, path = self.run.write(shared.srk_table(3072))
        before = path.read_bytes()
        code, _, err, _ = self.run.write(table_with_moduli(4, 4))
        self.assertEqual(1, code)
        self.assertIn("exists", err)
        self.assertEqual(before, path.read_bytes())

    def test_a_file_that_is_not_an_srk_table_is_refused(self):
        table = bytearray(shared.srk_table(3072))
        cases = {"another tag": bytes([0xD8]) + bytes(table[1:]),
                 "five SRKs": table_with_moduli(5, 5),
                 "no SRK": shared.record(0xD7, 0x40, b""),
                 "cut": bytes(table[:100]),
                 "trailing bytes": bytes(table) + b"\x00" * 4}
        for name, data in cases.items():
            with self.subTest(case=name):
                code, out, err, path = self.run.write(data, f"{name}.json")
                self.assertEqual(1, code, out)
                self.assertTrue(err.startswith("refused: "), err)
                self.assertFalse(path.exists())

    def test_a_table_whose_entries_are_not_whole_rsa_keys_is_refused(self):
        """Every entry carries the RSA tag, so only a check of each entry's key finds these."""
        def entry(modulus, exponent=b"\x01\x00\x01", declared=None):
            lengths = declared or (len(modulus), len(exponent))
            return shared.record(0xE1, 0x21, bytes(3) + struct.pack(">BHH", 0, *lengths) + modulus + exponent)

        good = entries(shared.srk_table(3072, count=1))[0]
        cases = {"no key": entry(b"", b""),
                 "no exponent": entry(shared.modulus(3072)[1:], b""),
                 "key lengths beyond the entry": entry(shared.modulus(3072)[1:], declared=(384, 4)),
                 "too short for the key lengths": shared.record(0xE1, 0x21, bytes(4)),
                 "RSA-1024": entry(shared.modulus(1024)[1:])}
        for name, bad in cases.items():
            with self.subTest(case=name):
                code, out, err, path = self.run.write(shared.record(0xD7, 0x40, good + bad), f"{name}.json")
                self.assertEqual(1, code, out)
                self.assertTrue(err.startswith("refused: "), err)
                self.assertIn("SRK 1", err)
                self.assertFalse(path.exists())

    def test_an_unreadable_table_is_exit_status_2(self):
        code, _, err = self.run("write", self.run.work / "missing.bin", "-o", self.run.work / "r.json")
        self.assertEqual(2, code)
        self.assertIn("missing.bin", err)


class VerifyAgainstRecord(unittest.TestCase):
    """The verify step on synthetic images: every case here must fail before a signature check."""

    def setUp(self):
        self.run = Run(self)
        self.image = self.run.work / "signed.bin"
        self.image.write_bytes(shared.device_image("nor", shared.container("nor")))

    def record_for(self, table, name="record.json"):
        code, _, err, path = self.run.write(table, name)
        self.assertEqual(0, code, err)
        return path

    def verify(self, record, *extra, image=None):
        return self.run("verify", image or self.image, "--medium", "nor", "--record", record, *extra)

    def assert_fails(self, result, phrase):
        code, out, err = result
        self.assertEqual(1, code, out + err)
        self.assertEqual("", out)
        self.assertEqual(1, len(err.strip().splitlines()), err)
        self.assertTrue(err.startswith("FAIL: "), err)
        self.assertIn(phrase, err)

    def test_an_image_of_another_key_set_fails(self):
        self.assert_fails(self.verify(self.record_for(table_with_moduli(4, 6))), "SRK table hash")

    def test_an_image_of_the_recorded_set_reaches_the_signature_checks(self):
        """The synthetic certificates are not valid, so the run fails there, or stops for lack of
        `cryptography`; it must not fail on the record or the SRK hash."""
        code, out, err = self.verify(self.record_for(shared.srk_table(3072)))
        self.assertIn(code, (1, 2), err)
        self.assertNotIn("SRK table hash", err)
        self.assertNotIn("fuse record", err)
        self.assertEqual("", out)

    def test_the_expected_srk_index_is_passed_to_the_check(self):
        record = self.record_for(shared.srk_table(3072))
        self.image.write_bytes(shared.device_image("nor", shared.container("nor", srk_index=1)))
        self.assert_fails(self.verify(record), "Install SRK selects SRK 1, not the expected SRK 0")
        code, _, err = self.verify(record, "--srk-index", "1")
        self.assertNotIn("Install SRK selects", err)
        self.assertIn(code, (1, 2), err)

    def test_an_image_with_an_unlock_command_fails_and_no_option_accepts_it(self):
        """The record check is for release images. The Unlock takes the place of the last command, whose length
        leaves room for it, so the CSF stays readable up to it."""
        record = self.record_for(shared.srk_table(3072))
        image = bytearray(self.image.read_bytes())
        csf = struct.unpack_from("<I", image, shared.IVT["nor"] + 24)[0] - shared.START["nor"]
        image[csf + 4 + 4 * 12:csf + 4 + 4 * 12 + 8] = bytes.fromhex("b200082100000002")
        self.image.write_bytes(image)
        self.assert_fails(self.verify(record), "an Unlock command at CSF offset")
        self.assertEqual(2, self.verify(record, "--unlock-srk-revocation")[0])

    def test_an_srk_index_beyond_the_recorded_count_fails(self):
        record = self.record_for(shared.srk_table(3072, count=2))
        self.assert_fails(self.verify(record, "--srk-index", "2"), "the record holds 2 SRKs")

    def edited(self, change):
        path = self.record_for(shared.srk_table(3072), f"edited-{change.__name__}.json")
        record = json.loads(path.read_text())
        change(record)
        path.write_text(json.dumps(record))
        return path

    def test_a_damaged_record_is_refused(self):
        def wrong_hash(record):
            record["srk_hash"] = hashlib.sha256(b"another set").hexdigest()

        def wrong_count(record):
            record["srk_count"] = 3

        def extra_field(record):
            record["fuse_words"] = [1, 2]

        def other_version(record):
            record["version"] = 2

        def boolean_version(record):
            record["version"] = True

        def float_version(record):
            record["version"] = 1.0

        def short_digest(record):
            record["srk_entry_sha256"][0] = "00"

        for change in (wrong_hash, wrong_count, extra_field, other_version, boolean_version, float_version,
                       short_digest):
            with self.subTest(change=change.__name__):
                self.assert_fails(self.verify(self.edited(change)), "fuse record")

    def test_a_damaged_record_is_restored_never_rebuilt_from_the_key_set(self):
        """The record is the independent expected value: rebuilding it from the key set that signed the
        image would make the check compare the image with itself."""
        path = self.run.work / "broken.json"
        path.write_text("{")
        _, _, err = self.verify(path)
        self.assertIn("do not release against this record", err)
        self.assertIn("restore the original from the release records", err)
        self.assertIn("never rebuild it from the key set that signed the image", err)
        self.assertNotIn("write it again", err)

    def test_a_record_that_is_not_json_is_refused(self):
        path = self.run.work / "broken.json"
        path.write_text("{")
        self.assert_fails(self.verify(path), "fuse record")

    def test_a_missing_record_is_exit_status_2(self):
        code, _, err = self.verify(self.run.work / "missing.json")
        self.assertEqual(2, code)
        self.assertIn("missing.json", err)

    def test_an_srk_index_outside_0_to_3_is_a_usage_error(self):
        record = self.record_for(shared.srk_table(3072))
        for value in ("4", "-1"):
            with self.subTest(value=value):
                self.assertEqual(2, self.verify(record, "--srk-index", value)[0])


if __name__ == "__main__":
    unittest.main()
