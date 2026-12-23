#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Verify HAB-signed images with zephyr/boot/hab_verify_image.py: images that the pinned SPSDK signed.

The file is named test_hab_signing.py so that the hab-signing CI check, which runs
`unittest discover -s tests/build -p test_hab_signing.py` with the pinned SPSDK on PATH and
CRUX_REQUIRE_SPSDK=1, selects it. The build-tests check finds it too and skips it there, because that
job installs no SPSDK. The verifier itself uses no SPSDK: it needs the `cryptography` package, which
the pinned SPSDK environment holds (tests/target/hab-constraints.txt).

The tests create two throwaway RSA-3072 key sets in a temporary directory outside every Git work tree
and delete them. Valid images come from zephyr/boot/hab_sign_image.py. Images signed with a wrong key
are made by calling `nxpimage hab export` directly, because the signing tool refuses such key sets.
Nothing here says what a boot ROM accepts.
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


shared = _load("test_hab_sign_image_shared_for_verify_spsdk", BUILD / "test_hab_sign_image.py")
tool = shared.tool
REPO, START, IVT, LOAD = shared.REPO, shared.START, shared.IVT, shared.LOAD
VERIFIER = REPO / "zephyr/boot/hab_verify_image.py"
verifier = _load("hab_verify_image_under_spsdk_test", VERIFIER)
MEDIA = ("nor", "emmc")


def csf_offset(image, medium):
    return struct.unpack_from("<I", image, IVT[medium] + 24)[0] - START[medium]


def commands(image, medium):
    """(offset, tag, length) of each CSF command, offsets in the file."""
    at = csf_offset(image, medium)
    end, offset, found = at + struct.unpack_from(">H", image, at + 1)[0], at + 4, []
    while offset < end:
        tag, length = image[offset], struct.unpack_from(">H", image, offset + 1)[0]
        found.append((offset, tag, length))
        offset += length
    return found


def flipped(image, offset):
    data = bytearray(image)
    data[offset] ^= 0x01
    return bytes(data)


def rewritten_signature(image, medium, signed=lambda items: items, signer=lambda items: items):
    """image with its image signature record written again, and the file grown to hold it. signed and signer map
    the DER fields of the SignedData and of its signer info to the new ones. The signature value stays valid,
    because it covers neither."""
    location = commands(image, medium)[4][0] + 8
    record = csf_offset(image, medium) + struct.unpack_from(">I", image, location)[0]
    end = record + struct.unpack_from(">H", image, record + 1)[0]
    der = image[record + 4:end]

    def fields(element):
        return [der[item[1]:item[3]] for item in verifier._children(der, element)]

    content_type, explicit = verifier._children(der, verifier._der(der, 0))
    signed_data = verifier._children(der, explicit)[0]
    info = verifier._children(der, verifier._children(der, signed_data)[3])[0]
    new_info = shared.der(0x31, shared.seq(*signer(fields(info))))
    new_signed = shared.seq(*signed(fields(signed_data)[:3] + [new_info]))
    body = shared.seq(der[content_type[1]:content_type[3]], shared.der(0xA0, new_signed))
    data = image[:record] + struct.pack(">BHB", 0xD8, 4 + len(body), image[record + 3]) + body
    return data + bytes(max(len(image) - len(data), -len(data) % 512))


@unittest.skipUnless(shared.HAVE_SPSDK or shared.REQUIRED,
                     "SPSDK (nxpimage, nxpcrypto) is not installed; see tests/target/hab-requirements.txt")
class IndependentVerification(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not shared.HAVE_SPSDK:
            raise AssertionError("CRUX_REQUIRE_SPSDK=1 but nxpimage or nxpcrypto is not on PATH")
        cls._tmp = tempfile.TemporaryDirectory(prefix="crux-hab-verify-")
        cls.addClassCleanup(cls._tmp.cleanup)
        cls.work = Path(cls._tmp.name).resolve()
        if tool.git_work_tree(cls.work) is not None:
            raise AssertionError("the throwaway key directory must be outside every Git work tree")
        for name in ("release", "other"):
            if tool.main(["keys", "-o", str(cls.work / name), "--key-size", "3072"]) != 0:
                raise AssertionError(f"creating the {name} key set failed")
        cls.hash = {name: cls.rot_hash(name) for name in ("release", "other")}
        cls.inputs, cls.signed = {}, {}
        for medium in MEDIA:
            cls.inputs[medium] = shared.zephyr_image(medium)
            source = cls.work / f"{medium}.bin"
            source.write_bytes(cls.inputs[medium])
            for name in ("release", "other"):
                output = cls.work / f"{medium}-{name}.signed.bin"
                if tool.main(["sign", str(source), "--medium", medium, "--keys", str(cls.work / name),
                              "--key-size", "3072", "-o", str(output)]) != 0:
                    raise AssertionError(f"signing the {medium} image with the {name} set failed")
                cls.signed[medium, name] = output.read_bytes()
            # The same release set, signed with its second SRK, as after moving off SRK 0.
            output = cls.work / f"{medium}-release-srk1.signed.bin"
            if tool.main(["sign", str(source), "--medium", medium, "--keys", str(cls.work / "release"),
                          "--key-size", "3072", "-o", str(output), "--srk-index", "1"]) != 0:
                raise AssertionError(f"signing the {medium} image with SRK 1 of the release set failed")
            cls.signed[medium, "release-srk1"] = output.read_bytes()
            # The same release set and input, as a dedicated revocation image with the Unlock command.
            output = cls.work / f"{medium}-revocation.signed.bin"
            if tool.main(["sign", str(source), "--medium", medium, "--keys", str(cls.work / "release"),
                          "--key-size", "3072", "-o", str(output), "--unlock-srk-revocation"]) != 0:
                raise AssertionError(f"signing the {medium} revocation image failed")
            cls.signed[medium, "revocation"] = output.read_bytes()
            # The same revocation image, signed with the second SRK.
            output = cls.work / f"{medium}-revocation-srk1.signed.bin"
            if tool.main(["sign", str(source), "--medium", medium, "--keys", str(cls.work / "release"),
                          "--key-size", "3072", "-o", str(output), "--srk-index", "1",
                          "--unlock-srk-revocation"]) != 0:
                raise AssertionError(f"signing the {medium} revocation image with SRK 1 failed")
            cls.signed[medium, "revocation-srk1"] = output.read_bytes()

    @classmethod
    def rot_hash(cls, name):
        """The SRK hash as `nxpcrypto rot calculate-hash` gives it: the value a release fuses."""
        certificates = sorted((cls.work / name / "crts").glob("SRK*_rsa3072_ca_cert.pem"))
        output = cls.work / f"{name}-srk-hash.bin"
        argv = [shutil.which("nxpcrypto"), "rot", "calculate-hash", "-f", tool.FAMILY, "-o", str(output)]
        for certificate in certificates:
            argv += ["-k", str(certificate)]
        code, out = tool._run(argv)
        if code or not output.is_file():
            raise AssertionError(f"nxpcrypto rot calculate-hash failed:\n{out[-1500:]}")
        return output.read_bytes().hex()

    def forged(self, medium, replace, sections=""):
        """An image that `nxpimage hab export` signs from the release set with some files replaced.

        replace maps a file name of the signing tool's work folder (tool.CSF_KEY and so on) to the file
        that takes its place. No key check runs before the export, unlike in the signing tool. sections is
        config text for more CSF commands after those of the signing tool.
        """
        work = Path(tempfile.mkdtemp(prefix="forge-", dir=self.work))
        keys = self.work / "release"
        files = {tool.SRK_TABLE: keys / "srk_table.bin", tool.CSFK_CERT: keys / "crts/CSF0_0_rsa3072_cert.pem",
                 tool.CSF_KEY: keys / "keys/CSF0_0_rsa3072_key.pem", tool.IMG_CERT: keys / "crts/IMG0_0_rsa3072_cert.pem",
                 tool.IMG_KEY: keys / "keys/IMG0_0_rsa3072_key.pem"}
        files.update(replace)
        for name, source in files.items():
            shutil.copyfile(source, work / name)
        parts = tool.split_image(self.inputs[medium], medium)
        (work / "payload.bin").write_bytes(parts["payload"])
        (work / "dcd.bin").write_bytes(parts["dcd"])
        (work / "config.yaml").write_text(tool.make_config(parts, medium, True) + sections)
        code, out = tool._run([shutil.which("nxpimage"), "hab", "export", "-c", "config.yaml", "-o", "container.bin"],
                              cwd=work)
        self.assertEqual(0, code, out[-1500:])
        image = parts["prefix"] + (work / "container.bin").read_bytes()
        shutil.rmtree(work)
        return image

    def verify(self, image, medium, srk_hash=None, extra=()):
        path = self.work / "under-test.bin"
        path.write_bytes(image)
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = verifier.main([str(path), "--medium", medium, "--srk-hash", srk_hash or self.hash["release"],
                                  *extra])
        return code, out.getvalue(), err.getvalue()

    def assert_fails(self, result, phrase):
        code, out, err = result
        self.assertEqual(1, code, out + err)
        self.assertEqual("", out)
        self.assertEqual(1, len(err.strip().splitlines()), err)
        self.assertTrue(err.startswith("FAIL: "), err)
        self.assertIn(phrase, err)

    # --- valid images ---

    def test_a_signed_image_passes(self):
        for medium in MEDIA:
            with self.subTest(medium=medium):
                code, out, err = self.verify(self.signed[medium, "release"], medium)
                self.assertEqual(0, code, err)
                self.assertEqual("", err)
                self.assertTrue(out.startswith("PASS: "), out)
                self.assertIn("does not show that a boot ROM accepts", out)

    def test_the_verifier_computes_the_srk_hash_that_spsdk_computes(self):
        for name in ("release", "other"):
            with self.subTest(set=name):
                table = (self.work / name / "srk_table.bin").read_bytes()
                self.assertEqual(self.hash[name], verifier.srk_table_hash(table[4:]).hex())

    def test_the_verifier_loads_no_spsdk_module(self):
        self.assertEqual(0, self.verify(self.signed["nor", "release"], "nor")[0])
        self.assertEqual([], [name for name in sys.modules if name.split(".")[0] == "spsdk"])

    def test_the_command_line_passes_and_fails_with_its_exit_status(self):
        path = self.work / "cli.bin"
        path.write_bytes(self.signed["emmc", "release"])
        argv = [sys.executable, str(VERIFIER), str(path), "--medium", "emmc", "--srk-hash"]
        passed = subprocess.run(argv + [self.hash["release"]], capture_output=True, text=True)
        self.assertEqual(0, passed.returncode, passed.stderr)
        failed = subprocess.run(argv + [self.hash["other"]], capture_output=True, text=True)
        self.assertEqual(1, failed.returncode, failed.stdout)
        self.assertIn("SRK table hash", failed.stderr)

    # --- the SRK in use ---

    def test_an_image_signed_with_srk_1_passes_against_the_same_srk_hash_and_names_srk_1(self):
        for medium in MEDIA:
            with self.subTest(medium=medium):
                code, out, err = self.verify(self.signed[medium, "release-srk1"], medium, extra=("--srk-index", "1"))
                self.assertEqual(0, code, err)
                self.assertTrue(out.startswith("PASS: "), out)
                self.assertIn("chain to SRK 1", out)

    def test_a_verify_that_expects_srk_0_refuses_an_srk_1_image(self):
        for medium in MEDIA:
            for extra in ((), ("--srk-index", "0")):
                with self.subTest(medium=medium, extra=extra):
                    self.assert_fails(self.verify(self.signed[medium, "release-srk1"], medium, extra=extra),
                                      "Install SRK selects SRK 1, not the expected SRK 0")

    def test_a_verify_that_expects_srk_1_refuses_an_srk_0_image(self):
        self.assert_fails(self.verify(self.signed["nor", "release"], "nor", extra=("--srk-index", "1")),
                          "Install SRK selects SRK 0, not the expected SRK 1")

    def test_an_srk_1_image_with_its_index_changed_to_0_is_refused(self):
        """The CSF signature covers Install SRK, and the certificates chain to SRK 1, not SRK 0."""
        image = self.signed["nor", "release-srk1"]
        offset, _, _ = commands(image, "nor")[0]
        changed = bytearray(image)
        changed[offset + 6] = 0  # the source index of Install SRK
        self.assert_fails(self.verify(bytes(changed), "nor"), "not signed by SRK 0")

    # --- the Unlock command of a revocation image ---

    def test_a_revocation_image_ends_its_csf_with_the_srk_revocation_unlock(self):
        """The bytes that the pinned SPSDK writes: Unlock 0xB2, length 8, engine OCOTP 0x21, feature word 2."""
        for medium in MEDIA:
            with self.subTest(medium=medium):
                image = self.signed[medium, "revocation"]
                found = commands(image, medium)
                self.assertEqual([0xBE, 0xBE, 0xCA, 0xBE, 0xCA, 0xB2], [tag for _, tag, _ in found])
                offset, _, length = found[-1]
                self.assertEqual("b200082100000002", image[offset:offset + length].hex())
                self.assertEqual([0xBE, 0xBE, 0xCA, 0xBE, 0xCA],
                                 [tag for _, tag, _ in commands(self.signed[medium, "release"], medium)])

    def test_a_revocation_image_passes_only_with_the_option(self):
        for medium in MEDIA:
            with self.subTest(medium=medium):
                image = self.signed[medium, "revocation"]
                code, out, err = self.verify(image, medium, extra=("--unlock-srk-revocation",))
                self.assertEqual(0, code, err)
                self.assertTrue(out.startswith("PASS: "), out)
                self.assertIn("a revocation image and not a release image", out)
                self.assert_fails(self.verify(image, medium), "an Unlock command at CSF offset")

    def test_a_release_image_fails_with_the_option(self):
        for medium in MEDIA:
            with self.subTest(medium=medium):
                self.assert_fails(self.verify(self.signed[medium, "release"], medium,
                                              extra=("--unlock-srk-revocation",)), "holds no Unlock command")

    def test_a_revocation_image_with_its_unlock_cut_off_is_refused(self):
        """The CSF signature covers the Unlock, so shortening the CSF does not make a release image."""
        for medium in MEDIA:
            with self.subTest(medium=medium):
                image = bytearray(self.signed[medium, "revocation"])
                header = csf_offset(bytes(image), medium)
                length = struct.unpack_from(">H", image, header + 1)[0]
                struct.pack_into(">H", image, header + 1, length - 8)
                self.assert_fails(self.verify(bytes(image), medium), "CSF signature does not verify")

    def test_other_unlock_commands_that_spsdk_writes_are_refused_with_the_option(self):
        """Validly signed images with other Unlock commands, which the signing tool cannot make."""
        revoke = "  - Unlock:\n      Unlock_Engine: OCOTP\n      Unlock_Features: SRK REVOKE\n"
        uid = "      Unlock_UID: '0x1, 0x23, 0x45, 0x67'\n"
        cases = [("another engine", "  - Unlock:\n      Unlock_Engine: CAAM\n      Unlock_Features: MID\n",
                  "unlocks engine 0x1d, not OCOTP"),
                 ("another feature with a UID",
                  "  - Unlock:\n      Unlock_Engine: OCOTP\n      Unlock_Features: SCS\n" + uid, "has length 16, not 8"),
                 ("an additional feature with a UID", "  - Unlock:\n      Unlock_Engine: OCOTP\n"
                  "      Unlock_Features: ['JTAG', 'SRK REVOKE']\n" + uid, "has length 16, not 8"),
                 ("two Unlock commands", revoke + revoke, "Authenticate Data, Unlock, Unlock")]
        for name, sections, phrase in cases:
            with self.subTest(case=name):
                image = self.forged("nor", {}, sections)
                self.assert_fails(self.verify(image, "nor", extra=("--unlock-srk-revocation",)), phrase)
                self.assert_fails(self.verify(image, "nor"), "an Unlock command at CSF offset")

    def test_a_revocation_image_signed_with_srk_1_passes_with_both_options_only(self):
        for medium in MEDIA:
            image = self.signed[medium, "revocation-srk1"]
            with self.subTest(medium=medium):
                code, out, err = self.verify(image, medium, extra=("--srk-index", "1", "--unlock-srk-revocation"))
                self.assertEqual(0, code, err)
                self.assertIn("SRK 1", out)
                self.assertIn("revocation image", out)
                self.assert_fails(self.verify(image, medium, extra=("--unlock-srk-revocation",)),
                                  "Install SRK selects SRK 1, not the expected SRK 0")
                self.assert_fails(self.verify(image, medium, extra=("--srk-index", "1")),
                                  "an Unlock command at CSF offset")

    # --- wrong root of trust ---

    def test_a_wrong_srk_hash_is_refused(self):
        for medium in MEDIA:
            with self.subTest(medium=medium):
                self.assert_fails(self.verify(self.signed[medium, "release"], medium, self.hash["other"]),
                                  "SRK table hash")

    def test_an_image_signed_with_another_key_set_is_refused(self):
        self.assert_fails(self.verify(self.signed["nor", "other"], "nor"), "SRK table hash")

    # --- wrong signing key ---

    def test_an_img_key_that_does_not_match_the_img_certificate_is_refused(self):
        """The case that SPSDK signs without an error."""
        keys = self.work / "release"
        for medium in MEDIA:
            with self.subTest(medium=medium):
                image = self.forged(medium, {tool.IMG_KEY: keys / "keys/CSF0_0_rsa3072_key.pem"})
                self.assert_fails(self.verify(image, medium), "image signature does not verify")

    def test_a_csf_key_that_does_not_match_the_csfk_certificate_is_refused(self):
        keys = self.work / "release"
        image = self.forged("nor", {tool.CSF_KEY: keys / "keys/IMG0_0_rsa3072_key.pem"})
        self.assert_fails(self.verify(image, "nor"), "CSF signature does not verify")

    def test_an_img_certificate_from_another_root_is_refused(self):
        other = self.work / "other"
        image = self.forged("nor", {tool.IMG_CERT: other / "crts/IMG0_0_rsa3072_cert.pem",
                                    tool.IMG_KEY: other / "keys/IMG0_0_rsa3072_key.pem"})
        self.assert_fails(self.verify(image, "nor"), "IMG certificate is not signed by SRK 0")

    def test_a_csfk_certificate_from_another_root_is_refused(self):
        other = self.work / "other"
        image = self.forged("emmc", {tool.CSFK_CERT: other / "crts/CSF0_0_rsa3072_cert.pem",
                                     tool.CSF_KEY: other / "keys/CSF0_0_rsa3072_key.pem"})
        self.assert_fails(self.verify(image, "emmc"), "CSFK certificate is not signed by SRK 0")

    def test_an_img_key_under_2048_bits_is_refused(self):
        """An RSA-1024 IMG certificate, correctly signed by the release set's first SRK. SPSDK 3.14.1 refuses to
        sign with an RSA-1024 key, so the certificate replaces the IMG certificate record of a signed image;
        the CSF signature does not cover that record."""
        from cryptography import x509
        from cryptography.hazmat.primitives import hashes, serialization
        from cryptography.hazmat.primitives.asymmetric import rsa
        keys = self.work / "release"
        srk_key = serialization.load_pem_private_key(
            sorted((keys / "keys").glob("SRK*_rsa3072_ca_key.pem"))[0].read_bytes(), password=None)
        srk_cert = x509.load_pem_x509_certificate(
            sorted((keys / "crts").glob("SRK*_rsa3072_ca_cert.pem"))[0].read_bytes())
        small = rsa.generate_private_key(public_exponent=65537, key_size=1024)
        name = x509.Name([x509.NameAttribute(x509.NameOID.COMMON_NAME, "IMG RSA-1024 throwaway")])
        certificate = (x509.CertificateBuilder().subject_name(name).issuer_name(srk_cert.subject)
                       .public_key(small.public_key()).serial_number(x509.random_serial_number())
                       .not_valid_before(srk_cert.not_valid_before_utc).not_valid_after(srk_cert.not_valid_after_utc)
                       .sign(srk_key, hashes.SHA256()))
        der = certificate.public_bytes(serialization.Encoding.DER)
        image = bytearray(self.signed["nor", "release"])
        offset, _, _ = commands(bytes(image), "nor")[3]
        record = csf_offset(bytes(image), "nor") + struct.unpack_from(">I", image, offset + 8)[0]
        old_length, param = struct.unpack_from(">HB", image, record + 1)
        self.assertLessEqual(4 + len(der), old_length)
        image[record:record + 4 + len(der)] = struct.pack(">BHB", 0xD7, 4 + len(der), param) + der
        self.assert_fails(self.verify(bytes(image), "nor"), "RSA-1024, under RSA-2048")

    def test_a_certificate_with_an_unknown_signature_algorithm_is_one_fail_line(self):
        image = bytearray(self.signed["nor", "release"])
        offset, _, _ = commands(bytes(image), "nor")[1]
        record = csf_offset(bytes(image), "nor") + struct.unpack_from(">I", image, offset + 8)[0]
        end = record + struct.unpack_from(">H", image, record + 1)[0]
        sha256_rsa = bytes.fromhex("06092a864886f70d01010b")
        outer = bytes(image).rfind(sha256_rsa, record, end)  # the certificate's own signatureAlgorithm
        self.assertGreater(outer, record)
        image[outer + 10] = 0x63  # 1.2.840.113549.1.1.99: no algorithm
        self.assert_fails(self.verify(bytes(image), "nor"), "the CSFK certificate cannot be read")

    def test_a_certificate_with_an_unknown_version_is_one_fail_line(self):
        image = bytearray(self.signed["nor", "release"])
        offset, _, _ = commands(bytes(image), "nor")[1]
        record = csf_offset(bytes(image), "nor") + struct.unpack_from(">I", image, offset + 8)[0]
        version = bytes(image).index(bytes.fromhex("a003020102"), record)  # [0] INTEGER 2, which is X.509 v3
        self.assertLess(version, record + 16)
        image[version + 4] = 0x07
        self.assert_fails(self.verify(bytes(image), "nor"), "the CSFK certificate cannot be read")

    def test_an_srk_that_is_no_valid_rsa_key_is_one_fail_line(self):
        image = bytearray(self.signed["nor", "release"])
        offset, _, _ = commands(bytes(image), "nor")[0]
        table = csf_offset(bytes(image), "nor") + struct.unpack_from(">I", image, offset + 8)[0]
        entry = table + 4
        modulus_length, exponent_length = struct.unpack_from(">HH", image, entry + 8)
        exponent = entry + 12 + modulus_length
        image[exponent:exponent + exponent_length] = (1).to_bytes(exponent_length, "big")  # e = 1
        length = struct.unpack_from(">H", image, table + 1)[0]
        srk_hash = verifier.srk_table_hash(bytes(image[table + 4:table + length])).hex()
        self.assert_fails(self.verify(bytes(image), "nor", srk_hash), "SRK 0 is not a valid RSA public key")

    # --- tampered image ---

    def test_a_changed_payload_byte_is_refused(self):
        for medium in MEDIA:
            with self.subTest(medium=medium):
                image = flipped(self.signed[medium, "release"], LOAD[medium] + 0x10)
                self.assert_fails(self.verify(image, medium), "image signature does not verify")

    def test_a_changed_dcd_byte_is_refused(self):
        image = self.signed["nor", "release"]
        dcd = struct.unpack_from("<I", image, IVT["nor"] + 12)[0] - START["nor"]
        self.assert_fails(self.verify(flipped(image, dcd + 8), "nor"), "image signature does not verify")

    def test_a_changed_csf_command_is_refused(self):
        image = self.signed["emmc", "release"]
        offset, _, _ = commands(image, "emmc")[-1]
        # The engine configuration byte of the last Authenticate Data command.
        self.assert_fails(self.verify(flipped(image, offset + 7), "emmc"), "CSF signature does not verify")

    def test_a_changed_signature_byte_is_refused(self):
        image = self.signed["nor", "release"]
        offset, _, _ = commands(image, "nor")[-1]
        record = csf_offset(image, "nor") + struct.unpack_from(">I", image, offset + 8)[0]
        end = record + struct.unpack_from(">H", image, record + 1)[0]
        self.assert_fails(self.verify(flipped(image, end - 1), "nor"), "image signature does not verify")

    def test_a_changed_boot_data_start_is_refused(self):
        for medium in MEDIA:
            with self.subTest(medium=medium):
                image = bytearray(self.signed[medium, "release"])
                struct.pack_into("<I", image, IVT[medium] + 0x20, START[medium] + 0x1000)
                self.assert_fails(self.verify(bytes(image), medium), "the boot data start")

    # --- bytes after the CSF ---

    def test_only_fill_may_follow_the_csf(self):
        for medium in MEDIA:
            image = self.signed[medium, "release"]
            for name, tail in (("zeros", bytes(0x200)), ("erased", b"\xff" * 0x200)):
                with self.subTest(medium=medium, fill=name):
                    code, _, err = self.verify(image + tail, medium)
                    self.assertEqual(0, code, err)
            for name, tail in (("one byte", b"\x5a"), ("a second copy", image)):
                with self.subTest(medium=medium, tail=name):
                    self.assert_fails(self.verify(image + tail, medium), "is neither signed nor part of the CSF")

    def test_a_second_copy_inside_a_signature_record_is_refused(self):
        """The fields that RFC 5652 allows but no signature covers; each holds a whole second signed copy."""
        for medium in MEDIA:
            image = self.signed[medium, "release"]
            self.assertEqual(image, rewritten_signature(image, medium))  # guard: the helper changes nothing else
            copy = shared.der(0x04, image)
            cases = [("certificates", {"signed": lambda f: f[:3] + [shared.der(0xA0, copy)] + f[3:]},
                      "has 5 fields"),
                     ("revocation lists", {"signed": lambda f: f[:3] + [shared.der(0xA1, copy)] + f[3:]},
                      "has 5 fields"),
                     ("unsigned attributes", {"signer": lambda f: f + [shared.der(0xA1, copy)]}, "has 7 fields"),
                     ("signer identifier", {"signer": lambda f: f[:1] + [shared.der(0x80, image)] + f[2:]},
                      "names another signer")]
            for name, change, phrase in cases:
                with self.subTest(medium=medium, field=name):
                    self.assert_fails(self.verify(rewritten_signature(image, medium, **change), medium), phrase)

    # --- missing or unreadable CSF ---

    def test_an_image_without_a_csf_is_refused(self):
        for medium in MEDIA:
            with self.subTest(medium=medium):
                self.assert_fails(self.verify(self.inputs[medium], medium), "no CSF")
                zeroed = bytearray(self.signed[medium, "release"])
                struct.pack_into("<I", zeroed, IVT[medium] + 24, 0)
                self.assert_fails(self.verify(bytes(zeroed), medium), "no CSF")

    def test_an_image_cut_inside_its_csf_is_refused(self):
        image = self.signed["nor", "release"]
        self.assert_fails(self.verify(image[:csf_offset(image, "nor") + 0x100], "nor"), "CSF")

    def test_keys_stay_outside_the_repository(self):
        tracked = subprocess.run(["git", "-C", str(REPO), "ls-files", "--others", "--cached", "--exclude-standard"],
                                 stdout=subprocess.PIPE, text=True, check=True).stdout.splitlines()
        self.assertEqual([], [p for p in tracked if p.endswith(("_key.pem", "_cert.pem", "srk_table.bin"))])


if __name__ == "__main__":
    unittest.main()
