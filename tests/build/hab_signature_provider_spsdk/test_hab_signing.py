#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Sign HAB images through an SPSDK signature provider with zephyr/boot/hab_sign_image.py and the pinned SPSDK.

The provider is the test-only plug-in tests/target/hab_signature_provider.py. It hashes the data with
SHA-256 and passes only the digest to a stub of a remote signing service, which signs it with a
throwaway key file. No signing service is called and no network access is made.

The file is named test_hab_signing.py so that the hab-signing CI check, which runs
`unittest discover -s tests/build -p test_hab_signing.py` with the pinned SPSDK on PATH and
CRUX_REQUIRE_SPSDK=1, selects it. The build-tests check finds it too and skips it there, because that
job installs no SPSDK.

The tests create two throwaway RSA-3072 key sets in a temporary directory outside every Git work tree
and delete them. SPSDK finds the plug-in through its entry point group `spsdk.sp`: the tests write a
minimal installed-distribution record for it into that directory and put the directory on PYTHONPATH.
Nothing here says what a boot ROM accepts.
"""
import contextlib
import importlib.util
import io
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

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


shared = _load("test_hab_sign_image_shared_for_provider_spsdk", BUILD / "test_hab_sign_image.py")
tool = shared.tool
REPO = shared.REPO
PLUGIN = REPO / "tests/target/hab_signature_provider.py"
verifier = _load("hab_verify_image_for_provider_spsdk", REPO / "zephyr/boot/hab_verify_image.py")
MEDIA = ("nor", "emmc")


def install_plugin(site):
    """Make SPSDK find the plug-in as an installed distribution, without pip or a network: a copy of the
    module and a dist-info folder whose entry_points.txt registers it in the group `spsdk.sp`."""
    dist = site / "crux_test_signature_provider-0.0.0.dist-info"
    dist.mkdir(parents=True)
    shutil.copyfile(PLUGIN, site / PLUGIN.name)
    (dist / "METADATA").write_text("Metadata-Version: 2.1\nName: crux-test-signature-provider\nVersion: 0.0.0\n")
    (dist / "entry_points.txt").write_text(f"[spsdk.sp]\ntest_remote = {PLUGIN.stem}\n")


@unittest.skipUnless(shared.HAVE_SPSDK or shared.REQUIRED,
                     "SPSDK (nxpimage, nxpcrypto) is not installed; see tests/target/hab-requirements.txt")
class ProviderSigning(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not shared.HAVE_SPSDK:
            raise AssertionError("CRUX_REQUIRE_SPSDK=1 but nxpimage or nxpcrypto is not on PATH")
        cls._tmp = tempfile.TemporaryDirectory(prefix="crux-hab-provider-")
        cls.addClassCleanup(cls._tmp.cleanup)
        cls.work = Path(cls._tmp.name).resolve()
        if tool.git_work_tree(cls.work) is not None:
            raise AssertionError("the throwaway key directory must be outside every Git work tree")
        for name in ("release", "other"):
            if tool.main(["keys", "-o", str(cls.work / name), "--key-size", "3072"]) != 0:
                raise AssertionError(f"creating the {name} key set failed")
        cls.hash = {name: cls.srk_hash(name) for name in ("release", "other")}
        site = cls.work / "plugin-site"
        install_plugin(site)
        path = os.pathsep.join(p for p in (str(site), os.environ.get("PYTHONPATH")) if p)
        environment = mock.patch.dict(os.environ, {"PYTHONPATH": path})
        environment.start()
        cls.addClassCleanup(environment.stop)
        cls.inputs = {}
        for medium in MEDIA:
            cls.inputs[medium] = shared.zephyr_image(medium)
            (cls.work / f"{medium}.bin").write_bytes(cls.inputs[medium])

    @classmethod
    def srk_hash(cls, name):
        table = (cls.work / name / "srk_table.bin").read_bytes()
        return verifier.srk_table_hash(table[4:struct.unpack_from(">H", table, 1)[0]]).hex()

    def key(self, role, keys="release", srk=0):
        return self.work / keys / "keys" / f"{role}{srk}_0_rsa3072_key.pem"

    def certificate(self, role, keys="release", srk=0):
        return self.work / keys / "crts" / f"{role}{srk}_0_rsa3072_cert.pem"

    def signer(self, role, keys="release", srk=0):
        return f"type=test_remote;key_file={self.key(role, keys, srk)}"

    def sign(self, medium, name, *extra):
        output = self.work / f"{medium}-{name}.signed.bin"
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = tool.main(["sign", str(self.work / f"{medium}.bin"), "--medium", medium,
                              "--keys", str(self.work / "release"), "--key-size", "3072", "-o", str(output), *extra])
        return code, output, err.getvalue()

    def test_provider_signing_gives_the_bytes_of_file_key_signing(self):
        # RSASSA-PKCS1-v1_5 is deterministic and the signing time is fixed, so the same keys give the same
        # file whichever signer SPSDK calls.
        for medium in MEDIA:
            with self.subTest(medium=medium):
                code, by_file, err = self.sign(medium, "file")
                self.assertEqual(0, code, err)
                code, by_provider, err = self.sign(medium, "provider", "--csf-signer", self.signer("CSF"),
                                                   "--img-signer", self.signer("IMG"),
                                                   "--srk-hash", self.hash["release"])
                self.assertEqual(0, code, err)
                self.assertEqual(by_file.read_bytes(), by_provider.read_bytes())
                verifier.verify(by_provider.read_bytes(), medium, bytes.fromhex(self.hash["release"]))

    def test_a_provider_key_that_does_not_match_its_certificate_is_refused_after_signing(self):
        # SPSDK 3.14.1 signs with such a key without an error, so only the check after signing finds it.
        for role, wrong, message in (("csf", "IMG", "the CSF signature does not verify"),
                                     ("img", "CSF", "the image signature does not verify")):
            with self.subTest(role=role):
                signers = {"csf": self.signer("CSF"), "img": self.signer("IMG")}
                signers[role] = self.signer(wrong)
                code, output, err = self.sign("nor", f"wrong-{role}", "--csf-signer", signers["csf"],
                                              "--img-signer", signers["img"], "--srk-hash", self.hash["release"])
                self.assertEqual(1, code, err)
                self.assertFalse(output.exists())
                self.assertIn("the independent signature check failed", err)
                self.assertIn(message, err)

    def test_the_keys_of_another_set_are_refused_after_signing(self):
        # The certificates come from the release set, the provider holds the keys of the other set.
        code, output, err = self.sign("nor", "other-set", "--csf-signer", self.signer("CSF", "other"),
                                      "--img-signer", self.signer("IMG", "other"), "--srk-hash", self.hash["release"])
        self.assertEqual(1, code, err)
        self.assertFalse(output.exists())
        self.assertIn("the CSF signature does not verify", err)

    def test_an_expected_srk_hash_of_another_root_of_trust_is_refused(self):
        code, output, err = self.sign("emmc", "other-root", "--csf-signer", self.signer("CSF"),
                                      "--img-signer", self.signer("IMG"), "--srk-hash", self.hash["other"])
        self.assertEqual(1, code, err)
        self.assertFalse(output.exists())
        self.assertIn("differs from the expected", err)

    def test_provider_signing_with_another_srk_passes_with_the_keys_of_that_srk(self):
        code, output, err = self.sign("nor", "srk2", "--srk-index", "2", "--csf-signer", self.signer("CSF", srk=2),
                                      "--img-signer", self.signer("IMG", srk=2), "--srk-hash", self.hash["release"])
        self.assertEqual(0, code, err)
        verifier.verify(output.read_bytes(), "nor", bytes.fromhex(self.hash["release"]), 2)
        with self.assertRaises(verifier.Refused):
            verifier.verify(output.read_bytes(), "nor", bytes.fromhex(self.hash["release"]))

    def test_provider_keys_of_another_srk_than_the_chosen_one_are_refused_after_signing(self):
        # The certificates are those of SRK 2; the provider holds the keys that SRK 0 issued.
        code, output, err = self.sign("nor", "srk2-with-srk0-keys", "--srk-index", "2",
                                      "--csf-signer", self.signer("CSF"), "--img-signer", self.signer("IMG"),
                                      "--srk-hash", self.hash["release"])
        self.assertEqual(1, code, err)
        self.assertFalse(output.exists())
        self.assertIn("the independent signature check failed", err)
        self.assertIn("the CSF signature does not verify", err)

    def test_the_check_after_signing_decides_even_when_every_other_step_passes(self):
        def refuse(data, medium, srk_hash, srk_index=0, unlock_srk_revocation=False):
            raise verifier.Refused("refused by the test")

        stand_in = mock.Mock(verify=refuse, Refused=verifier.Refused, ToolMissing=verifier.ToolMissing)
        with mock.patch.object(tool, "_load_verifier", lambda: stand_in):
            code, output, err = self.sign("nor", "check-refuses", "--csf-signer", self.signer("CSF"),
                                          "--img-signer", self.signer("IMG"), "--srk-hash", self.hash["release"])
        self.assertEqual(1, code, err)
        self.assertFalse(output.exists())
        self.assertIn("refused by the test", err)

    def run_plugin(self, code, *args):
        """Run code with the plug-in imported as `plugin`, in a child Python, and return its stdout lines.
        The plug-in imports SPSDK; a child keeps SPSDK out of this test process, where
        hab_verify_image_spsdk checks that the verifier loads no SPSDK module."""
        script = f"import sys\nimport {PLUGIN.stem} as plugin\n{code}"
        result = subprocess.run([sys.executable, "-c", script, *map(str, args)], capture_output=True, text=True,
                                timeout=120)
        self.assertEqual(0, result.returncode, result.stderr[-1500:])
        return result.stdout.split()

    def test_the_plugin_signs_a_digest_with_rs256_only(self):
        code = "\n".join([
            "import hashlib",
            "service = plugin.StubSigningService(sys.argv[1])",
            "digest = hashlib.sha256(b'data').digest()",
            "for algorithm, value in (('PS256', digest), ('RS256', digest[:20])):",
            "    try:",
            "        service.sign_digest(algorithm, value)",
            "        print('signed')",
            "    except plugin.SPSDKError as error:",
            "        print('refused:' + str(error).replace(' ', '_'))",
            "provider = plugin.TestRemoteSignatureProvider(key_file=sys.argv[1])",
            "print(provider.signature_length)",
            "print(provider.sign(b'data') == service.sign_digest('RS256', digest))",
        ])
        refused_algorithm, refused_length, length, same = self.run_plugin(code, self.key("IMG"))
        self.assertIn("RS256_only", refused_algorithm)
        self.assertIn("32_bytes", refused_length)
        self.assertEqual(("384", "True"), (length, same))

    def test_the_plugin_compares_its_key_with_a_public_key(self):
        code = "\n".join([
            "from cryptography import x509",
            "from spsdk.crypto.keys import PublicKeyRsa",
            "provider = plugin.TestRemoteSignatureProvider(key_file=sys.argv[1])",
            "for path in sys.argv[2:]:",
            "    certificate = x509.load_pem_x509_certificate(open(path, 'rb').read())",
            "    print(provider.verify_public_key(PublicKeyRsa(certificate.public_key())))",
        ])
        found = self.run_plugin(code, self.key("IMG"), self.certificate("IMG"), self.certificate("CSF"))
        self.assertEqual(["True", "False"], found)

    def test_this_test_process_loads_no_spsdk_module(self):
        self.assertEqual([], [name for name in sys.modules if name.split(".")[0] == "spsdk"])

    def test_keys_stay_outside_the_repository(self):
        self.assertTrue(any((self.work / "release").rglob("*_key.pem")))
        tracked = subprocess.run(["git", "-C", str(REPO), "ls-files", "--others", "--cached", "--exclude-standard"],
                                 stdout=subprocess.PIPE, text=True, check=True).stdout.splitlines()
        self.assertEqual([], [p for p in tracked if p.endswith(("_key.pem", "_cert.pem", "srk_table.bin"))])
        self.assertEqual([], [p for p in tracked if p.endswith(".dist-info/entry_points.txt")])


if __name__ == "__main__":
    unittest.main()
