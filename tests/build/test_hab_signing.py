#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Sign a synthetic image with throwaway HAB keys and check its structure. Software only.

For each run this test generates a fresh PKI tree (RSA-3072, four SRKs) with the pinned SPSDK
`nxpcrypto pki-tree hab`, exports the SRK table, signs a synthetic application image with
`nxpimage hab export` for the NOR layout and for the SD/eMMC layout, and runs
tests/target/check_hab_structure.py on the result. Everything happens in one temporary directory
outside the repository that is deleted afterwards. The keys are never printed, never copied into
the repository, never reused and never programmed anywhere. No board, fuse, SRK hash write or closed
configuration is involved, and no vendor image is used: the input is built in memory below.

The spike tests near the end also sign through tests/target/hab_signature_provider.py, an SPSDK signature
provider of type `remote` whose remote signing service is a local stub, and check the CMS signatures in the CSF with
OpenSSL against the throwaway certificates. That is a signature check of the CMS data only: not of the SRK
table, the certificate chain or what the ROM decides.

What a pass shows: the pinned SPSDK accepts a plain binary for the RT1060 family, writes a HAB container
whose IVT, boot data, DCD pointer and CSF pointer the structure checker reads as consistent with the
declaration, and the checker rejects the controls (unsigned image declared signed, zeroed CSF pointer).
What it does NOT show: a signature check by the structure checker or by `nxpimage hab verify` (SPSDK 3.13.0
accepted a copy with a changed byte in a manual trial; only the OpenSSL check above checks signatures),
that the boot ROM accepts the image, or anything about a board. Whether SPSDK accepts a Zephyr-built image
that already has an FCB and an IVT is not tested here: the input is a plain binary.

The test needs `nxpcrypto` and `nxpimage` from SPSDK 3.13.0 on PATH (see tests/target/hab-requirements.txt),
and `openssl` for the signature checks.
Without them it is skipped, unless CRUX_REQUIRE_SPSDK=1 is set, as the CI workflow does, in which case a
missing tool fails the test.
"""
import importlib.util
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
CHECKER = REPO / "tests/target/check_hab_structure.py"
PLUGIN = REPO / "tests/target/hab_signature_provider.py"
FAMILY = "mimxrt1060"
PINNED_VERSION = "3.13.0"
KEY_TYPE = "rsa3072"
REQUIRED = os.environ.get("CRUX_REQUIRE_SPSDK") == "1"

# Layouts as the SPSDK template and the repository's records give them (docs/boot-hab-status.md).
LAYOUTS = {
    "nor": {"start": 0x60000000, "ivt": 0x1000, "load": 0x2000, "device": "flexspi_nor"},
    "emmc": {"start": 0x80000000, "ivt": 0x400, "load": 0x1000, "device": "mmc"},
}


def load_checker():
    spec = importlib.util.spec_from_file_location("check_hab_structure_signing", CHECKER)
    module = importlib.util.module_from_spec(spec)
    sys.modules["check_hab_structure_signing"] = module
    spec.loader.exec_module(module)
    return module


def run(*argv, cwd, env=None):
    result = subprocess.run(argv, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                            timeout=300, env=env)
    output = result.stdout
    if "PRIVATE KEY" in output:  # never let key material reach a log or an assertion message
        output = "[output withheld: it contained private key material]"
    return result.returncode, output


def csf_signatures(container):
    """The CMS signature and the bytes it signs, for each Authenticate Data command of a bare container.

    Read from the binary alone, with the field layout of SPSDK 3.13.0 (hab_header.py, constants.py,
    commands/cmd_auth_data.py, segments/seg_csf.py): the IVT is at file offset 0, its self word at 20 and its
    csf word at 24; the CSF header (tag 0xD4) gives the length of the command area; an Authenticate Data
    command (tag 0xCA) holds a signature offset from the CSF start and the signed blocks as (address,
    length); with no blocks it signs the CSF command area itself; the signature (tag 0xD8) wraps CMS DER.
    """
    ivt_self, csf = struct.unpack_from("<II", container, 20)
    base = csf - ivt_self
    tag, csf_len = struct.unpack_from(">BH", container, base)
    if tag != 0xD4:
        raise AssertionError(f"no CSF header at offset {base:#x}")
    found = []
    offset = base + 4
    while offset < base + csf_len:
        tag, length = struct.unpack_from(">BH", container, offset)
        if tag == 0xCA:
            location = struct.unpack_from(">I", container, offset + 8)[0]
            blocks = [struct.unpack_from(">II", container, pos) for pos in range(offset + 12, offset + length, 8)]
            if blocks:
                data = b"".join(container[a - ivt_self:a - ivt_self + n] for a, n in blocks)
            else:
                data = container[base:base + csf_len]
            sig_tag, sig_len = struct.unpack_from(">BH", container, base + location)
            if sig_tag != 0xD8:
                raise AssertionError(f"no signature at CSF offset {location:#x}")
            found.append({"kind": "image" if blocks else "csf", "data": bytes(data),
                          "cms": bytes(container[base + location + 4:base + location + sig_len])})
        offset += length
    return found


def application(start, size=0x2000):
    """A synthetic application: a vector table (initial stack, reset vector) and filler."""
    data = bytearray(b"\xa5" * size)
    struct.pack_into("<II", data, 0, 0x20010000, start + 0x2001)
    return bytes(data)


@unittest.skipUnless(shutil.which("nxpimage") and shutil.which("nxpcrypto") or REQUIRED,
                     "SPSDK (nxpimage, nxpcrypto) is not installed; see tests/target/hab-requirements.txt")
class ThrowawayHabSigning(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.nxpimage = shutil.which("nxpimage")
        cls.nxpcrypto = shutil.which("nxpcrypto")
        if not (cls.nxpimage and cls.nxpcrypto):
            raise AssertionError("CRUX_REQUIRE_SPSDK=1 but nxpimage or nxpcrypto is not on PATH")
        cls.openssl = shutil.which("openssl")
        cls.checker = load_checker()
        cls._tmp = tempfile.TemporaryDirectory(prefix="crux-hab-throwaway-")
        cls.addClassCleanup(cls._tmp.cleanup)
        cls.work = Path(cls._tmp.name).resolve()
        if REPO in cls.work.parents or cls.work == REPO:
            raise AssertionError("the throwaway key directory must be outside the repository")
        code, out = run(cls.nxpimage, "--version", cwd=cls.work)
        if PINNED_VERSION not in out:
            raise AssertionError(f"expected SPSDK {PINNED_VERSION}, got: {out.strip()[:200]}")
        # Fresh throwaway keys: never reused, never printed (the output lists file paths only).
        code, out = run(cls.nxpcrypto, "pki-tree", "hab", "-k", KEY_TYPE, "-o", "pki", "-ca", "-e", "pem",
                        cwd=cls.work)
        if code != 0:
            raise AssertionError("PKI tree generation failed:\n" + out[-1500:])
        srk_certs = sorted((cls.work / "pki" / "crts").glob(f"SRK*_{KEY_TYPE}_ca_cert.pem"))
        if len(srk_certs) != 4:
            raise AssertionError(f"expected four SRK certificates, found {len(srk_certs)}")
        args = [cls.nxpcrypto, "rot", "export", "-f", FAMILY, "-o", "srk_table.bin"]
        for cert in srk_certs:
            args += ["-k", str(cert)]
        code, out = run(*args, cwd=cls.work)
        if code != 0 or not (cls.work / "srk_table.bin").is_file():
            raise AssertionError("SRK table export failed:\n" + out[-1500:])

    def export(self, name, medium, signed, csf_signer=None, img_signer=None, env=None):
        layout = LAYOUTS[medium]
        csf_signer = csf_signer or f"type=file;file_path=pki/keys/CSF0_0_{KEY_TYPE}_key.pem"
        img_signer = img_signer or f"type=file;file_path=pki/keys/IMG0_0_{KEY_TYPE}_key.pem"
        (self.work / f"{name}.app.bin").write_bytes(application(layout["start"]))
        lines = [
            "options:",
            f"  flags: {8 if signed else 0}",
            f"  startAddress: {layout['start']:#x}",
            f"  ivtOffset: {layout['ivt']:#x}",
            f"  initialLoadSize: {layout['load']:#x}",
            f"  entryPointAddress: {layout['start'] + 0x2001:#x}",
            f"  family: {FAMILY}",
            "  signatureTimestamp: 01/01/2026 00:00:00",
            f"inputImageFile: {name}.app.bin",
            "output_format: bin",
        ]
        if signed:
            lines += [
                "sections:",
                "  - Header:",
                "      Header_Version: '4.2'",
                "      Header_HashAlgorithm: sha256",
                "      Header_Engine: ANY",
                "      Header_EngineConfiguration: 0",
                "      Header_CertificateFormat: x509",
                "      Header_SignatureFormat: CMS",
                "  - InstallSRK:",
                "      InstallSRK_Table: srk_table.bin",
                "      InstallSRK_SourceIndex: 0",
                "  - InstallCSFK:",
                f"      InstallCSFK_File: pki/crts/CSF0_0_{KEY_TYPE}_cert.pem",
                "      InstallCSFK_CertificateFormat: x509",
                "  - AuthenticateCSF:",
                "      AuthenticateCSF_EngineConfiguration: 0",
                "      AuthenticateCSF_CertificateFormat: x509",
                "      AuthenticateCSF_SignatureFormat: CMS",
                f"      Signer: {csf_signer}",
                "  - InstallKey:",
                f"      InstallKey_File: pki/crts/IMG0_0_{KEY_TYPE}_cert.pem",
                "      InstallKey_VerificationIndex: 0",
                "      InstallKey_TargetIndex: 2",
                "  - AuthenticateData:",
                "      AuthenticateData_VerificationIndex: 2",
                "      AuthenticateData_Engine: ANY",
                "      AuthenticateData_EngineConfiguration: 0",
                f"      Signer: {img_signer}",
            ]
        else:
            lines += ["sections: []"]
        (self.work / f"{name}.yaml").write_text("\n".join(lines) + "\n")
        code, out = run(self.nxpimage, "hab", "export", "-c", f"{name}.yaml", "-o", f"{name}.container.bin",
                        cwd=self.work, env=env)
        self.assertEqual(0, code, "nxpimage hab export failed:\n" + out[-1500:])
        return (self.work / f"{name}.container.bin").read_bytes()

    @staticmethod
    def device_image(medium, container):
        """The container placed at the IVT offset behind a prefix, as a device image holds it."""
        prefix = bytearray(LAYOUTS[medium]["ivt"])
        if medium == "nor":
            prefix[0:4] = b"FCFB"  # the FlexSPI configuration block tag the checker looks for
        return bytes(prefix) + container

    def check(self, data, medium, csf, layout):
        return self.checker.check_hab_structure(data, medium, csf, dcd="absent", layout=layout)

    def test_signed_container_and_device_image_are_consistent(self):
        for medium in LAYOUTS:
            with self.subTest(medium=medium):
                container = self.export(f"signed-{medium}", medium, signed=True)
                report = self.check(container, medium, "present", "container")
                self.assertTrue(report["ok"], report)
                self.assertTrue(report["csf"]["present"])
                self.assertEqual(0, report["ivt"]["offset"])
                image = self.device_image(medium, container)
                report = self.check(image, medium, "present", "image")
                self.assertTrue(report["ok"], report)
                self.assertEqual(LAYOUTS[medium]["ivt"], report["ivt"]["offset"])
                self.assertIs(False, report["signature_verified"])

    def test_spsdk_verify_accepts_the_signed_container(self):
        container = self.export("verify-nor", "nor", signed=True)
        path = self.work / "verify-nor.container.bin"
        self.assertEqual(container, path.read_bytes())
        code, out = run(self.nxpimage, "hab", "verify", "-b", str(path), "-f", FAMILY, cwd=self.work)
        self.assertEqual(0, code, out[-1500:])
        self.assertIn("Succeeded", out)

    def test_unsigned_image_declared_signed_is_rejected(self):
        for medium in LAYOUTS:
            with self.subTest(medium=medium):
                container = self.export(f"plain-{medium}", medium, signed=False)
                self.assertTrue(self.check(container, medium, "absent", "container")["ok"])
                report = self.check(container, medium, "present", "container")
                self.assertFalse(report["ok"])
                self.assertEqual("structure inconsistent", report["verdict"])

    def test_zeroed_csf_pointer_is_rejected(self):
        container = bytearray(self.export("zeroed-nor", "nor", signed=True))
        struct.pack_into("<I", container, 4 + 4 * 5, 0)  # the csf word of the IVT at file offset 0
        self.assertFalse(self.check(bytes(container), "nor", "present", "container")["ok"])
        self.assertTrue(self.check(bytes(container), "nor", "absent", "container")["ok"])

    def test_changed_payload_byte_is_not_a_structure_error(self):
        # The checker is not a signature check, and this test records that: a changed payload byte
        # leaves the structure consistent.
        container = bytearray(self.export("tampered-nor", "nor", signed=True))
        container[0x1800] ^= 0xFF
        report = self.check(bytes(container), "nor", "present", "container")
        self.assertTrue(report["ok"], report)
        self.assertIs(False, report["signature_verified"])

    # --- Signature-provider spike, offline part -------------------------------------------------------
    # The plugin in tests/target/hab_signature_provider.py is registered under the SPSDK entry point group
    # `spsdk.sp` and selected with `Signer: type=remote;...`. It hashes with SHA-256 and passes only the digest
    # to a sign-digest call (RS256, digest in, raw signature out); that this matches the sign operation of
    # any particular cloud key service is not verified. In this spike that call is a local stub over a
    # throwaway key file: no service is called.

    def plugin_env(self):
        """An environment in which nxpimage finds the plugin through its entry point."""
        # A minimal installed-distribution record (dist-info with entry_points.txt), so that the
        # pinned SPSDK finds the plugin as it finds an installed one, without pip or a network.
        site = self.work / "plugin-site"
        dist = site / "crux_hab_signature_provider-0.0.0.dist-info"
        dist.mkdir(parents=True, exist_ok=True)
        shutil.copy(PLUGIN, site / PLUGIN.name)
        (dist / "METADATA").write_text("Metadata-Version: 2.1\nName: crux-hab-signature-provider\nVersion: 0.0.0\n")
        (dist / "entry_points.txt").write_text(f"[spsdk.sp]\nremote = {PLUGIN.stem}\n")
        env = dict(os.environ)
        env["PYTHONPATH"] = os.pathsep.join(p for p in (str(site), env.get("PYTHONPATH")) if p)
        return env

    @staticmethod
    def stub_signer(role):
        return f"type=remote;stub_key_file=pki/keys/{role}0_0_{KEY_TYPE}_key.pem"

    def openssl_verify(self, name, signature, cert):
        if not self.openssl:
            if REQUIRED:
                self.fail("CRUX_REQUIRE_SPSDK=1 but openssl is not on PATH")
            self.skipTest("openssl is not on PATH")
        (self.work / f"{name}.cms.der").write_bytes(signature["cms"])
        (self.work / f"{name}.content.bin").write_bytes(signature["data"])
        return run(self.openssl, "cms", "-verify", "-binary", "-inform", "DER", "-in", f"{name}.cms.der",
                   "-content", f"{name}.content.bin", "-certfile", str(cert), "-nointern", "-noverify",
                   "-out", os.devnull, cwd=self.work)

    def cert(self, role):
        return self.work / "pki" / "crts" / f"{role}0_0_{KEY_TYPE}_cert.pem"

    def test_plugin_signs_the_same_container_as_the_key_file(self):
        # RSASSA-PKCS1-v1_5 is deterministic and the signing time is fixed, so the same key must give the
        # same bytes whichever signer SPSDK calls.
        for medium in LAYOUTS:
            with self.subTest(medium=medium):
                by_file = self.export(f"file-{medium}", medium, signed=True)
                by_plugin = self.export(f"remote-{medium}", medium, signed=True, csf_signer=self.stub_signer("CSF"),
                                        img_signer=self.stub_signer("IMG"), env=self.plugin_env())
                self.assertEqual(by_file, by_plugin)
                report = self.check(by_plugin, medium, "present", "container")
                self.assertTrue(report["ok"], report)

    def test_openssl_verifies_both_csf_signatures_of_the_plugin_output(self):
        for medium in LAYOUTS:
            with self.subTest(medium=medium):
                container = self.export(f"remote-verify-{medium}", medium, signed=True,
                                        csf_signer=self.stub_signer("CSF"), img_signer=self.stub_signer("IMG"),
                                        env=self.plugin_env())
                signatures = {s["kind"]: s for s in csf_signatures(container)}
                self.assertEqual({"csf", "image"}, set(signatures))
                for kind, role in (("csf", "CSF"), ("image", "IMG")):
                    code, out = self.openssl_verify(f"remote-{medium}-{kind}", signatures[kind], self.cert(role))
                    self.assertEqual(0, code, out[-1500:])
                    self.assertIn("Verification successful", out)

    def test_wrong_key_is_signed_by_spsdk_and_rejected_by_openssl(self):
        # In SPSDK 3.13.0 the command constructor compares the signer's key with the certificate
        # (commands/cmd_auth_data.py lines 147-154) only when both are passed together, and load_from_config
        # never passes both: Authenticate CSF passes the certificate and sets the signer afterwards,
        # Authenticate Data passes the signer and sets the certificate afterwards. So the export succeeds
        # with a wrong key, and only the signature check catches it.
        container = self.export("remote-wrong-key", "nor", signed=True, csf_signer=self.stub_signer("IMG"),
                                img_signer=self.stub_signer("CSF"), env=self.plugin_env())
        self.assertTrue(self.check(container, "nor", "present", "container")["ok"])
        signatures = {s["kind"]: s for s in csf_signatures(container)}
        for kind, role in (("csf", "CSF"), ("image", "IMG")):
            code, out = self.openssl_verify(f"remote-wrong-key-{kind}", signatures[kind], self.cert(role))
            self.assertNotEqual(0, code, out[-1500:])

    def test_openssl_rejects_the_wrong_certificate_and_a_changed_payload(self):
        container = bytearray(self.export("remote-negative", "nor", signed=True, csf_signer=self.stub_signer("CSF"),
                                          img_signer=self.stub_signer("IMG"), env=self.plugin_env()))
        image = next(s for s in csf_signatures(bytes(container)) if s["kind"] == "image")
        code, out = self.openssl_verify("remote-negative-wrong-cert", image, self.cert("CSF"))
        self.assertNotEqual(0, code, out[-1500:])
        container[0x1800] ^= 0xFF  # the same payload byte that the structure checker does not notice
        image = next(s for s in csf_signatures(bytes(container)) if s["kind"] == "image")
        code, out = self.openssl_verify("remote-negative-tampered", image, self.cert("IMG"))
        self.assertNotEqual(0, code, out[-1500:])

    def test_keys_stay_in_the_temporary_directory(self):
        self.assertTrue(any(self.work.rglob("*_key.pem")))
        self.assertEqual([], list(REPO.rglob("*_key.pem")))
        self.assertEqual([], list(REPO.rglob("*_cert.pem")))
        self.assertEqual([], list(REPO.rglob("srk_table.bin")))


if __name__ == "__main__":
    unittest.main()
