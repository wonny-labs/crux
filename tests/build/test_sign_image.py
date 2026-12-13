#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check zephyr/boot/sign_image.py, the signing script for Crux application images (ticket A2).

Three groups of cases:

* Always run, standard library only: the raw r||s to DER conversion, the image reader and comparison
  on images built in memory, and the imgtool calls of the script against a FAKE imgtool and a FAKE
  external signer (both named so inside). They show which arguments the script passes, what it
  writes and what it refuses, not what MCUboot's imgtool does.
* Run when a C compiler is found: the script's DER output is parsed by the update agent's strict DER
  conversion (components/update_agent/src/update_agent_der.c), compiled here into a small harness.
* Run when MCUboot's imgtool can be used: real signing with a throwaway ECDSA P-256 key that
  `imgtool keygen` writes into a temporary directory, which is deleted afterwards. The key is never
  printed, copied into the repository or reused. The imgtool is CRUX_IMGTOOL (the path of imgtool.py)
  or <workspace>/bootloader/mcuboot/scripts/imgtool.py, run by CRUX_PYTHON (default: this Python).
  Without it these cases are skipped, unless CRUX_REQUIRE_IMGTOOL=1 is set, in which case they fail.

Nothing here builds with Zephyr, boots an image or touches a board.
"""
import base64
import contextlib
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import secrets
import shlex
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import unittest
import unittest.mock

REPO = Path(__file__).resolve().parents[2]
TOOL = REPO / "zephyr/boot/sign_image.py"
STUB_SIGNER = REPO / "tests/target/stub_ecdsa_signer.py"
DER_SOURCE = REPO / "components/update_agent/src/update_agent_der.c"
REQUIRE_IMGTOOL = os.environ.get("CRUX_REQUIRE_IMGTOOL") == "1"

# The curve order of NIST P-256 (SEC 2, section 2.4.2).
P256_N = 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551

IMAGE_MAGIC = 0x96F3B83D
TLV_INFO_MAGIC = 0x6907
TLV_PROT_INFO_MAGIC = 0x6908
TLV_SHA256 = 0x10
TLV_KEYHASH = 0x01
TLV_ECDSA_SIG = 0x22
TLV_SEC_CNT = 0x50

# The layout arguments of the RAM-load build (docs/evidence/boot-update/trial-inputs/build-a-imgtool-args-app.txt).
HEADER_SIZE = 0x400
SLOT_SIZE = 3145728
LOAD_ADDR = 0x80000000


def load_module(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def tool():
    return load_module(TOOL, "sign_image_under_test")


def der_integer(value):
    body = value.to_bytes((value.bit_length() + 7) // 8 or 1, "big")
    if body[0] & 0x80:
        body = b"\x00" + body
    return bytes([0x02, len(body)]) + body


def tlv_area(magic, entries):
    body = b"".join(struct.pack("<HH", kind, len(value)) + value for kind, value in entries)
    return struct.pack("<HH", magic, 4 + len(body)) + body


def synthetic_image(body=b"\xa5" * 256, protected=((TLV_SEC_CNT, struct.pack("<I", 3)),),
                    unprotected=((TLV_SHA256, b"\x11" * 32), (TLV_KEYHASH, b"\x22" * 32),
                                 (TLV_ECDSA_SIG, b"\x30" * 70)), header_size=0x40):
    prot = tlv_area(TLV_PROT_INFO_MAGIC, protected) if protected else b""
    header = struct.pack("<IIHHIIBBHII", IMAGE_MAGIC, LOAD_ADDR, header_size, len(prot), len(body),
                         0x20, 1, 2, 3, 0, 0)
    return header + b"\x00" * (header_size - len(header)) + body + prot + tlv_area(TLV_INFO_MAGIC, unprotected)


def unsigned_application(size=0x3000):
    """An application binary as the build hands it to imgtool: header space of zeros, then a body."""
    body = bytearray(b"\xa5" * size)
    struct.pack_into("<II", body, 0, 0x20010000, LOAD_ADDR + HEADER_SIZE + 0x101)
    return b"\x00" * HEADER_SIZE + bytes(body)


class RawToDer(unittest.TestCase):
    def setUp(self):
        self.tool = tool()

    def test_small_values_become_a_sequence_of_two_minimal_integers(self):
        raw = (1).to_bytes(32, "big") + (0x7F).to_bytes(32, "big")
        self.assertEqual(self.tool.raw_to_der(raw), bytes.fromhex("300602010102017f"))

    def test_a_high_bit_gets_a_sign_byte(self):
        r = 0x80 << 248
        s = 0xFF
        expected = b"\x30" + bytes([len(der_integer(r)) + len(der_integer(s))]) + der_integer(r) + der_integer(s)
        der = self.tool.raw_to_der(r.to_bytes(32, "big") + s.to_bytes(32, "big"))
        self.assertEqual(der, expected)
        self.assertEqual(der[2:5], b"\x02\x21\x00")

    def test_leading_zero_bytes_are_dropped(self):
        r = 0x0123
        der = self.tool.raw_to_der(r.to_bytes(32, "big") + (5).to_bytes(32, "big"))
        self.assertEqual(der, bytes.fromhex("3007020201230201") + b"\x05")

    def test_a_signature_that_is_not_64_bytes_is_refused(self):
        for length in (0, 63, 65, 72):
            with self.subTest(length=length), self.assertRaises(ValueError):
                self.tool.raw_to_der(b"\x01" * length)

    def test_a_zero_or_out_of_range_scalar_is_refused(self):
        one = (1).to_bytes(32, "big")
        for bad in (0, P256_N, (1 << 256) - 1):
            with self.subTest(value=hex(bad)):
                with self.assertRaises(ValueError):
                    self.tool.raw_to_der(bad.to_bytes(32, "big") + one)
                with self.assertRaises(ValueError):
                    self.tool.raw_to_der(one + bad.to_bytes(32, "big"))


class ImageComparison(unittest.TestCase):
    def setUp(self):
        self.tool = tool()

    def test_images_that_differ_only_in_the_signature_match(self):
        a = synthetic_image()
        b = synthetic_image(unprotected=((TLV_SHA256, b"\x11" * 32), (TLV_KEYHASH, b"\x22" * 32),
                                         (TLV_ECDSA_SIG, b"\x30" * 72)))
        self.assertEqual(self.tool.compare_images(a, b), [])

    def test_each_covered_part_is_compared(self):
        base = synthetic_image()
        changed = {
            "header": synthetic_image(header_size=0x80),
            "body": synthetic_image(body=b"\xa6" * 256),
            "protected": synthetic_image(protected=((TLV_SEC_CNT, struct.pack("<I", 4)),)),
            "SHA-256": synthetic_image(unprotected=((TLV_SHA256, b"\x12" * 32), (TLV_KEYHASH, b"\x22" * 32),
                                                    (TLV_ECDSA_SIG, b"\x30" * 70))),
            "key hash": synthetic_image(unprotected=((TLV_SHA256, b"\x11" * 32), (TLV_KEYHASH, b"\x23" * 32),
                                                     (TLV_ECDSA_SIG, b"\x30" * 70))),
        }
        for part, image in changed.items():
            with self.subTest(part=part):
                differences = self.tool.compare_images(base, image)
                self.assertTrue(any(part in line for line in differences), differences)

    def test_a_missing_entry_is_a_difference(self):
        without_hash = synthetic_image(unprotected=((TLV_KEYHASH, b"\x22" * 32), (TLV_ECDSA_SIG, b"\x30" * 70)))
        self.assertIn("SHA-256", " ".join(self.tool.compare_images(synthetic_image(), without_hash)))

    def test_a_file_that_is_not_an_image_is_refused(self):
        with self.assertRaises(ValueError):
            self.tool.parse_image(b"\x00" * 64)
        with self.assertRaises(ValueError):
            self.tool.parse_image(synthetic_image()[:-10])

    def test_the_compare_command_exits_0_on_a_match_and_1_on_a_difference(self):
        with tempfile.TemporaryDirectory() as tmp:
            a = Path(tmp, "a.bin")
            b = Path(tmp, "b.bin")
            c = Path(tmp, "c.bin")
            a.write_bytes(synthetic_image())
            b.write_bytes(synthetic_image())
            c.write_bytes(synthetic_image(body=b"\x00" * 256))
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(self.tool.main(["compare", str(a), str(b)]), 0)
                self.assertEqual(self.tool.main(["compare", str(a), str(c)]), 1)


FAKE_IMGTOOL = r'''#!/usr/bin/env python3
"""FAKE imgtool for tests/build/test_sign_image.py. This is NOT MCUboot's imgtool."""
import json, os, sys
args = sys.argv[1:]
with open(os.environ["FAKE_IMGTOOL_LOG"], "a") as log:
    log.write(json.dumps(args) + "\n")
if os.environ.get("FAKE_IMGTOOL_FAIL"):
    sys.exit(3)
if args[0] == "verify":
    if os.environ.get("FAKE_IMGTOOL_VERIFY_FAIL"):
        print("No signature found for the given key")
        sys.exit(1)
    print("Image was correctly validated")
    sys.exit(0)
out = args[-1]
if "--vector-to-sign" in args:
    data = bytes([0x40 + ("--pad" in args)]) * 32
else:
    data = b"FAKE signed image " + json.dumps(args).encode()
    if "--fix-sig" in args:
        data += b" sig=" + open(args[args.index("--fix-sig") + 1], "rb").read()
open(out, "wb").write(data)
'''

FAKE_SIGNER = r'''#!/usr/bin/env python3
"""FAKE external signer for tests/build/test_sign_image.py. It signs nothing: it returns a fixed value."""
import os, subprocess, sys, time
digest = sys.stdin.buffer.read()
if os.environ.get("FAKE_SIGNER_CHILD_PIDFILE"):
    # A helper process of the signer, as a wrapper around a remote service may start one.
    child = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
    with open(os.environ["FAKE_SIGNER_CHILD_PIDFILE"], "w") as pidfile:
        pidfile.write(str(child.pid))
time.sleep(float(os.environ.get("FAKE_SIGNER_SLEEP", "0")))
with open(os.environ["FAKE_SIGNER_LOG"], "ab") as log:
    log.write(digest)
length = int(os.environ.get("FAKE_SIGNER_LENGTH", "64"))
raw = b"\x00" + b"\x81" * 31 + b"\x01" * 32
sys.stdout.buffer.write((raw * 2)[:length])
sys.exit(int(os.environ.get("FAKE_SIGNER_EXIT", "0")))
'''


class SignWithFakes(unittest.TestCase):
    """The script's imgtool calls and outputs, against a fake imgtool and a fake signer."""

    def setUp(self):
        self.tool = tool()
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.imgtool = self.tmp / "imgtool.py"
        self.imgtool.write_text(FAKE_IMGTOOL)
        self.signer = self.tmp / "signer.py"
        self.signer.write_text(FAKE_SIGNER)
        self.app = self.tmp / "zephyr.bin"
        self.app.write_bytes(unsigned_application())
        self.key = self.tmp / "bench-key-v3.pem"
        self.key.write_text("not a key: the fake imgtool never reads it\n")
        self.public = self.tmp / "bench-key-v3.pub.pem"
        self.public.write_text("not a key\n")
        self.out = self.tmp / "out"
        self.env = {"FAKE_IMGTOOL_LOG": str(self.tmp / "imgtool.log"), "FAKE_SIGNER_LOG": str(self.tmp / "signer.log")}
        patcher = unittest.mock.patch.dict(os.environ, self.env)
        patcher.start()
        self.addCleanup(patcher.stop)

    def run_tool(self, *extra, source=None):
        source = source or ["--key", str(self.key)]
        argv = ["sign", "--imgtool", str(self.imgtool), "--python", sys.executable, "--input", str(self.app),
                "--output-dir", str(self.out), "--version", "1.2.3+4", "--security-counter", "7",
                "--header-size", "0x400", "--slot-size", str(SLOT_SIZE), "--align", "1",
                "--load-addr", "0x80000000", *source, *extra]
        stderr = io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
            status = self.tool.main(argv)
        return status, stderr.getvalue()

    def calls(self):
        log = Path(self.env["FAKE_IMGTOOL_LOG"])
        return [json.loads(line) for line in log.read_text().splitlines()] if log.exists() else []

    def sign_calls(self):
        return [call for call in self.calls() if call[0] == "sign"]

    def verify_calls(self):
        return [call for call in self.calls() if call[0] == "verify"]

    def signer_source(self, *extra):
        return ["--signer", f"{sys.executable} {self.signer}", "--public-key", str(self.public),
                "--key-id", "remote-test/key/0001", *extra]

    def test_a_key_file_gives_an_update_and_a_factory_image_with_the_build_arguments(self):
        status, err = self.run_tool()
        self.assertEqual(status, 0, err)
        layout = ["--version", "1.2.3+4", "--header-size", "0x400", "--slot-size", str(SLOT_SIZE),
                  "--align", "1", "--load-addr", "0x80000000", "-s", "7"]
        update, factory = self.sign_calls()
        self.assertEqual(update[:1 + len(layout)], ["sign", *layout])
        self.assertEqual(update[-4:-2], ["--key", str(self.key)])
        self.assertNotIn("--pad", update)
        self.assertNotIn("--confirm", update)
        self.assertEqual(factory[:1 + len(layout)], ["sign", *layout])
        self.assertIn("--pad", factory)
        self.assertIn("--confirm", factory)
        self.assertEqual(update[-2], str(self.app))
        self.assertTrue(Path(update[-1]).name.endswith("zephyr.update.bin"))
        self.assertTrue((self.out / "zephyr.update.bin").read_bytes().startswith(b"FAKE signed image"))
        self.assertTrue((self.out / "zephyr.factory.bin").read_bytes().startswith(b"FAKE signed image"))

    def test_the_record_names_the_key_the_epoch_and_the_outputs(self):
        self.assertEqual(self.run_tool()[0], 0)
        record = json.loads((self.out / "zephyr.signing.json").read_text())
        self.assertEqual(record["key_source"], "key file")
        self.assertEqual(record["key_id"], "bench-key-v3.pem")
        self.assertEqual(record["security_counter"], 7)
        self.assertEqual(record["version"], "1.2.3+4")
        self.assertEqual(record["input"]["sha256"], hashlib.sha256(self.app.read_bytes()).hexdigest())
        for name, confirmed in (("update", False), ("factory", True)):
            entry = record["outputs"][name]
            data = (self.out / entry["file"]).read_bytes()
            self.assertEqual(entry["sha256"], hashlib.sha256(data).hexdigest())
            self.assertIs(entry["confirmed"], confirmed)
        self.assertNotIn(str(self.tmp), json.dumps(record), "the record holds no local path")

    def test_an_external_signer_gets_the_digest_and_its_raw_signature_is_inserted_as_der(self):
        status, err = self.run_tool(source=self.signer_source())
        self.assertEqual(status, 0, err)
        # One digest and one signature serve both images: the trailer that --pad --confirm adds lies
        # outside the signed range, and imgtool writes the padded file instead of the digest with --pad.
        vector, update, factory = self.sign_calls()
        self.assertEqual(vector[vector.index("--vector-to-sign") + 1], "digest")
        self.assertNotIn("--pad", vector)
        for call in (vector, update, factory):
            self.assertNotIn("--key", call)
        for fixed in (update, factory):
            self.assertEqual(fixed[fixed.index("--fix-sig-pubkey") + 1], str(self.public))
        self.assertIn("--confirm", factory)
        self.assertEqual(Path(self.env["FAKE_SIGNER_LOG"]).read_bytes(), b"\x40" * 32)
        raw = b"\x00" + b"\x81" * 31 + b"\x01" * 32
        expected = base64.b64encode(self.tool.raw_to_der(raw))
        self.assertTrue((self.out / "zephyr.update.bin").read_bytes().endswith(b" sig=" + expected))
        record = json.loads((self.out / "zephyr.signing.json").read_text())
        self.assertEqual((record["key_source"], record["key_id"]), ("external signer", "remote-test/key/0001"))

    def test_a_signer_answer_of_the_wrong_length_writes_nothing(self):
        with unittest.mock.patch.dict(os.environ, {"FAKE_SIGNER_LENGTH": "70"}):
            status, err = self.run_tool(source=self.signer_source())
        self.assertNotEqual(status, 0)
        self.assertIn("64", err)
        self.assertFalse(self.out.exists() and any(self.out.iterdir()), "no output after a failure")

    def test_a_failing_signer_writes_nothing(self):
        with unittest.mock.patch.dict(os.environ, {"FAKE_SIGNER_EXIT": "5"}):
            status, err = self.run_tool(source=self.signer_source())
        self.assertNotEqual(status, 0)
        self.assertIn("signer", err)
        self.assertFalse(self.out.exists() and any(self.out.iterdir()))

    def test_a_signer_that_does_not_answer_in_time_writes_nothing(self):
        with unittest.mock.patch.dict(os.environ, {"FAKE_SIGNER_SLEEP": "10"}):
            status, err = self.run_tool("--signer-timeout", "1", source=self.signer_source())
        self.assertNotEqual(status, 0)
        self.assertIn("did not answer within 1", err)
        self.assertFalse(self.out.exists() and any(self.out.iterdir()))

    def test_a_key_file_refuses_a_key_id_or_a_public_key(self):
        # With --key the key id is the file name (docs/boot-composition.md), so neither option has a use.
        for option, value in (("--key-id", "bench/v3"), ("--public-key", str(self.public))):
            argv = ["sign", "--imgtool", str(self.imgtool), "--input", str(self.app), "--output-dir", str(self.out),
                    "--version", "1.0.0", "--security-counter", "1", "--header-size", "0x400",
                    "--slot-size", "4096", "--key", str(self.key), option, value]
            stderr = io.StringIO()
            with self.subTest(option=option), contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit):
                self.tool.main(argv)
            self.assertIn(f"{option} is only for --signer", stderr.getvalue())
        self.assertEqual(self.calls(), [])

    def test_a_failing_imgtool_writes_nothing(self):
        with unittest.mock.patch.dict(os.environ, {"FAKE_IMGTOOL_FAIL": "1"}):
            status, err = self.run_tool()
        self.assertNotEqual(status, 0)
        self.assertIn("imgtool", err)
        self.assertFalse(self.out.exists() and any(self.out.iterdir()))

    def test_existing_outputs_are_not_overwritten(self):
        self.out.mkdir()
        (self.out / "zephyr.update.bin").write_bytes(b"keep")
        status, err = self.run_tool()
        self.assertNotEqual(status, 0)
        self.assertEqual((self.out / "zephyr.update.bin").read_bytes(), b"keep")
        self.assertEqual(self.calls(), [])

    def test_a_key_file_and_a_signer_together_are_refused(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            self.run_tool(source=["--key", str(self.key), *self.signer_source()])

    def test_a_signer_needs_its_public_key_and_key_id(self):
        for missing in ("--public-key", "--key-id"):
            source = self.signer_source()
            index = source.index(missing)
            del source[index:index + 2]
            with self.subTest(missing=missing), contextlib.redirect_stderr(io.StringIO()), \
                    self.assertRaises(SystemExit):
                self.run_tool(source=source)

    def test_the_epoch_must_be_a_32_bit_unsigned_number(self):
        for bad in ("-1", "4294967296", "auto"):
            argv = ["sign", "--imgtool", str(self.imgtool), "--input", str(self.app), "--output-dir", str(self.out),
                    "--version", "1.0.0", "--security-counter", bad, "--header-size", "0x400",
                    "--slot-size", "4096", "--key", str(self.key)]
            with self.subTest(epoch=bad), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                self.tool.main(argv)

    def test_the_signer_timeout_must_be_more_than_0_and_at_most_3600_seconds(self):
        # 0 or less times out before the signer runs; nan, inf and very large values make subprocess fail
        # with a traceback instead of a usage error.
        for bad in ("0", "-1", "nan", "inf", "3600.5", "1e10", "soon"):
            argv = ["sign", "--imgtool", str(self.imgtool), "--input", str(self.app), "--output-dir", str(self.out),
                    "--version", "1.0.0", "--security-counter", "1", "--header-size", "0x400",
                    "--slot-size", "4096", *self.signer_source(), "--signer-timeout", bad]
            stderr = io.StringIO()
            with self.subTest(timeout=bad):
                with contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit):
                    self.tool.main(argv)
                self.assertIn("--signer-timeout", stderr.getvalue())
        self.assertEqual(self.calls(), [], "imgtool is not called after a refused timeout")

    def test_both_outputs_are_verified_against_the_key_of_their_source(self):
        # imgtool inserts an external signature without checking it, so the script verifies each output
        # before it moves anything into the output directory.
        for name, source, key in (("key file", None, self.key), ("signer", self.signer_source(), self.public)):
            with self.subTest(source=name):
                shutil.rmtree(self.out, ignore_errors=True)
                Path(self.env["FAKE_IMGTOOL_LOG"]).unlink(missing_ok=True)
                status, err = self.run_tool(source=source)
                self.assertEqual(status, 0, err)
                checked = self.verify_calls()
                self.assertEqual([call[:3] for call in checked], [["verify", "-k", str(key)]] * 2)
                names = sorted(Path(call[3]).name for call in checked)
                self.assertEqual(names, ["zephyr.factory.bin", "zephyr.update.bin"])
                for call in checked:
                    self.assertNotEqual(Path(call[3]).parent, self.out, "verified before it is moved in")

    def test_an_output_that_does_not_verify_writes_nothing(self):
        for name, source in (("key file", None), ("signer", self.signer_source())):
            with self.subTest(source=name), unittest.mock.patch.dict(os.environ, {"FAKE_IMGTOOL_VERIFY_FAIL": "1"}):
                shutil.rmtree(self.out, ignore_errors=True)
                status, err = self.run_tool(source=source)
                self.assertNotEqual(status, 0)
                self.assertIn("verify", err)
                self.assertFalse(self.out.exists() and any(self.out.iterdir()), "no output after a failed verify")

    def test_an_empty_or_unparsable_signer_command_is_a_usage_error(self):
        for bad in ("", "   ", "'unclosed"):
            source = ["--signer", bad, "--public-key", str(self.public), "--key-id", "remote-test/key/0001"]
            argv = ["sign", "--imgtool", str(self.imgtool), "--input", str(self.app), "--output-dir", str(self.out),
                    "--version", "1.0.0", "--security-counter", "1", "--header-size", "0x400",
                    "--slot-size", "4096", *source]
            stderr = io.StringIO()
            with self.subTest(signer=bad):
                with contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit):
                    self.tool.main(argv)
                self.assertIn("--signer", stderr.getvalue())
        self.assertEqual(self.calls(), [])

    @unittest.skipUnless(hasattr(os, "killpg"), "process groups are POSIX")
    def test_a_signer_that_times_out_is_stopped_with_the_processes_it_started(self):
        pidfile = self.tmp / "child.pid"
        with unittest.mock.patch.dict(os.environ, {"FAKE_SIGNER_SLEEP": "30",
                                                   "FAKE_SIGNER_CHILD_PIDFILE": str(pidfile)}):
            status, err = self.run_tool("--signer-timeout", "1", source=self.signer_source())
        self.assertNotEqual(status, 0)
        self.assertIn("did not answer within 1", err)
        child = int(pidfile.read_text())
        for _ in range(50):
            try:
                os.kill(child, 0)
            except ProcessLookupError:
                break
            time.sleep(0.1)
        else:
            os.kill(child, signal.SIGKILL)
            self.fail("the signer's child process still runs after the timeout")

    def test_the_record_is_moved_into_place_last(self):
        # The docs say an output directory without the record holds no complete set.
        with unittest.mock.patch.object(self.tool.os, "replace", wraps=os.replace) as replace:
            self.assertEqual(self.run_tool()[0], 0)
        self.assertEqual([Path(call.args[1]).name for call in replace.call_args_list],
                         ["zephyr.update.bin", "zephyr.factory.bin", "zephyr.signing.json"])


def compiler():
    return os.environ.get("CC") if os.environ.get("CC") and shutil.which(os.environ["CC"]) else shutil.which("cc")


DER_HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include "update_agent_der.h"

static size_t unhex(const char *text, uint8_t *out, size_t room)
{
    size_t n = 0;
    while (text[0] && text[1] && n < room) {
        unsigned int byte;
        if (sscanf(text, "%2x", &byte) != 1) {
            break;
        }
        out[n++] = (uint8_t)byte;
        text += 2;
    }
    return n;
}

int main(void)
{
    char der_hex[256], raw_hex[256];
    unsigned long checked = 0, failed = 0;
    while (scanf("%255s %255s", der_hex, raw_hex) == 2) {
        uint8_t der[128], expected[64], raw[64];
        size_t der_length = unhex(der_hex, der, sizeof der);
        unhex(raw_hex, expected, sizeof expected);
        checked++;
        if (!update_ecdsa_der_to_raw(der, der_length, raw) || memcmp(raw, expected, 64) != 0) {
            failed++;
            fprintf(stderr, "refused or changed: %s\n", der_hex);
        }
    }
    printf("checked %lu failed %lu\n", checked, failed);
    return failed != 0;
}
'''


def build_der_harness(directory):
    source = Path(directory, "harness.c")
    source.write_text(DER_HARNESS)
    binary = Path(directory, "harness")
    subprocess.run([compiler(), "-std=c11", "-Wall", "-Werror", "-I", str(DER_SOURCE.parent), str(source),
                    str(DER_SOURCE), "-o", str(binary)], check=True, capture_output=True, text=True)
    return binary


def run_der_harness(binary, raws, convert):
    lines = "".join(f"{convert(raw).hex()} {raw.hex()}\n" for raw in raws)
    return subprocess.run([str(binary)], input=lines, capture_output=True, text=True)


def edge_raws():
    """Scalars that exercise each DER length rule: high bit set, leading zero bytes, smallest and largest."""
    scalars = [1, 0x7F, 0x80, 0xFF, 0x0100, 0x80 << 248, (1 << 255) - 1, P256_N - 1, 1 << 247, (1 << 248) - 1]
    return [r.to_bytes(32, "big") + s.to_bytes(32, "big") for r in scalars for s in scalars]


@unittest.skipUnless(compiler(), "no C compiler (cc or CC) to build the update agent's DER conversion")
class UpdateAgentDerAcceptsTheScript(unittest.TestCase):
    def test_edge_and_random_scalars_pass_the_strict_conversion_unchanged(self):
        sign_image = tool()
        raws = edge_raws()
        while len(raws) < 1000:
            r = 1 + secrets.randbelow(P256_N - 1)
            s = 1 + secrets.randbelow(P256_N - 1)
            raws.append(r.to_bytes(32, "big") + s.to_bytes(32, "big"))
        with tempfile.TemporaryDirectory() as tmp:
            done = run_der_harness(build_der_harness(tmp), raws, sign_image.raw_to_der)
        self.assertEqual(done.returncode, 0, done.stderr[-2000:])
        self.assertIn(f"checked {len(raws)} failed 0", done.stdout)

    def test_the_harness_refuses_a_non_minimal_encoding(self):
        # The control: the harness is not a pass-through. A redundant leading zero must be refused.
        raw = (5).to_bytes(32, "big") * 2

        def padded(value):
            integer = b"\x02\x02\x00\x05"
            return b"\x30\x08" + integer + integer

        with tempfile.TemporaryDirectory() as tmp:
            done = run_der_harness(build_der_harness(tmp), [raw], padded)
        self.assertNotEqual(done.returncode, 0)


def find_imgtool():
    explicit = os.environ.get("CRUX_IMGTOOL")
    if explicit:
        return Path(explicit)
    workspace = Path(os.environ.get("CRUX_WORKSPACE", REPO.parent))
    return workspace / "bootloader/mcuboot/scripts/imgtool.py"


IMGTOOL = find_imgtool()
IMGTOOL_PYTHON = os.environ.get("CRUX_PYTHON", sys.executable)


def imgtool_usable():
    if not IMGTOOL.is_file():
        return False
    done = subprocess.run([IMGTOOL_PYTHON, str(IMGTOOL), "--help"], capture_output=True, text=True)
    return done.returncode == 0 and "Traceback" not in done.stdout + done.stderr


def cryptography_available():
    return importlib.util.find_spec("cryptography") is not None


@unittest.skipUnless(REQUIRE_IMGTOOL or imgtool_usable(),
                     "MCUboot's imgtool is not usable (set CRUX_IMGTOOL and CRUX_PYTHON); see the module docstring")
class SignWithImgtool(unittest.TestCase):
    """Real imgtool, a throwaway key in a temporary directory, a synthetic application."""

    @classmethod
    def setUpClass(cls):
        if not imgtool_usable():
            raise AssertionError(f"CRUX_REQUIRE_IMGTOOL=1, but imgtool is not usable: {IMGTOOL}")
        cls.tool = tool()
        cls.tmp = Path(tempfile.mkdtemp())
        try:
            cls.key = cls.tmp / "throwaway-p256.pem"
            cls.imgtool(["keygen", "-k", str(cls.key), "-t", "ecdsa-p256"])
            os.chmod(cls.key, 0o600)
            cls.public = cls.tmp / "throwaway-p256.pub.pem"
            cls.public.write_text(cls.imgtool(["getpub", "-k", str(cls.key), "-e", "pem"]).stdout)
            cls.app = cls.tmp / "zephyr.bin"
            cls.app.write_bytes(unsigned_application())
        except BaseException:
            # tearDownClass does not run when setUpClass fails: never leave the throwaway key behind.
            shutil.rmtree(cls.tmp, ignore_errors=True)
            raise

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp)

    @classmethod
    def imgtool(cls, args, check=True):
        done = subprocess.run([IMGTOOL_PYTHON, str(IMGTOOL), *args], capture_output=True, text=True)
        if check and done.returncode != 0:
            raise AssertionError(f"imgtool {args[0]} failed (exit {done.returncode}): {done.stderr[-1000:]}")
        return done

    def layout(self, epoch):
        return ["--version", "1.2.3+4", "--header-size", hex(HEADER_SIZE), "--slot-size", str(SLOT_SIZE),
                "--align", "1", "--load-addr", hex(LOAD_ADDR), "-s", str(epoch)]

    def sign(self, out, epoch=7, source=None):
        source = source or ["--key", str(self.key)]
        argv = ["sign", "--imgtool", str(IMGTOOL), "--python", IMGTOOL_PYTHON, "--input", str(self.app),
                "--output-dir", str(out), *self.layout(epoch)[:-2], "--security-counter", str(epoch), *source]
        err = io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(err):
            status = self.tool.main(argv)
        return status, err.getvalue()

    def verify(self, path, key=None):
        return self.imgtool(["verify", "-k", str(key or self.public), str(path)], check=False).returncode

    def stub_source(self):
        # The stub needs the cryptography package, which imgtool's Python has.
        command = shlex.join([IMGTOOL_PYTHON, str(STUB_SIGNER), "--key", str(self.key)])
        return ["--signer", command, "--public-key", str(self.public), "--key-id", self.key.name]

    def test_the_script_matches_the_build_signing_with_the_same_key(self):
        out = Path(tempfile.mkdtemp(dir=self.tmp))
        build = out / "build.signed.bin"
        build_confirmed = out / "build.signed.confirmed.bin"
        # The build's two imgtool commands (RAM-load composition), with the same epoch.
        self.imgtool(["sign", *self.layout(7), "--key", str(self.key), str(self.app), str(build)])
        self.imgtool(["sign", *self.layout(7), "--key", str(self.key), "--pad", "--confirm", str(self.app),
                      str(build_confirmed)])
        status, err = self.sign(out / "script")
        self.assertEqual(status, 0, err)
        update = out / "script/zephyr.update.bin"
        factory = out / "script/zephyr.factory.bin"
        self.assertEqual(self.tool.compare_images(build.read_bytes(), update.read_bytes()), [])
        self.assertEqual(self.tool.compare_images(build_confirmed.read_bytes(), factory.read_bytes()), [])
        self.assertEqual(factory.read_bytes()[-64:], build_confirmed.read_bytes()[-64:], "same trailer")
        for path in (build, update):
            self.assertEqual(self.verify(path), 0, path.name)

    def test_the_update_image_is_not_padded_or_confirmed_and_the_factory_image_is(self):
        out = Path(tempfile.mkdtemp(dir=self.tmp))
        self.assertEqual(self.sign(out)[0], 0)
        update = (out / "zephyr.update.bin").read_bytes()
        factory = (out / "zephyr.factory.bin").read_bytes()
        self.assertLess(len(update), SLOT_SIZE)
        self.assertEqual(len(factory), SLOT_SIZE)
        # imgtool's trailer with the default maximum alignment of 8 (scripts/imgtool/image.py, pad_to):
        # the boot magic in the last 16 bytes, image_ok = 0x01 at -(16 + 8).
        boot_magic = bytes.fromhex("77c295f360d2ef7f3552500f2cb67980")
        self.assertEqual(factory[-16:], boot_magic)
        self.assertEqual(factory[-24], 0x01)
        self.assertNotEqual(update[-16:], boot_magic)
        self.assertEqual(self.tool.parse_image(factory)["body"], self.tool.parse_image(update)["body"])

    def test_the_epoch_is_the_security_counter_entry(self):
        out = Path(tempfile.mkdtemp(dir=self.tmp))
        self.assertEqual(self.sign(out, epoch=42)[0], 0)
        image = self.tool.parse_image((out / "zephyr.update.bin").read_bytes())
        self.assertIn((TLV_SEC_CNT, struct.pack("<I", 42)), image["protected"])

    def test_the_stub_signer_path_verifies_and_the_unconverted_signature_does_not(self):
        out = Path(tempfile.mkdtemp(dir=self.tmp))
        status, err = self.sign(out, source=self.stub_source())
        self.assertEqual(status, 0, err)
        signed = out / "zephyr.update.bin"
        self.assertEqual(self.verify(signed), 0)
        self.assertEqual(self.verify(out / "zephyr.factory.bin"), 0)
        record = json.loads((out / "zephyr.signing.json").read_text())
        self.assertEqual(record["key_id"], self.key.name)
        # The control: the same raw r||s inserted without the DER conversion is refused.
        digest = out / "digest.bin"
        self.imgtool(["sign", *self.layout(7), "--vector-to-sign", "digest", str(self.app), str(digest)])
        raw = subprocess.run(shlex.split(self.stub_source()[1]), input=digest.read_bytes(), capture_output=True,
                             check=True).stdout
        self.assertEqual(len(raw), 64)
        sig = out / "raw.b64"
        sig.write_bytes(base64.b64encode(raw))
        unconverted = out / "unconverted.bin"
        # imgtool inserts the 64 bytes without checking them, so the refusal must come from verify.
        done = self.imgtool(["sign", *self.layout(7), "--fix-sig", str(sig), "--fix-sig-pubkey", str(self.public),
                             str(self.app), str(unconverted)], check=False)
        self.assertEqual(done.returncode, 0, done.stderr[-1000:])
        self.assertNotEqual(self.verify(unconverted), 0, "an unconverted r||s signature verified")

    def test_the_stub_signer_refuses_an_encrypted_key_without_a_traceback(self):
        encrypted = Path(tempfile.mkdtemp(dir=self.tmp)) / "encrypted.pem"
        reencrypt = ("import sys; from cryptography.hazmat.primitives import serialization as s; "
                     "k = s.load_pem_private_key(open(sys.argv[1], 'rb').read(), password=None); "
                     "open(sys.argv[2], 'wb').write(k.private_bytes(s.Encoding.PEM, s.PrivateFormat.PKCS8, "
                     "s.BestAvailableEncryption(b'test-only')))")
        subprocess.run([IMGTOOL_PYTHON, "-c", reencrypt, str(self.key), str(encrypted)], check=True)
        done = subprocess.run([IMGTOOL_PYTHON, str(STUB_SIGNER), "--key", str(encrypted)], input=b"\x00" * 32,
                              capture_output=True)
        self.assertEqual(done.returncode, 1)
        self.assertEqual(done.stdout, b"")
        self.assertIn(b"encrypted", done.stderr)
        self.assertNotIn(b"Traceback", done.stderr)

    def test_a_signature_by_another_key_does_not_verify(self):
        out = Path(tempfile.mkdtemp(dir=self.tmp))
        other = out / "other.pem"
        self.imgtool(["keygen", "-k", str(other), "-t", "ecdsa-p256"])
        other_public = out / "other.pub.pem"
        other_public.write_text(self.imgtool(["getpub", "-k", str(other), "-e", "pem"]).stdout)
        self.assertEqual(self.sign(out / "s")[0], 0)
        self.assertNotEqual(self.verify(out / "s/zephyr.update.bin", other_public), 0)

    def image_with_signature(self, out, raw):
        """The application signed by imgtool with a given raw r||s, converted to DER, and our public key."""
        sig = out / "fixed.b64"
        sig.write_bytes(base64.b64encode(self.tool.raw_to_der(raw)))
        image = out / "fixed.bin"
        self.imgtool(["sign", *self.layout(7), "--fix-sig", str(sig), "--fix-sig-pubkey", str(self.public),
                      str(self.app), str(image)])
        return image

    def image_digest(self, out):
        digest = out / "digest.bin"
        self.imgtool(["sign", *self.layout(7), "--vector-to-sign", "digest", str(self.app), str(digest)])
        return digest.read_bytes()

    def assert_refused_and_nothing_written(self, out, command):
        source = ["--signer", command, "--public-key", str(self.public), "--key-id", "test/wrong"]
        status, err = self.sign(out / "s", source=source)
        self.assertNotEqual(status, 0)
        self.assertIn("verify", err)
        self.assertFalse((out / "s").exists() and any((out / "s").iterdir()), "no output after a failed verify")

    def test_a_signer_with_another_key_fails_and_writes_nothing(self):
        out = Path(tempfile.mkdtemp(dir=self.tmp))
        other = out / "other.pem"
        self.imgtool(["keygen", "-k", str(other), "-t", "ecdsa-p256"])
        command = shlex.join([IMGTOOL_PYTHON, str(STUB_SIGNER), "--key", str(other)])
        self.assert_refused_and_nothing_written(out, command)
        # imgtool itself, at the pinned revision, exits non-zero on such an image.
        raw = subprocess.run(shlex.split(command), input=self.image_digest(out), capture_output=True,
                             check=True).stdout
        self.assertNotEqual(self.verify(self.image_with_signature(out, raw)), 0)

    def test_a_signature_over_another_digest_fails_and_writes_nothing(self):
        out = Path(tempfile.mkdtemp(dir=self.tmp))
        wrong = out / "wrong_digest_signer.py"
        wrong.write_text(
            "import importlib.util, sys\n"
            f"spec = importlib.util.spec_from_file_location('stub', {str(STUB_SIGNER)!r})\n"
            "stub = importlib.util.module_from_spec(spec); spec.loader.exec_module(stub)\n"
            "digest = bytearray(sys.stdin.buffer.read()); digest[-1] ^= 1\n"
            f"sys.stdout.buffer.write(stub.sign_digest({str(self.key)!r}, bytes(digest)))\n")
        command = shlex.join([IMGTOOL_PYTHON, str(wrong)])
        self.assert_refused_and_nothing_written(out, command)
        raw = subprocess.run(shlex.split(command), input=self.image_digest(out), capture_output=True,
                             check=True).stdout
        self.assertNotEqual(self.verify(self.image_with_signature(out, raw)), 0)

    def test_a_public_key_alone_gives_the_public_key_but_cannot_sign(self):
        # Half of the public-key-only question of ticket A2: what MCUboot's build needs from the key file
        # (imgtool getpub) works on a public key, and signing with it is refused. The Zephyr build is not run here.
        self.assertIn("ecdsa_pub_key", self.imgtool(["getpub", "-k", str(self.public), "-l", "c"]).stdout)
        out = Path(tempfile.mkdtemp(dir=self.tmp))
        status, err = self.sign(out, source=["--key", str(self.public)])
        self.assertNotEqual(status, 0)
        self.assertFalse(any(out.iterdir()))

    @unittest.skipUnless(compiler() and cryptography_available(),
                         "needs a C compiler and the cryptography package in this Python")
    def test_1000_stub_signatures_pass_the_update_agent_der_conversion(self):
        stub = load_module(STUB_SIGNER, "stub_ecdsa_signer_under_test")
        raws = [stub.sign_digest(self.key, hashlib.sha256(i.to_bytes(4, "big")).digest()) for i in range(1000)]
        self.assertTrue(all(len(raw) == 64 for raw in raws))
        with tempfile.TemporaryDirectory() as tmp:
            done = run_der_harness(build_der_harness(tmp), raws, self.tool.raw_to_der)
        self.assertEqual(done.returncode, 0, done.stderr[-2000:])
        self.assertIn("checked 1000 failed 0", done.stdout)


if __name__ == "__main__":
    unittest.main()
