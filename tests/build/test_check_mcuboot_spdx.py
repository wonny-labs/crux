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
         checksums=None, purl_commit=None, source_version=None, image_purl=None,
         source_purl=None):
    """An SPDX 2.3 document in the form of scripts/write-mcuboot-spdx.py."""
    location = location or f"git+{URL}@{commit}"
    purl_commit = purl_commit or commit
    source_version = source_version or version
    checksums = checksums if checksums is not None else [f"SHA256: {sha256}"]
    image_purl = image_purl or f"pkg:generic/mcuboot-image@{version}?checksum=sha256:{sha256}"
    source_purl = source_purl or f"pkg:github/zephyrproject-rtos/mcuboot@{purl_commit}"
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
        f"ExternalRef: PACKAGE-MANAGER purl {image_purl}",
        "",
        "PackageName: mcuboot",
        "SPDXID: SPDXRef-mcuboot",
        f"PackageVersion: {source_version}",
        "PackageSupplier: Organization: zephyrproject-rtos",
        f"PackageDownloadLocation: {location}",
        "FilesAnalyzed: false",
        "PackageLicenseConcluded: NOASSERTION",
        "PackageLicenseDeclared: Apache-2.0",
        "PackageCopyrightText: NOASSERTION",
        "PrimaryPackagePurpose: SOURCE",
    ]
    if purl:
        lines.append(f"ExternalRef: PACKAGE-MANAGER purl {source_purl}")
    lines += ["", "Relationship: SPDXRef-mcuboot-image GENERATED_FROM SPDXRef-mcuboot", ""]
    return "\n".join(lines)


def insert_after(text, prefix, line):
    """Insert a line after the first line of the document that starts with prefix."""
    lines = text.splitlines()
    index = next(number for number, item in enumerate(lines) if item.startswith(prefix))
    lines.insert(index + 1, line)
    return "\n".join(lines) + "\n"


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

    def test_image_purl_checksum_mismatch_fails(self):
        wrong = "e" * 64
        self.spdx.write_text(sbom(self.sha256, image_purl=f"pkg:generic/mcuboot-image@2.5.0"
                                                          f"?checksum=sha256:{wrong}"))
        self.assert_refused("purl", wrong)

    def test_image_purl_with_a_second_wrong_sha256_fails(self):
        self.spdx.write_text(sbom(self.sha256, image_purl=f"pkg:generic/mcuboot-image@2.5.0"
                                                          f"?checksum=sha256:{self.sha256},"
                                                          f"sha256:{'e' * 64}"))
        self.assert_refused("purl")

    def test_image_purl_without_a_sha256_checksum_fails(self):
        self.spdx.write_text(sbom(self.sha256, image_purl="pkg:generic/mcuboot-image@2.5.0"))
        self.assert_refused("purl", "checksum")

    def test_image_purl_version_mismatch_fails(self):
        self.spdx.write_text(sbom(self.sha256, image_purl=f"pkg:generic/mcuboot-image@2.6.0"
                                                          f"?checksum=sha256:{self.sha256}"))
        self.assert_refused("purl", "2.6.0")

    def test_image_purl_of_another_package_fails(self):
        self.spdx.write_text(sbom(self.sha256, image_purl=f"pkg:generic/other-image@2.5.0"
                                                          f"?checksum=sha256:{self.sha256}"))
        self.assert_refused("purl", "other-image")

    def test_image_without_a_purl_fails(self):
        text = sbom(self.sha256)
        text = "\n".join(line for line in text.splitlines() if "pkg:generic" not in line)
        self.spdx.write_text(text + "\n")
        self.assert_refused("purl")

    def test_source_purl_with_a_qualifier_and_a_wrong_commit_fails(self):
        self.spdx.write_text(sbom(self.sha256, source_purl="pkg:github/zephyrproject-rtos/mcuboot@"
                                                           f"{'d' * 40}?vcs_url=x#boot"))
        self.assert_refused("revision", "d" * 40)

    def test_source_purl_with_a_qualifier_and_the_right_commit_passes(self):
        self.spdx.write_text(sbom(self.sha256, source_purl="pkg:github/zephyrproject-rtos/mcuboot@"
                                                           f"{COMMIT}?vcs_url=x#boot"))
        result = self.run_check()
        self.assertEqual(0, result.returncode, result.stderr)

    def test_purl_that_cannot_be_parsed_fails(self):
        self.spdx.write_text(sbom(self.sha256, source_purl="pkg:github"))
        self.assert_refused("purl", "pkg:github")

    def test_purl_in_another_category_is_still_checked(self):
        text = sbom(self.sha256).replace(
            f"ExternalRef: PACKAGE-MANAGER purl pkg:github/zephyrproject-rtos/mcuboot@{COMMIT}",
            f"ExternalRef: OTHER purl pkg:github/zephyrproject-rtos/mcuboot@{'d' * 40}")
        self.spdx.write_text(text)
        self.assert_refused("revision", "d" * 40)

    def test_purl_reference_with_two_fields_fails(self):
        text = insert_after(sbom(self.sha256), "ExternalRef: PACKAGE-MANAGER purl pkg:github",
                            f"ExternalRef: purl pkg:github/zephyrproject-rtos/mcuboot@{'d' * 40}")
        self.spdx.write_text(text)
        self.assert_refused("ExternalRef")

    def test_purl_reference_with_four_fields_fails(self):
        text = insert_after(sbom(self.sha256), "ExternalRef: PACKAGE-MANAGER purl pkg:github",
                            "ExternalRef: PACKAGE-MANAGER purl "
                            f"pkg:github/zephyrproject-rtos/mcuboot@{'d' * 40} x")
        self.spdx.write_text(text)
        self.assert_refused("ExternalRef")

    def test_purl_with_an_uppercase_scheme_is_checked(self):
        text = insert_after(sbom(self.sha256), "ExternalRef: PACKAGE-MANAGER purl pkg:github",
                            "ExternalRef: PACKAGE-MANAGER purl "
                            f"PKG:github/zephyrproject-rtos/mcuboot@{'d' * 40}")
        self.spdx.write_text(text)
        self.assert_refused("revision", "d" * 40)

    def test_extra_malformed_image_purl_next_to_a_correct_one_fails(self):
        text = insert_after(sbom(self.sha256), "ExternalRef: PACKAGE-MANAGER purl pkg:generic",
                            f"ExternalRef: purl pkg:generic/mcuboot-image@2.5.0"
                            f"?checksum=sha256:{'e' * 64}")
        self.spdx.write_text(text)
        self.assert_refused("ExternalRef")

    def test_purl_reference_that_is_not_a_purl_fails(self):
        text = insert_after(sbom(self.sha256), "ExternalRef: PACKAGE-MANAGER purl pkg:github",
                            "ExternalRef: PACKAGE-MANAGER purl github/mcuboot@1")
        self.spdx.write_text(text)
        self.assert_refused("purl")

    def test_repeated_qualifier_key_fails(self):
        self.spdx.write_text(sbom(self.sha256, image_purl=f"pkg:generic/mcuboot-image@2.5.0"
                                                          f"?checksum=sha256:{'e' * 64}"
                                                          f"&checksum=sha256:{self.sha256}"))
        self.assert_refused("checksum", "more than once")

    def test_uppercase_hex_in_the_purl_checksum_passes(self):
        self.spdx.write_text(sbom(self.sha256, image_purl=f"pkg:generic/mcuboot-image@2.5.0"
                                                          f"?checksum=sha256:{self.sha256.upper()}"))
        result = self.run_check()
        self.assertEqual(0, result.returncode, result.stderr)

    def test_uppercase_hex_in_package_checksum_passes(self):
        self.spdx.write_text(sbom(self.sha256, checksums=[f"SHA256: {self.sha256.upper()}"]))
        result = self.run_check()
        self.assertEqual(0, result.returncode, result.stderr)

    def test_package_tag_after_a_relationship_line_fails(self):
        text = insert_after(sbom(self.sha256), "ExternalRef: PACKAGE-MANAGER purl pkg:github",
                            "Relationship: SPDXRef-mcuboot-image GENERATED_FROM SPDXRef-mcuboot")
        text = insert_after(text, "Relationship: SPDXRef-mcuboot-image GENERATED_FROM",
                            f"ExternalRef: PACKAGE-MANAGER purl "
                            f"pkg:github/zephyrproject-rtos/mcuboot@{'d' * 40}")
        self.spdx.write_text(text)
        self.assert_refused("Relationship")

    def test_two_release_tags_in_the_build_record_fail(self):
        self.write_meta(meta(tags=("v2.5.0", "v2.10.0")))
        self.assert_refused("more than one release tag", "v2.10.0")

    def test_download_location_that_is_not_a_git_location_fails(self):
        self.spdx.write_text(sbom(self.sha256, location="https://example.invalid/mcuboot.tar.gz"))
        self.assert_refused("PackageDownloadLocation")

    def test_checksum_without_a_colon_fails_in_one_line(self):
        self.spdx.write_text(sbom(self.sha256, checksums=["SHA256"]))
        self.assert_refused("PackageChecksum")

    def test_wrong_version_on_the_image_only_fails(self):
        self.spdx.write_text(sbom(self.sha256, version="2.6.0", source_version="2.5.0",
                                  image_purl=f"pkg:generic/mcuboot-image@2.6.0"
                                             f"?checksum=sha256:{self.sha256}"))
        self.assert_refused("SPDXRef-mcuboot-image", "2.6.0")

    def test_wrong_version_on_the_source_only_fails(self):
        self.spdx.write_text(sbom(self.sha256, source_version="2.6.0"))
        self.assert_refused("SPDXRef-mcuboot ", "2.6.0")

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

    def test_build_record_with_two_mcuboot_modules_fails(self):
        record = meta()
        record["modules"].append(dict(record["modules"][0]))
        self.write_meta(record)
        self.assert_refused("zephyr.meta", "more than one")

    def test_build_record_revision_in_uppercase_or_short_fails(self):
        for revision in (COMMIT.upper(), COMMIT[:12]):
            with self.subTest(revision=revision):
                self.write_meta(meta(revision=revision))
                self.assert_refused("zephyr.meta", "not a Git commit")

    def test_build_record_tags_that_are_not_a_list_fail(self):
        record = meta()
        record["modules"][0]["tags"] = "v2.5.0"
        self.write_meta(record)
        self.assert_refused("zephyr.meta", "tags")

    def test_extra_or_combined_states_fail(self):
        for suffix in ("-extra", "-dirty-off"):
            with self.subTest(suffix=suffix):
                self.write_meta(meta(revision=COMMIT + suffix))
                self.assert_refused("zephyr.meta", suffix[1:])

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

    @unittest.skipIf(HAVE_YAML, "PyYAML is installed")
    def test_record_that_is_not_json_without_pyyaml_says_so(self):
        # A byte order mark makes JSON refuse the record; the message must not blame PyYAML alone.
        self.meta.write_text("﻿" + json.dumps(meta()) + "\n", encoding="utf-8")
        result = self.run_check()
        self.assertEqual(2, result.returncode)
        self.assertIn("is not JSON", result.stderr)
        self.assertEqual(1, len(result.stderr.strip().splitlines()), result.stderr)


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
