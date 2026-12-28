#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tests of signature-provider signing and of the signature check after signing in zephyr/boot/hab_sign_image.py.

The sign command can take an SPSDK signer string for the CSF key or the IMG key instead of the key file
of the key set (--csf-signer, --img-signer). SPSDK signs with a key that does not match its certificate
without an error, and a key held by a signature provider cannot be compared with its certificate before
signing. So the sign command runs zephyr/boot/hab_verify_image.py on every signed image before it writes
it, and with a signer string it requires the expected SRK hash.

These tests use stand-ins for the SPSDK commands and for the check, synthetic images and the standard
library only, so the build-tests check runs them. The tests that sign through a real signature provider
with the pinned SPSDK are in hab_signature_provider_spsdk/test_hab_signing.py.
"""
import contextlib
import importlib.util
import io
from pathlib import Path
import struct
import sys
import tempfile
import types
import unittest
from unittest import mock

BUILD = Path(__file__).resolve().parent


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


shared = _load("test_hab_sign_image_shared_for_provider", BUILD / "test_hab_sign_image.py")
tool = shared.tool
verifier = _load("hab_verify_image_for_provider_test", shared.REPO / "zephyr/boot/hab_verify_image.py")
EXPECTED = "ab" * 32
CSF_SIGNER = "type=test_remote;key_id=csf"
IMG_SIGNER = "type=test_remote;key_id=img"


class SignerStrings(unittest.TestCase):
    def test_the_config_names_the_given_signer_for_each_role(self):
        parts = tool.split_image(shared.zephyr_image("nor"), "nor")
        config = tool.make_config(parts, "nor", True, signers={"csf": CSF_SIGNER})
        signers = [line.strip() for line in config.splitlines() if line.strip().startswith("Signer:")]
        self.assertEqual([f'Signer: "{CSF_SIGNER}"', f"Signer: type=file;file_path={tool.IMG_KEY}"], signers)

    def test_the_default_config_signs_with_the_key_file_copies(self):
        parts = tool.split_image(shared.zephyr_image("nor"), "nor")
        config = tool.make_config(parts, "nor", True)
        self.assertIn(f"Signer: type=file;file_path={tool.CSF_KEY}", config)
        self.assertIn(f"Signer: type=file;file_path={tool.IMG_KEY}", config)


class StandInProviderSigning(unittest.TestCase):
    """The sign command with stand-ins for the SPSDK commands and for the check after signing."""

    def setUp(self):
        self._work = tempfile.TemporaryDirectory(prefix="crux-hab-provider-")
        self.addCleanup(self._work.cleanup)
        self.work = Path(self._work.name)
        self.keys = self.work / "keys"
        shared.fake_key_set(self.keys)
        self.output = self.work / "signed.bin"
        self.calls, self.checked, self.srk_indices, self.unlocks = [], [], [], []
        self.verdict = None  # None: the check passes; else the Refused or ToolMissing it raises
        self.crypto_missing = False  # True: the `cryptography` package cannot be imported

    def fake_verifier(self):
        def verify(data, medium, srk_hash, srk_index=0, unlock_srk_revocation=False):
            self.checked.append((data, medium, srk_hash))
            self.srk_indices.append(srk_index)
            self.unlocks.append(unlock_srk_revocation)
            if self.verdict is not None:
                raise self.verdict
            return "stand-in pass"

        def crypto():
            if self.crypto_missing:
                raise verifier.ToolMissing("the Python package `cryptography` is not installed")
            return ()

        return types.SimpleNamespace(verify=verify, srk_table_hash=verifier.srk_table_hash, Refused=verifier.Refused,
                                     ToolMissing=verifier.ToolMissing, _crypto=crypto)

    def stand_in(self, argv, cwd=None):
        """Each SPSDK command succeeds; export writes a container, parse reads it."""
        self.calls.append(list(argv))
        if "export" in argv:
            self.config = (Path(cwd) / "config.yaml").read_text()
            self.copies = {path.name: path.read_text() for path in Path(cwd).glob("*.pem")}
            (Path(cwd) / "container.bin").write_bytes(b"\xd1stand-in container")
        return 0, "Keys match."

    def sign(self, *extra, structure_problems=()):
        image = self.work / "mcuboot.nor.bin"
        image.write_bytes(shared.zephyr_image("nor"))
        err, out = io.StringIO(), io.StringIO()
        with mock.patch.object(tool, "_tool", lambda name: name), \
                mock.patch.object(tool, "_run", self.stand_in), \
                mock.patch.object(tool, "verify_signed", lambda *args: list(structure_problems)), \
                mock.patch.object(tool, "_load_verifier", self.fake_verifier), \
                contextlib.redirect_stderr(err), contextlib.redirect_stdout(out):
            code = tool.main(["sign", str(image), "--medium", "nor", "--keys", str(self.keys), "--key-size", "3072",
                              "-o", str(self.output), *extra])
        return code, out.getvalue(), err.getvalue()

    def test_file_key_signing_is_checked_against_the_srk_hash_of_the_key_set(self):
        code, out, err = self.sign()
        self.assertEqual(0, code, err)
        self.assertTrue(self.output.exists())
        table = (self.keys / "srk_table.bin").read_bytes()
        length = struct.unpack_from(">H", table, 1)[0]
        expected = verifier.srk_table_hash(table[4:length])
        self.assertEqual(1, len(self.checked))
        data, medium, srk_hash = self.checked[0]
        self.assertEqual(self.output.read_bytes(), data)
        self.assertEqual(("nor", expected), (medium, srk_hash))
        self.assertIn(f"the signatures verify against the SRK hash of the key set {expected.hex()} ", out)

    def test_the_expected_srk_hash_is_passed_to_the_check(self):
        code, out, err = self.sign("--srk-hash", EXPECTED)
        self.assertEqual(0, code, err)
        self.assertEqual(bytes.fromhex(EXPECTED), self.checked[0][2])
        self.assertIn(f"the signatures verify against the given SRK hash {EXPECTED} ", out)

    def test_a_refusal_of_the_check_writes_nothing(self):
        self.verdict = verifier.Refused("the CSF signature does not verify with its key")
        code, _, err = self.sign()
        self.assertEqual(1, code)
        self.assertFalse(self.output.exists())
        self.assertIn("signed image refused: the independent signature check failed: the CSF signature does not "
                      "verify with its key", err)

    def test_the_check_runs_only_after_the_structure_checks_pass(self):
        code, _, err = self.sign(structure_problems=["the payload differs from the input"])
        self.assertEqual(1, code)
        self.assertEqual([], self.checked)
        self.assertFalse(self.output.exists())

    def test_a_missing_cryptography_package_writes_nothing(self):
        self.verdict = verifier.ToolMissing("the Python package `cryptography` is not installed")
        code, _, err = self.sign()
        self.assertEqual(2, code)
        self.assertFalse(self.output.exists())
        self.assertIn("cryptography", err)

    def test_provider_signers_need_no_private_key_files_and_skip_the_file_key_check(self):
        for role in ("CSF", "IMG"):
            (self.keys / "keys" / f"{role}0_0_rsa3072_key.pem").unlink()
        code, _, err = self.sign("--csf-signer", CSF_SIGNER, "--img-signer", IMG_SIGNER, "--srk-hash", EXPECTED)
        self.assertEqual(0, code, err)
        self.assertFalse([argv for argv in self.calls if "verify" in argv], self.calls)
        self.assertIn(f'Signer: "{CSF_SIGNER}"', self.config)
        self.assertIn(f'Signer: "{IMG_SIGNER}"', self.config)
        self.assertEqual(bytes.fromhex(EXPECTED), self.checked[0][2])

    def test_one_provider_signer_keeps_the_file_key_check_of_the_other_role(self):
        (self.keys / "keys" / "CSF0_0_rsa3072_key.pem").unlink()
        code, _, err = self.sign("--csf-signer", CSF_SIGNER, "--srk-hash", EXPECTED)
        self.assertEqual(0, code, err)
        checked = [argv for argv in self.calls if "verify" in argv]
        self.assertEqual(1, len(checked), self.calls)
        self.assertEqual(tool.IMG_KEY, Path(checked[0][checked[0].index("-k1") + 1]).name)

    def test_file_key_signing_with_another_srk_is_checked_for_that_srk(self):
        shared.fake_key_set(self.keys, indices=(1,))
        code, _, err = self.sign("--srk-index", "1")
        self.assertEqual(0, code, err)
        self.assertEqual([1], self.srk_indices)

    def test_the_check_requires_the_unlock_only_when_the_option_asked_for_it(self):
        code, out, err = self.sign()
        self.assertEqual(0, code, err)
        self.assertNotIn("revocation", out)
        code, out, err = self.sign("--unlock-srk-revocation")
        self.assertEqual(0, code, err)
        self.assertEqual([False, True], self.unlocks)
        self.assertIn("a dedicated revocation image", out)
        self.assertIn("never release it", out)

    def test_a_provider_signs_a_revocation_image_with_the_same_config_line(self):
        code, _, err = self.sign("--csf-signer", CSF_SIGNER, "--img-signer", IMG_SIGNER, "--srk-hash", EXPECTED,
                                 "--unlock-srk-revocation")
        self.assertEqual(0, code, err)
        self.assertEqual(1, self.config.count("- Unlock:"))
        self.assertEqual([True], self.unlocks)

    def test_provider_signing_with_another_srk_uses_that_srk_and_is_checked_for_it(self):
        shared.fake_key_set(self.keys, indices=(2,))
        for role in ("CSF", "IMG"):
            (self.keys / "keys" / f"{role}2_0_rsa3072_key.pem").unlink()
        code, _, err = self.sign("--srk-index", "2", "--csf-signer", CSF_SIGNER, "--img-signer", IMG_SIGNER,
                                 "--srk-hash", EXPECTED)
        self.assertEqual(0, code, err)
        self.assertIn("InstallSRK_SourceIndex: 2\n", self.config)
        self.assertEqual([tool.CSFK_CERT, tool.IMG_CERT], sorted(self.copies))
        self.assertIn("crts/CSF2_0_rsa3072_cert.pem", self.copies[tool.CSFK_CERT])
        self.assertIn("crts/IMG2_0_rsa3072_cert.pem", self.copies[tool.IMG_CERT])
        self.assertEqual([2], self.srk_indices)
        self.assertEqual(bytes.fromhex(EXPECTED), self.checked[0][2])

    def test_a_provider_signer_needs_the_expected_srk_hash(self):
        code, _, err = self.sign("--csf-signer", CSF_SIGNER)
        self.assertEqual(2, code)
        self.assertEqual([], self.calls)
        self.assertIn("--srk-hash", err)

    def test_signer_strings_that_name_a_key_file_or_break_the_config_are_refused(self):
        for signer in ("type=file;file_path=csf_key.pem", "type=interactive_file;file_path=x", "file_path=x",
                       'type=test_remote;key_id="x"', "type=test_remote;key_id=x\n  - InstallKey:", "type=a;b"):
            with self.subTest(signer=signer):
                self.calls = []
                code, _, err = self.sign("--csf-signer", signer, "--srk-hash", EXPECTED)
                self.assertEqual(2, code, err)
                self.assertEqual([], self.calls)
                self.assertFalse(self.output.exists())

    def test_signer_strings_with_single_quotes_c1_controls_or_a_repeated_name_are_refused(self):
        for signer in ("type=test_remote;key_id='x'", "type=test_remote;key_id=x\x85", "type=test_remote;key_id=\x9fx",
                       "type=test_remote;key_id=a;key_id=b", "type=test_remote;type=file"):
            with self.subTest(signer=signer):
                self.calls = []
                code, _, err = self.sign("--csf-signer", signer, "--srk-hash", EXPECTED)
                self.assertEqual(2, code, err)
                self.assertEqual([], self.calls)
                self.assertFalse(self.output.exists())

    def test_a_signer_string_with_other_non_ascii_text_is_accepted(self):
        code, _, err = self.sign("--csf-signer", "type=test_remote;key_id=\xe9", "--srk-hash", EXPECTED)
        self.assertEqual(0, code, err)

    def test_a_missing_cryptography_package_stops_before_a_provider_signs(self):
        self.crypto_missing = True
        code, _, err = self.sign("--csf-signer", CSF_SIGNER, "--img-signer", IMG_SIGNER, "--srk-hash", EXPECTED)
        self.assertEqual(2, code)
        self.assertEqual([], [argv for argv in self.calls if "export" in argv])
        self.assertEqual([], self.checked)
        self.assertFalse(self.output.exists())
        self.assertIn("cryptography", err)


class VerifierLoad(unittest.TestCase):
    def test_loading_the_verifier_writes_no_bytecode_beside_it(self):
        # tests/build/test_boot_composition.py reads every file under zephyr/boot as UTF-8.
        with tempfile.TemporaryDirectory(prefix="crux-hab-load-") as folder:
            copy = Path(folder) / "hab_verify_image.py"
            copy.write_bytes(tool.VERIFIER.read_bytes())
            # As on a CI runner: bytecode writing on, and no cache prefix that would move it elsewhere.
            previous, sys.dont_write_bytecode = sys.dont_write_bytecode, False
            try:
                with mock.patch.object(tool, "VERIFIER", copy), mock.patch.object(sys, "pycache_prefix", None):
                    module = tool._load_verifier()
                restored = sys.dont_write_bytecode
            finally:
                sys.dont_write_bytecode = previous
            self.assertTrue(callable(module.verify))
            self.assertFalse(restored)
            self.assertEqual([], sorted(path.name for path in Path(folder).iterdir() if path != copy))


if __name__ == "__main__":
    unittest.main()
