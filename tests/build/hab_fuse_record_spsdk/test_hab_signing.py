#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Write fuse records with zephyr/boot/hab_fuse_record.py and verify images that the pinned SPSDK signed.

The file is named test_hab_signing.py so that the hab-signing CI check, which runs
`unittest discover -s tests/build -p test_hab_signing.py` with the pinned SPSDK on PATH and
CRUX_REQUIRE_SPSDK=1, selects it. The build-tests check finds it too and skips it there, because that
job installs no SPSDK.

The tests create two throwaway RSA-3072 key sets in a temporary directory outside every Git work tree,
sign synthetic NOR and eMMC images with zephyr/boot/hab_sign_image.py, write the fuse record of the
first set and delete everything. Nothing here programs a fuse or says what a boot ROM accepts.
"""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest

BUILD = Path(__file__).resolve().parents[1]


def _load(name, path):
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


shared = _load("test_hab_sign_image_shared_for_fuse_record_spsdk", BUILD / "test_hab_sign_image.py")
signer = shared.tool
record_tool = _load("hab_fuse_record_under_spsdk_test", shared.REPO / "zephyr/boot/hab_fuse_record.py")
MEDIA = ("nor", "emmc")


@unittest.skipUnless(shared.HAVE_SPSDK or shared.REQUIRED,
                     "SPSDK (nxpimage, nxpcrypto) is not installed; see tests/target/hab-requirements.txt")
class FuseRecord(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not shared.HAVE_SPSDK:
            raise AssertionError("CRUX_REQUIRE_SPSDK=1 but nxpimage or nxpcrypto is not on PATH")
        cls._tmp = tempfile.TemporaryDirectory(prefix="crux-hab-fuse-record-")
        cls.addClassCleanup(cls._tmp.cleanup)
        cls.work = Path(cls._tmp.name).resolve()
        if signer.git_work_tree(cls.work) is not None:
            raise AssertionError("the throwaway key directory must be outside every Git work tree")
        for name in ("release", "other"):
            if signer.main(["keys", "-o", str(cls.work / name), "--key-size", "3072"]) != 0:
                raise AssertionError(f"creating the {name} key set failed")
        cls.signed = {}
        for medium in MEDIA:
            source = cls.work / f"{medium}.bin"
            source.write_bytes(shared.zephyr_image(medium))
            # SRK 1 to 3 for NOR only: the index handling does not depend on the medium.
            spare = [(f"release-srk{index}", "release", index) for index in (1, 2, 3)] if medium == "nor" else []
            for name, keys, index in [("release", "release", 0), ("other", "other", 0), *spare]:
                output = cls.work / f"{medium}-{name}.signed.bin"
                if signer.main(["sign", str(source), "--medium", medium, "--keys", str(cls.work / keys),
                                "--key-size", "3072", "-o", str(output), "--srk-index", str(index)]) != 0:
                    raise AssertionError(f"signing the {medium} image as {name} failed")
                cls.signed[medium, name] = output
        cls.record = cls.work / "release.fuse-record.json"
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = record_tool.main(["write", str(cls.work / "release" / "srk_table.bin"), "-o", str(cls.record)])
        if code != 0:
            raise AssertionError("writing the fuse record of the release set failed")
        cls.write_output = out.getvalue()

    def verify(self, medium, name, *extra):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = record_tool.main(["verify", str(self.signed[medium, name]), "--medium", medium, "--record",
                                     str(self.record), *extra])
        return code, out.getvalue(), err.getvalue()

    def test_the_recorded_srk_hash_is_the_hash_that_spsdk_computes(self):
        certificates = sorted((self.work / "release" / "crts").glob("SRK*_rsa3072_ca_cert.pem"))
        output = self.work / "release-srk-hash.bin"
        argv = [shutil.which("nxpcrypto"), "rot", "calculate-hash", "-f", signer.FAMILY, "-o", str(output)]
        for certificate in certificates:
            argv += ["-k", str(certificate)]
        code, out = signer._run(argv)
        self.assertEqual(0, code, out[-1500:])
        record = json.loads(self.record.read_text())
        self.assertEqual(output.read_bytes().hex(), record["srk_hash"])
        self.assertEqual(4, record["srk_count"])

    def test_an_image_of_the_recorded_set_passes(self):
        for medium in MEDIA:
            with self.subTest(medium=medium):
                code, out, err = self.verify(medium, "release")
                self.assertEqual(0, code, err)
                self.assertTrue(out.startswith("PASS: "), out)
                self.assertIn("SRK 0 of 4", out)

    def test_an_image_of_another_set_fails(self):
        for medium in MEDIA:
            with self.subTest(medium=medium):
                code, out, err = self.verify(medium, "other")
                self.assertEqual(1, code, out)
                self.assertTrue(err.startswith("FAIL: "), err)
                self.assertIn("SRK table hash", err)

    def test_an_image_signed_with_a_spare_srk_passes_only_when_that_srk_is_expected(self):
        for index in (1, 2, 3):
            with self.subTest(srk=index):
                code, out, err = self.verify("nor", f"release-srk{index}", "--srk-index", str(index))
                self.assertEqual(0, code, err)
                self.assertIn(f"SRK {index} of 4", out)
                code, out, err = self.verify("nor", f"release-srk{index}")
                self.assertEqual(1, code, out)
                self.assertIn(f"Install SRK selects SRK {index}, not the expected SRK 0", err)

    def test_no_key_material_reaches_the_record_or_the_output(self):
        table = (self.work / "release" / "srk_table.bin").read_bytes()
        text = (self.record.read_text() + self.write_output + "".join(self.verify("nor", "release")[1:])).lower()
        offset = 4
        while offset < len(table):
            # The first 16 bytes of each SRK modulus (an entry holds a 12-byte head, then the modulus).
            self.assertNotIn(table[offset + 12:offset + 28].hex(), text)
            offset += struct.unpack_from(">H", table, offset + 1)[0]
        self.assertNotIn("private key", text)

    def test_keys_stay_outside_the_repository(self):
        self.assertEqual([], list(shared.REPO.rglob("*_key.pem")))
        self.assertEqual([], list(shared.REPO.rglob("srk_table.bin")))


if __name__ == "__main__":
    unittest.main()
