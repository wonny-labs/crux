# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/write-mcuboot-spdx.py, which writes the SPDX 2.3 document of the MCUboot image.

Each test makes a throwaway sysbuild-shaped build folder (``mcuboot/zephyr/zephyr.bin`` and
``.config``), a throwaway Git checkout of "MCUboot" with a LICENSE file and a tag, and a west
manifest in JSON form, which is also valid YAML, so the tests run where PyYAML is missing. The
real ``west.yml`` is read only where PyYAML is installed.
"""
import hashlib
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/write-mcuboot-spdx.py"
RELEASE = REPO / "scripts/framework/release"
sys.path.insert(0, str(RELEASE))

import check_sbom  # noqa: E402
import parse_spdx  # noqa: E402

try:
    import yaml  # noqa: F401  PyYAML: west installs it
    HAVE_YAML = True
except ImportError:
    HAVE_YAML = False

IMAGE = b"\x00\x10\x00\x20" + bytes(range(256)) * 4
APACHE = "\n                                 Apache License\n                           Version 2.0, January 2004\n"
EPOCH = "1764979200"  # 2025-12-06T00:00:00Z
GIT = ["git", "-c", "user.name=Test", "-c", "user.email=test@example.invalid",
       "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false", "-c", "init.defaultBranch=main"]


def git(cwd, *args):
    return subprocess.run([*GIT, *args], cwd=cwd, check=True, capture_output=True,
                          text=True).stdout.strip()


class Fixture:
    """A build folder, a workspace with an MCUboot checkout, and a manifest."""

    def __init__(self, root, *, tag="v2.5.0", license_text=APACHE,
                 url_base="https://github.com/zephyrproject-rtos"):
        self.root = root
        self.build = root / "build"
        image_dir = self.build / "mcuboot/zephyr"
        image_dir.mkdir(parents=True)
        (image_dir / "zephyr.bin").write_bytes(IMAGE)
        (image_dir / ".config").write_text("CONFIG_MCUBOOT=y\nCONFIG_BOOT_RAM_LOAD=y\n")
        self.workspace = root / "workspace"
        self.checkout = self.workspace / "bootloader/mcuboot"
        self.checkout.mkdir(parents=True)
        git(self.checkout, "init", "-q")
        (self.checkout / "LICENSE").write_text(license_text)
        (self.checkout / "README.md").write_text("bootloader\n")
        git(self.checkout, "add", ".")
        git(self.checkout, "commit", "-q", "-m", "release")
        if tag:
            git(self.checkout, "tag", tag)
        self.revision = git(self.checkout, "rev-parse", "HEAD")
        self.manifest = root / "west.yml"
        self.write_manifest(self.revision, url_base)
        self.output = root / "sbom/mcuboot-image.spdx"

    def write_manifest(self, revision, url_base="https://github.com/zephyrproject-rtos"):
        self.manifest.write_text(
            '{"manifest": {"remotes": [{"name": "zephyrproject-rtos", "url-base": "%s"}],'
            ' "projects": [{"name": "zephyr", "remote": "zephyrproject-rtos", "revision": "v4.5.0"},'
            ' {"name": "mcuboot", "remote": "zephyrproject-rtos", "revision": "%s",'
            ' "path": "bootloader/mcuboot", "groups": ["crux-boot"]}],'
            ' "self": {"path": "crux"}}}\n' % (url_base, revision))

    def run(self, *extra, epoch=EPOCH, output=None):
        env = dict(os.environ)
        env.pop("SOURCE_DATE_EPOCH", None)
        if epoch is not None:
            env["SOURCE_DATE_EPOCH"] = epoch
        command = [sys.executable, str(SCRIPT), "--build-dir", str(self.build),
                   "--manifest", str(self.manifest), "--workspace", str(self.workspace),
                   "--supplier", "Organization: Example Products",
                   "--output", str(output or self.output), *extra]
        return subprocess.run(command, capture_output=True, text=True, env=env)


def packages(text):
    """Package fields by PackageName; ExternalRef, PackageChecksum and Relationship as lists."""
    result = {}
    current = None
    for _number, tag, value in parse_spdx.read_pairs(text):
        if tag == "PackageName":
            current = result.setdefault(value, {"ExternalRef": [], "PackageChecksum": []})
        elif tag in ("FileName", "Relationship"):
            current = None
        elif current is not None:
            if tag in ("ExternalRef", "PackageChecksum"):
                current[tag].append(value)
            else:
                current.setdefault(tag, value)
    return result


def relationships(text):
    return [value for _n, tag, value in parse_spdx.read_pairs(text) if tag == "Relationship"]


class WriteMcubootSpdxTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()
        self.fixture = Fixture(self.root)

    def tearDown(self):
        self.temp.cleanup()

    def written(self):
        result = self.fixture.run()
        self.assertEqual(0, result.returncode, result.stderr)
        return self.fixture.output.read_text(encoding="utf-8")

    def test_document_is_valid_spdx_2_3(self):
        text = self.written()
        document = parse_spdx.parse(text)
        self.assertEqual("SPDX-2.3", document.header["SPDXVersion"])
        self.assertEqual("CC0-1.0", document.header["DataLicense"])
        self.assertEqual("mcuboot-image", document.header["DocumentName"])
        self.assertEqual("2025-12-06T00:00:00Z", document.header["Created"])
        self.assertTrue(document.header["DocumentNamespace"].startswith("https://"))
        self.assertNotIn("#", document.header["DocumentNamespace"])
        self.assertEqual(["mcuboot-image", "mcuboot"], document.package_names)

    def test_existing_element_check_finds_nothing_missing(self):
        self.written()
        count, findings = check_sbom.check_dir(self.fixture.output.parent)
        self.assertEqual(2, count)
        self.assertEqual([], findings)

    def test_image_package_carries_the_sha256_of_the_built_image(self):
        image = packages(self.written())["mcuboot-image"]
        self.assertEqual([f"SHA256: {hashlib.sha256(IMAGE).hexdigest()}"], image["PackageChecksum"])
        self.assertEqual("zephyr.bin", image["PackageFileName"])
        self.assertEqual("FIRMWARE", image["PrimaryPackagePurpose"])
        self.assertEqual("Organization: Example Products", image["PackageSupplier"])
        self.assertEqual("2.5.0", image["PackageVersion"])
        self.assertEqual("false", image["FilesAnalyzed"])
        self.assertEqual(
            [f"PACKAGE-MANAGER purl pkg:generic/mcuboot-image@2.5.0"
             f"?checksum=sha256:{hashlib.sha256(IMAGE).hexdigest()}"],
            image["ExternalRef"])

    def test_source_package_names_the_pinned_mcuboot(self):
        source = packages(self.written())["mcuboot"]
        revision = self.fixture.revision
        self.assertEqual("2.5.0", source["PackageVersion"])
        self.assertEqual("Organization: zephyrproject-rtos", source["PackageSupplier"])
        self.assertEqual(f"git+https://github.com/zephyrproject-rtos/mcuboot@{revision}",
                         source["PackageDownloadLocation"])
        self.assertEqual([f"PACKAGE-MANAGER purl pkg:github/zephyrproject-rtos/mcuboot@{revision}"],
                         source["ExternalRef"])
        self.assertEqual("Apache-2.0", source["PackageLicenseDeclared"])
        self.assertEqual("SOURCE", source["PrimaryPackagePurpose"])

    def test_relationships_tie_the_image_to_its_source(self):
        found = relationships(self.written())
        self.assertIn("SPDXRef-DOCUMENT DESCRIBES SPDXRef-mcuboot-image", found)
        self.assertIn("SPDXRef-mcuboot-image GENERATED_FROM SPDXRef-mcuboot", found)

    def test_output_is_deterministic(self):
        first = self.written()
        self.fixture.output.unlink()
        second = self.written()
        self.assertEqual(first, second)

    def test_output_holds_no_absolute_path(self):
        text = self.written()
        self.assertNotIn(str(self.root), text)
        self.assertIsNone(re.search(r"(?m)(?:^|\s)/(?:Users|home|tmp|private|workdir)/", text))

    def test_missing_image_fails_closed(self):
        (self.fixture.build / "mcuboot/zephyr/zephyr.bin").unlink()
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("zephyr.bin", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_empty_image_fails_closed(self):
        (self.fixture.build / "mcuboot/zephyr/zephyr.bin").write_bytes(b"")
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertFalse(self.fixture.output.exists())

    def test_application_image_is_refused(self):
        (self.fixture.build / "mcuboot/zephyr/.config").write_text("CONFIG_BOOTLOADER_MCUBOOT=y\n")
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("CONFIG_MCUBOOT=y", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_checkout_off_the_pin_fails_closed(self):
        (self.fixture.checkout / "README.md").write_text("changed\n")
        git(self.fixture.checkout, "commit", "-q", "-am", "local change")
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("pin", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_dirty_checkout_fails_closed(self):
        (self.fixture.checkout / "README.md").write_text("changed\n")
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("clean", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_missing_checkout_fails_closed(self):
        result = self.fixture.run("--workspace", str(self.root / "elsewhere"))
        self.assertEqual(1, result.returncode)
        self.assertFalse(self.fixture.output.exists())

    def test_project_missing_from_manifest_fails_closed(self):
        result = self.fixture.run("--project", "mcuboot-fork")
        self.assertEqual(1, result.returncode)
        self.assertIn("mcuboot-fork", result.stderr)

    def test_output_beside_west_spdx_documents_is_refused(self):
        folder = self.root / "spdx"
        folder.mkdir()
        (folder / "app.spdx").write_text("SPDXVersion: SPDX-2.3\n")
        result = self.fixture.run(output=folder / "mcuboot-image.spdx")
        self.assertEqual(2, result.returncode)
        self.assertIn("app.spdx", result.stderr)
        self.assertFalse((folder / "mcuboot-image.spdx").exists())

    def test_output_beside_west_spdx_3_documents_is_refused(self):
        folder = self.root / "spdx3"
        folder.mkdir()
        (folder / "zephyr.jsonld").write_text("{}\n")
        result = self.fixture.run(output=folder / "mcuboot-image.spdx")
        self.assertEqual(2, result.returncode)
        self.assertIn("zephyr.jsonld", result.stderr)
        self.assertFalse((folder / "mcuboot-image.spdx").exists())

    def test_output_that_is_a_folder_is_a_usage_error(self):
        self.fixture.output.mkdir(parents=True)
        result = self.fixture.run()
        self.assertEqual(2, result.returncode)
        self.assertIn("folder", result.stderr)

    def test_namespace_prefix_must_be_an_absolute_uri(self):
        result = self.fixture.run("--namespace-prefix", "spdxdocs#here")
        self.assertEqual(2, result.returncode)
        self.assertIn("--namespace-prefix", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_malformed_source_date_epoch_is_a_usage_error(self):
        result = self.fixture.run(epoch="yesterday")
        self.assertEqual(2, result.returncode)
        self.assertIn("SOURCE_DATE_EPOCH", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_supplier_must_use_an_spdx_keyword(self):
        result = self.fixture.run("--supplier", "Example Products")
        self.assertEqual(2, result.returncode)
        self.assertIn("Organization:", result.stderr)


class IdentityFallbackTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()

    def tearDown(self):
        self.temp.cleanup()

    def test_version_is_the_commit_without_a_release_tag(self):
        fixture = Fixture(self.root, tag="v2.5.0-acme1")
        result = fixture.run()
        self.assertEqual(0, result.returncode, result.stderr)
        found = packages(fixture.output.read_text(encoding="utf-8"))
        self.assertEqual(fixture.revision, found["mcuboot"]["PackageVersion"])
        self.assertEqual(fixture.revision, found["mcuboot-image"]["PackageVersion"])

    def test_unknown_licence_is_noassertion(self):
        fixture = Fixture(self.root, license_text="Some other terms\n")
        result = fixture.run()
        self.assertEqual(0, result.returncode, result.stderr)
        found = packages(fixture.output.read_text(encoding="utf-8"))
        self.assertEqual("NOASSERTION", found["mcuboot"]["PackageLicenseDeclared"])

    def test_host_other_than_github_gives_no_supplier_or_purl(self):
        fixture = Fixture(self.root, url_base="https://git.example/scm/acme")
        result = fixture.run()
        self.assertEqual(0, result.returncode, result.stderr)
        source = packages(fixture.output.read_text(encoding="utf-8"))["mcuboot"]
        self.assertEqual("NOASSERTION", source["PackageSupplier"])
        self.assertEqual([], source["ExternalRef"])
        self.assertIn("supplier", result.stderr)
        _count, findings = check_sbom.check_dir(fixture.output.parent)
        self.assertIn("mcuboot-image.spdx: mcuboot: no supplier", findings)


@unittest.skipUnless(HAVE_YAML, "PyYAML is not installed (west installs it)")
class RealManifestTest(unittest.TestCase):
    def test_crux_manifest_resolves_the_mcuboot_project(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location("write_mcuboot_spdx", SCRIPT)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        project = module.manifest_project(REPO / "west.yml", "mcuboot")
        self.assertEqual("https://github.com/zephyrproject-rtos/mcuboot", project["url"])
        self.assertEqual("725d63c9d5bc1bb572d802e7a768daf504186daf", project["revision"])
        self.assertEqual("bootloader/mcuboot", project["path"])


if __name__ == "__main__":
    unittest.main()
