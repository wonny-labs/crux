#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Sign two eMMC copies with the pinned SPSDK, put them into a boot-partition image and check each copy.

The file is named test_hab_signing.py so that the hab-signing CI check, which runs
`unittest discover -s tests/build -p test_hab_signing.py` with the pinned SPSDK on PATH and
CRUX_REQUIRE_SPSDK=1, selects it. The build-tests check finds it too and skips it there, because that
job installs no SPSDK.

The test creates a throwaway RSA-3072 key set in a temporary directory outside every Git work tree and
deletes it. The two copies differ in one payload byte, standing in for a build marker. Each copy taken
out of the boot-partition image must pass tests/target/check_hab_structure.py and
zephyr/boot/hab_verify_image.py. Nothing here says what a boot ROM accepts.
"""
import contextlib
import importlib.util
import io
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest

BUILD = Path(__file__).resolve().parents[1]
SECTOR = 512
FIRST_SECTOR = 0x80  # 64 KiB: after the signed synthetic primary copy, which is far smaller
PARTITION = 0x40000
MARKER = 0x4000  # a payload byte of the synthetic image, before its end at 0x5000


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


shared = _load("test_hab_sign_image_shared_for_partition_spsdk", BUILD / "test_hab_sign_image.py")
tool, emmc_tool, REPO = shared.tool, shared.emmc_tool, shared.REPO
partition = _load("make_boot_partition_image_under_spsdk_test", REPO / "zephyr/boot/make_boot_partition_image.py")
verifier = _load("hab_verify_image_for_partition_spsdk", REPO / "zephyr/boot/hab_verify_image.py")
checker = _load("check_hab_structure_for_partition_spsdk", shared.CHECKER)


def unsigned_copy(marker, first_sector=FIRST_SECTOR):
    """The eMMC image of tests/build/test_hab_sign_image.py with one payload byte set and the table written."""
    data = bytearray(shared.zephyr_image("emmc"))
    data[MARKER] = marker
    return emmc_tool.make_image(bytes(data), secondary_sector=first_sector)


@unittest.skipUnless(shared.HAVE_SPSDK or shared.REQUIRED,
                     "SPSDK (nxpimage, nxpcrypto) is not installed; see tests/target/hab-requirements.txt")
class SignedBootPartition(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not shared.HAVE_SPSDK:
            raise AssertionError("CRUX_REQUIRE_SPSDK=1 but nxpimage or nxpcrypto is not on PATH")
        cls._tmp = tempfile.TemporaryDirectory(prefix="crux-hab-partition-")
        cls.addClassCleanup(cls._tmp.cleanup)
        cls.work = Path(cls._tmp.name).resolve()
        if tool.git_work_tree(cls.work) is not None:
            raise AssertionError("the throwaway key directory must be outside every Git work tree")
        if tool.main(["keys", "-o", str(cls.work / "keys"), "--key-size", "3072"]) != 0:
            raise AssertionError("creating the key set failed")
        cls.srk_hash = cls.rot_hash()
        cls.unsigned = {"primary": unsigned_copy(1), "secondary": unsigned_copy(2)}
        cls.signed = {name: cls.sign(name, data) for name, data in cls.unsigned.items()}

    @classmethod
    def rot_hash(cls):
        """The SRK hash as `nxpcrypto rot calculate-hash` gives it."""
        output = cls.work / "srk-hash.bin"
        argv = [shutil.which("nxpcrypto"), "rot", "calculate-hash", "-f", tool.FAMILY, "-o", str(output)]
        for certificate in sorted((cls.work / "keys" / "crts").glob("SRK*_rsa3072_ca_cert.pem")):
            argv += ["-k", str(certificate)]
        code, out = tool._run(argv)
        if code or not output.is_file():
            raise AssertionError(f"nxpcrypto rot calculate-hash failed:\n{out[-1500:]}")
        return output.read_bytes().hex()

    @classmethod
    def sign(cls, name, data, extra=()):
        source, output = cls.work / f"{name}.bin", cls.work / f"{name}.signed.bin"
        source.write_bytes(data)
        if tool.main(["sign", str(source), "--medium", "emmc", "--keys", str(cls.work / "keys"),
                      "--key-size", "3072", "-o", str(output), *extra]) != 0:
            raise AssertionError(f"signing the {name} copy failed")
        return output.read_bytes()

    def verify(self, data):
        path = self.work / "copy-under-test.bin"
        path.write_bytes(data)
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = verifier.main([str(path), "--medium", "emmc", "--srk-hash", self.srk_hash])
        return code, out.getvalue() + err.getvalue()

    def test_signing_keeps_the_secondary_image_table(self):
        table = slice(0x200, 0x214)
        self.assertEqual(self.unsigned["primary"][table], self.signed["primary"][table])
        self.assertEqual((0x00112233, FIRST_SECTOR), struct.unpack_from("<II", self.signed["primary"], 0x208))

    def test_each_extracted_copy_passes_the_structure_checker_and_the_verifier(self):
        image = partition.assemble(self.signed["primary"], self.signed["secondary"], PARTITION, bench=True)
        copies = partition.extract(image)
        self.assertEqual((self.signed["primary"], self.signed["secondary"]), copies)
        for name, copy in zip(("primary", "secondary"), copies):
            with self.subTest(copy=name):
                report = checker.check_hab_structure(copy, "emmc", "present", dcd="present")
                self.assertTrue(report["ok"], checker.format_report(report))
                code, text = self.verify(copy)
                self.assertEqual(0, code, text)
                self.assertTrue(text.startswith("PASS: "), text)

    def test_a_first_sector_that_fits_only_the_unsigned_copy_is_refused_after_signing(self):
        sectors = len(shared.zephyr_image("emmc")) // SECTOR
        signed = self.sign("tight", unsigned_copy(1, first_sector=sectors))
        self.assertGreater(len(signed) // SECTOR, sectors)
        with self.assertRaises(partition.BootPartitionError) as caught:
            partition.assemble(signed, self.signed["secondary"], PARTITION)
        self.assertIn("first sector", str(caught.exception))

    def test_the_whole_boot_partition_image_does_not_pass_as_one_signed_image(self):
        code, text = self.verify(partition.assemble(self.signed["primary"], self.signed["secondary"], PARTITION))
        self.assertEqual(1, code, text)
        self.assertIn("make_boot_partition_image.py extract", text)

    def test_a_revocation_image_is_refused_as_either_copy(self):
        revocation = self.sign("revocation", self.unsigned["primary"], ("--unlock-srk-revocation",))
        for copies in ((revocation, self.signed["secondary"]), (self.signed["primary"], revocation)):
            with self.assertRaisesRegex(partition.BootPartitionError, "an Unlock command at CSF offset"):
                partition.assemble(*copies, PARTITION)

    def test_the_bench_option_refuses_two_signatures_of_the_same_copy(self):
        with self.assertRaises(partition.BootPartitionError):
            partition.assemble(self.signed["primary"], self.signed["primary"], PARTITION, bench=True)


if __name__ == "__main__":
    unittest.main()
