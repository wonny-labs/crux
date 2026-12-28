#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Sign NOR and eMMC MCUboot test images with zephyr/boot/hab_sign_image.py and the pinned SPSDK.

The file is named test_hab_signing.py so that the hab-signing CI check, which runs
`unittest discover -s tests/build -p test_hab_signing.py` with the pinned SPSDK on PATH and
CRUX_REQUIRE_SPSDK=1, selects it as well as tests/build/test_hab_signing.py. The build-tests check
finds it too and skips it there, because that job installs no SPSDK.

The tests create throwaway RSA-3072 and RSA-2048 key sets in a temporary directory outside every Git
work tree and delete them. The images and the fixtures come from tests/build/test_hab_sign_image.py.
Each signing runs the independent signature check of zephyr/boot/hab_verify_image.py against the SRK
hash of the key set before the image is written. Nothing here says what a boot ROM accepts.
"""
import contextlib
import importlib.util
import io
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

SHARED_PATH = Path(__file__).resolve().parents[1] / "test_hab_sign_image.py"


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


shared = _load("test_hab_sign_image_shared_for_spsdk", SHARED_PATH)
tool = shared.tool
REPO, START, IVT, LOAD = shared.REPO, shared.START, shared.IVT, shared.LOAD
zephyr_image = shared.zephyr_image


@unittest.skipUnless(shared.HAVE_SPSDK or shared.REQUIRED,
                     "SPSDK (nxpimage, nxpcrypto) is not installed; see tests/target/hab-requirements.txt")
class ThrowawaySigning(unittest.TestCase):
    SIZES = (3072, 2048)

    @classmethod
    def setUpClass(cls):
        if not shared.HAVE_SPSDK:
            raise AssertionError("CRUX_REQUIRE_SPSDK=1 but nxpimage or nxpcrypto is not on PATH")
        cls.checker = _load("check_hab_structure_sign_image", shared.CHECKER)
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

    def sign(self, medium, bits, keys_bits=None, extra=()):
        output = self.work / f"{medium}-rsa{bits}{''.join(extra)}.signed.bin"
        code = tool.main(["sign", str(self.work / f"{medium}.bin"), "--medium", medium,
                          "--keys", str(self.work / f"rsa{keys_bits or bits}"), "--key-size", str(bits),
                          "-o", str(output), *extra])
        return code, output

    def test_the_unlock_option_changes_the_csf_only(self):
        for medium in ("nor", "emmc"):
            with self.subTest(medium=medium):
                code, release = self.sign(medium, 3072)
                self.assertEqual(0, code)
                code, revocation = self.sign(medium, 3072, extra=("--unlock-srk-revocation",))
                self.assertEqual(0, code)
                release, revocation = release.read_bytes(), revocation.read_bytes()
                csf = struct.unpack_from("<I", release, IVT[medium] + 24)[0] - START[medium]
                self.assertEqual(release[:csf], revocation[:csf])
                self.assertEqual(len(release), len(revocation))
                self.assertEqual(["0xbe", "0xbe", "0xca", "0xbe", "0xca"],
                                 tool.read_csf(release, medium)["commands"])
                self.assertEqual(["0xbe", "0xbe", "0xca", "0xbe", "0xca", "0xb2"],
                                 tool.read_csf(revocation, medium)["commands"])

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

    def test_each_srk_of_the_set_signs_with_the_same_srk_table(self):
        """The keys command writes CSF and IMG keys for every SRK; signing with SRK N selects N in Install SRK
        and carries the same SRK table, so the SRK hash does not change."""
        code, output = self.sign("nor", 3072)
        self.assertEqual(0, code)
        tables = {0: self.srk_table_of(output.read_bytes())}
        for index in (1, 2, 3):
            with self.subTest(index=index):
                output = self.work / f"nor-srk{index}.signed.bin"
                code = tool.main(["sign", str(self.work / "nor.bin"), "--medium", "nor", "--keys",
                                  str(self.work / "rsa3072"), "--key-size", "3072", "-o", str(output),
                                  "--srk-index", str(index)])
                self.assertEqual(0, code)
                signed = output.read_bytes()
                self.assertEqual(index, tool.read_csf(signed, "nor", "image")["srk_index"])
                tables[index] = self.srk_table_of(signed)
                self.assertEqual(tables[0], tables[index])

    @staticmethod
    def srk_table_of(signed):
        """The SRK table record that the Install SRK command of a signed NOR image points to."""
        csf = struct.unpack_from("<I", signed, IVT["nor"] + 24)[0] - START["nor"]
        location = struct.unpack_from(">I", signed, csf + 4 + 8)[0]
        length = struct.unpack_from(">H", signed, csf + location + 1)[0]
        return signed[csf + location:csf + location + length]

    def test_the_pinned_spsdk_parses_the_signed_container_of_each_medium(self):
        """The project rule: every signed image must pass `nxpimage hab parse`, NOR and eMMC alike."""
        for medium in ("nor", "emmc"):
            with self.subTest(medium=medium):
                code, output = self.sign(medium, 3072)
                self.assertEqual(0, code)
                container = self.work / f"{medium}-parse.container.bin"
                container.write_bytes(output.read_bytes()[IVT[medium]:])
                code, out = tool._run([shutil.which("nxpimage"), "hab", "parse", "-b", str(container), "-f",
                                       tool.FAMILY, "-o", str(self.work / f"{medium}-parsed")])
                self.assertEqual(0, code, out[-1500:])

    def test_a_key_that_does_not_match_its_certificate_is_refused_before_signing(self):
        keys = self.work / "mismatched-rsa3072"
        shutil.copytree(self.work / "rsa3072", keys)
        # A real RSA-3072 private key, but not the one of the IMG certificate.
        shutil.copyfile(keys / "keys" / "CSF0_0_rsa3072_key.pem", keys / "keys" / "IMG0_0_rsa3072_key.pem")
        output = self.work / "mismatched.signed.bin"
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = tool.main(["sign", str(self.work / "nor.bin"), "--medium", "nor", "--keys", str(keys),
                              "--key-size", "3072", "-o", str(output)])
        self.assertEqual(1, code)
        self.assertFalse(output.exists())
        self.assertIn("keys/IMG0_0_rsa3072_key.pem does not match crts/IMG0_0_rsa3072_cert.pem", err.getvalue())

    def test_a_key_that_spsdk_cannot_load_is_refused_as_not_checked(self):
        keys = self.work / "unloadable-rsa3072"
        shutil.copytree(self.work / "rsa3072", keys)
        # A PEM private-key header around bytes that are no key: SPSDK cannot load it.
        (keys / "keys" / "IMG0_0_rsa3072_key.pem").write_text(
            "-----BEGIN " + "PRIVATE KEY-----\nAAAA\n-----END " + "PRIVATE KEY-----\n")
        output = self.work / "unloadable.signed.bin"
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = tool.main(["sign", str(self.work / "nor.bin"), "--medium", "nor", "--keys", str(keys),
                              "--key-size", "3072", "-o", str(output)])
        self.assertEqual(1, code)
        self.assertFalse(output.exists())
        self.assertIn("keys/IMG0_0_rsa3072_key.pem could not be checked", err.getvalue())
        self.assertNotIn("does not match", err.getvalue())

    def test_a_key_folder_name_with_spsdk_and_yaml_separators_signs(self):
        # `;` and `=` split SPSDK's signer string and ` #` starts a YAML comment.
        keys = self.work / "odd;file_path=x #name"
        shutil.copytree(self.work / "rsa3072", keys)
        output = self.work / "odd-name.signed.bin"
        code = tool.main(["sign", str(self.work / "nor.bin"), "--medium", "nor", "--keys", str(keys),
                          "--key-size", "3072", "-o", str(output)])
        self.assertEqual(0, code)
        self.assertEqual([], tool.key_size_problems(tool.read_csf(output.read_bytes(), "nor", "image"), 3072))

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

    def test_the_byte_comparison_finds_a_changed_payload_byte(self):
        """A byte comparison with the input, not a signature check."""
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
