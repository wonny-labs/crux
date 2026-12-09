# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/check-mcuboot-spdx.py, which compares the MCUboot SBOM with the sysbuild output.

Each test makes a throwaway sysbuild-shaped build folder with ``mcuboot/zephyr/zephyr.bin`` and the
build record ``mcuboot/zephyr/zephyr.meta`` (in JSON form, which is also valid YAML, so the tests
run where PyYAML is missing), and an SPDX 2.3 document in the form that
scripts/write-mcuboot-spdx.py writes. One test runs the generator itself and checks its output.
"""
import hashlib
import importlib.util
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/check-mcuboot-spdx.py"

try:
    import yaml  # noqa: F401  PyYAML: west installs it
    HAVE_YAML = True
except ImportError:
    HAVE_YAML = False

IMAGE = b"\x00\x10\x00\x20" + bytes(range(256)) * 4
COMMIT = "725d63c9d5bc1bb572d802e7a768daf504186daf"
URL = "https://github.com/zephyrproject-rtos/mcuboot"


def sbom(sha256, commit=COMMIT, version="2.5.0", *, location=None, purl=True,
         checksums=None, purl_commit=None):
    """An SPDX 2.3 document in the form of scripts/write-mcuboot-spdx.py."""
    location = location or f"git+{URL}@{commit}"
    purl_commit = purl_commit or commit
    checksums = checksums if checksums is not None else [f"SHA256: {sha256}"]
    lines = [
        "SPDXVersion: SPDX-2.3",
        "DataLicense: CC0-1.0",
        "SPDXID: SPDXRef-DOCUMENT",
        "DocumentName: mcuboot-image",
        "DocumentNamespace: https://spdx.org/spdxdocs/mcuboot-image-0",
        "Creator: Tool: crux-write-mcuboot-spdx-1",
        "Created: 2025-12-06T00:00:00Z",
        "",
        "Relationship: SPDXRef-DOCUMENT DESCRIBES SPDXRef-mcuboot-image",
        "",
        "PackageName: mcuboot-image",
        "SPDXID: SPDXRef-mcuboot-image",
        f"PackageVersion: {version}",
        "PackageFileName: zephyr.bin",
        "PackageSupplier: Organization: Example Products",
        "PackageDownloadLocation: NOASSERTION",
        "FilesAnalyzed: false",
        *[f"PackageChecksum: {checksum}" for checksum in checksums],
        "PackageLicenseConcluded: NOASSERTION",
        "PackageLicenseDeclared: NOASSERTION",
        "PackageCopyrightText: NOASSERTION",
        "PrimaryPackagePurpose: FIRMWARE",
        f"ExternalRef: PACKAGE-MANAGER purl pkg:generic/mcuboot-image@{version}"
        f"?checksum=sha256:{sha256}",
        "",
        "PackageName: mcuboot",
        "SPDXID: SPDXRef-mcuboot",
        f"PackageVersion: {version}",
        "PackageSupplier: Organization: zephyrproject-rtos",
        f"PackageDownloadLocation: {location}",
        "FilesAnalyzed: false",
        "PackageLicenseConcluded: NOASSERTION",
        "PackageLicenseDeclared: Apache-2.0",
        "PackageCopyrightText: NOASSERTION",
        "PrimaryPackagePurpose: SOURCE",
    ]
    if purl:
        lines.append("ExternalRef: PACKAGE-MANAGER purl "
                     f"pkg:github/zephyrproject-rtos/mcuboot@{purl_commit}")
    lines += ["", "Relationship: SPDXRef-mcuboot-image GENERATED_FROM SPDXRef-mcuboot", ""]
    return "\n".join(lines)


def meta(revision=COMMIT, tags=("v2.5.0",), name="mcuboot"):
    """The build record as Zephyr's scripts/zephyr_module.py --meta-out writes it."""
    module = {"name": name, "path": "/workdir/bootloader/mcuboot", "revision": revision,
              "remote": URL}
    if tags:
        module["tags"] = list(tags)
    return {"modules": [module],
            "west": {"manifest": "/workdir/crux/west.yml", "projects": [dict(module)]},
            "workspace": {"dirty": False, "extra": False, "off": False},
            "zephyr": {"path": "/workdir/zephyr", "revision": "a" * 40}}


class CheckMcubootSpdxTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()
        self.build = self.root / "build"
        self.image_dir = self.build / "mcuboot/zephyr"
        self.image_dir.mkdir(parents=True)
        self.image = self.image_dir / "zephyr.bin"
        self.image.write_bytes(IMAGE)
        self.meta = self.image_dir / "zephyr.meta"
        self.write_meta(meta())
        self.sha256 = hashlib.sha256(IMAGE).hexdigest()
        self.spdx = self.root / "sbom/mcuboot-image.spdx"
        self.spdx.parent.mkdir()
        self.spdx.write_text(sbom(self.sha256))

    def tearDown(self):
        self.temp.cleanup()

    def write_meta(self, record):
        self.meta.write_text(json.dumps(record) + "\n")

    def run_check(self, *extra):
        command = [sys.executable, str(SCRIPT), "--build-dir", str(self.build),
                   "--spdx", str(self.spdx), *extra]
        return subprocess.run(command, capture_output=True, text=True)

    def assert_refused(self, *expected):
        result = self.run_check()
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        self.assertEqual("", result.stdout)
        lines = result.stderr.strip().splitlines()
        self.assertEqual(1, len(lines), result.stderr)
        for text in expected:
            self.assertIn(text, lines[0])
        self.assertNotIn(str(self.root), lines[0])
        return lines[0]

    def test_matching_document_passes(self):
        result = self.run_check()
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn(self.sha256, result.stdout)
        self.assertIn(COMMIT, result.stdout)

    def test_document_with_the_commit_as_version_passes(self):
        self.write_meta(meta(tags=None))
        self.spdx.write_text(sbom(self.sha256, version=COMMIT))
        result = self.run_check()
        self.assertEqual(0, result.returncode, result.stderr)

    def test_image_hash_mismatch_fails(self):
        self.image.write_bytes(IMAGE + b"\x01")
        self.assert_refused("SHA-256", "zephyr.bin")

    def test_missing_image_fails(self):
        self.image.unlink()
        self.assert_refused("zephyr.bin")

    def test_empty_image_fails(self):
        self.image.write_bytes(b"")
        self.assert_refused("zephyr.bin")

    def test_document_without_an_image_sha256_fails(self):
        self.spdx.write_text(sbom(self.sha256, checksums=[]))
        self.assert_refused("SHA-256")

    def test_document_with_two_image_sha256_values_fails(self):
        self.spdx.write_text(sbom(self.sha256, checksums=[f"SHA256: {self.sha256}",
                                                           f"SHA256: {'0' * 64}"]))
        self.assert_refused("SHA-256")

    def test_revision_mismatch_fails(self):
        self.write_meta(meta(revision="b" * 40))
        self.assert_refused("revision", "b" * 40, COMMIT)

    def test_download_location_mismatch_fails(self):
        self.spdx.write_text(sbom(self.sha256, location=f"git+{URL}@{'c' * 40}"))
        self.assert_refused("revision", "c" * 40)

    def test_purl_mismatch_fails(self):
        self.spdx.write_text(sbom(self.sha256, purl_commit="d" * 40))
        self.assert_refused("revision", "d" * 40, "ExternalRef")

    def test_version_not_from_the_build_record_fails(self):
        self.spdx.write_text(sbom(self.sha256, version="2.6.0"))
        self.assert_refused("version", "2.6.0")

    def test_document_without_a_source_revision_fails(self):
        self.spdx.write_text(sbom(self.sha256, location="NOASSERTION", purl=False))
        self.assert_refused("revision")

    def test_missing_build_record_fails(self):
        self.meta.unlink()
        self.assert_refused("zephyr.meta", "mcuboot_CONFIG_BUILD_OUTPUT_META=y")

    def test_malformed_build_record_fails(self):
        for text in ("[]\n", '{"modules": "mcuboot"}\n', '{"modules": [{"name": "mcuboot"}]}\n',
                     json.dumps(meta(revision="unknown")) + "\n"):
            with self.subTest(text=text):
                self.meta.write_text(text)
                self.assert_refused("zephyr.meta")

    def test_build_record_without_the_mcuboot_module_fails(self):
        self.write_meta(meta(name="hal_nxp"))
        self.assert_refused("zephyr.meta", "no module mcuboot")

    def test_dirty_build_fails(self):
        self.write_meta(meta(revision=COMMIT + "-dirty"))
        self.assert_refused("dirty")

    def test_build_off_the_manifest_fails(self):
        self.write_meta(meta(revision=COMMIT + "-off"))
        self.assert_refused("off")

    def test_missing_document_fails(self):
        self.spdx.unlink()
        self.assert_refused("mcuboot-image.spdx")

    def test_document_that_is_not_spdx_fails(self):
        self.spdx.write_text("not an SPDX document\n")
        self.assert_refused("mcuboot-image.spdx")

    def test_document_without_the_mcuboot_packages_fails(self):
        self.spdx.write_text(sbom(self.sha256).replace("SPDXRef-mcuboot-image", "SPDXRef-other"))
        self.assert_refused("SPDXRef-mcuboot-image")

    @unittest.skipUnless(HAVE_YAML, "PyYAML is not installed (west installs it)")
    def test_block_yaml_build_record_is_read(self):
        import yaml
        self.meta.write_text(yaml.dump(meta()))
        result = self.run_check()
        self.assertEqual(0, result.returncode, result.stderr)

    @unittest.skipUnless(HAVE_YAML, "PyYAML is not installed (west installs it)")
    def test_build_record_that_is_not_yaml_fails(self):
        self.meta.write_text("modules: [\n  - broken: {\n")
        self.assert_refused("zephyr.meta")

    @unittest.skipIf(HAVE_YAML, "PyYAML is installed")
    def test_block_yaml_without_pyyaml_is_a_usage_error(self):
        self.meta.write_text("modules:\n- name: mcuboot\n")
        result = self.run_check()
        self.assertEqual(2, result.returncode)
        self.assertIn("PyYAML", result.stderr)


class GeneratorOutputTest(unittest.TestCase):
    """The document that scripts/write-mcuboot-spdx.py writes passes the check of the same build."""

    def test_generator_output_passes_and_a_rebuilt_image_fails(self):
        spec = importlib.util.spec_from_file_location(
            "test_write_mcuboot_spdx", Path(__file__).with_name("test_write_mcuboot_spdx.py"))
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        with tempfile.TemporaryDirectory() as temp:
            fixture = module.Fixture(Path(temp).resolve())
            written = fixture.run()
            self.assertEqual(0, written.returncode, written.stderr)
            command = [sys.executable, str(SCRIPT), "--build-dir", str(fixture.build),
                       "--spdx", str(fixture.output)]
            passed = subprocess.run(command, capture_output=True, text=True, env=dict(os.environ))
            self.assertEqual(0, passed.returncode, passed.stderr)
            (fixture.build / "mcuboot/zephyr/zephyr.bin").write_bytes(IMAGE + b"\x02")
            failed = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(1, failed.returncode, failed.stderr)


if __name__ == "__main__":
    unittest.main()
