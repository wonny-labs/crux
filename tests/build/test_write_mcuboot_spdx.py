# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/write-mcuboot-spdx.py, which writes the SPDX 2.3 document of the MCUboot image.

Each test makes a throwaway sysbuild-shaped build folder (``mcuboot/zephyr/zephyr.bin``,
``.config`` and the build record ``zephyr.meta``), a throwaway Git checkout of "MCUboot" with a
LICENSE file and a tag, and a west manifest. The manifest and the build record are written in JSON
form, which is also valid YAML, so the tests run where PyYAML is missing. The real ``west.yml`` and
a block-YAML build record are read only where PyYAML is installed.
"""
import hashlib
import json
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
        self.meta = image_dir / "zephyr.meta"
        self.write_meta(self.revision, tags=[tag] if tag else None)
        self.output = root / "sbom/mcuboot-image.spdx"

    def meta_record(self, revision, tags=None, name="mcuboot"):
        """The build record as Zephyr's scripts/zephyr_module.py --meta-out writes it."""
        module = {"name": name, "path": str(self.checkout), "revision": revision,
                  "remote": "https://github.com/zephyrproject-rtos/mcuboot"}
        if tags:
            module["tags"] = tags
        zephyr = {"path": str(self.workspace / "zephyr"), "revision": "a" * 40,
                  "remote": "https://github.com/zephyrproject-rtos/zephyr"}
        return {"modules": [module],
                "west": {"manifest": str(self.manifest), "projects": [dict(module)]},
                "workspace": {"dirty": False, "extra": False, "off": False},
                "zephyr": zephyr}

    def write_meta(self, revision, tags=None, name="mcuboot"):
        self.meta.write_text(json.dumps(self.meta_record(revision, tags, name)) + "\n")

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


DEVELOPER = "Developer SBOM, not a release SBOM: written without --release."
# Build records with a state of Zephyr, another module or the workspace that --release refuses, and
# the words that name it in the refusal, the warning and the developer document.
STATE_CASES = (
    ({"zephyr": "a" * 40 + "-dirty"}, "zephyr -dirty"),
    ({"zephyr": "a" * 40 + "-off"}, "zephyr -off"),
    ({"zephyr": "a" * 40 + "-extra"}, "zephyr -extra"),
    ({"zephyr": "unknown"}, "zephyr revision unknown"),
    ({"others": [("hal_nxp", "c" * 40 + "-dirty")]}, "hal_nxp -dirty"),
    ({"others": [("hal_nxp", "c" * 40 + "-off")]}, "hal_nxp -off"),
    ({"others": [("hal_nxp", "c" * 40 + "-dirty-off")]}, "hal_nxp -dirty-off"),
    ({"others": [("hal_nxp", "unknown")]}, "hal_nxp revision unknown"),
    ({"others": [("hal_nxp", "C" * 40)]}, "hal_nxp revision not a commit"),
    ({"others": [("bad name\n", "c" * 40 + "-dirty")]}, "a module without a valid name -dirty"),
    ({"extra": True}, "extra modules"),
)


def write_record(fixture, zephyr=None, others=(), extra=False):
    """The fixture's build record with another Zephyr revision, more modules or extra modules."""
    record = fixture.meta_record(fixture.revision, tags=["v2.5.0"])
    if zephyr is not None:
        record["zephyr"]["revision"] = zephyr
    for name, revision in others:
        record["modules"].append({"name": name, "path": f"{fixture.workspace}/modules/{name}",
                                  "revision": revision})
    record["workspace"]["extra"] = extra
    fixture.meta.write_text(json.dumps(record) + "\n")


def document_comment(text):
    return next(line for line in text.splitlines() if line.startswith("DocumentComment: "))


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

    def test_revision_comes_from_the_build_record_not_the_checkout(self):
        # The checkout moves on after the build; the document still names the built commit.
        (self.fixture.checkout / "README.md").write_text("changed\n")
        git(self.fixture.checkout, "commit", "-q", "-am", "after the build")
        git(self.fixture.checkout, "tag", "v9.9.9")
        source = packages(self.written())["mcuboot"]
        revision = self.fixture.revision
        self.assertEqual("2.5.0", source["PackageVersion"])
        self.assertEqual(f"git+https://github.com/zephyrproject-rtos/mcuboot@{revision}",
                         source["PackageDownloadLocation"])

    def test_version_comes_from_the_tags_of_the_build_record(self):
        self.fixture.write_meta(self.fixture.revision, tags=["v2.6.0"])
        self.fixture.write_manifest(self.fixture.revision)
        found = packages(self.written())
        self.assertEqual("2.6.0", found["mcuboot"]["PackageVersion"])
        self.assertEqual("2.6.0", found["mcuboot-image"]["PackageVersion"])

    def test_licence_is_read_at_the_built_commit(self):
        (self.fixture.checkout / "LICENSE").write_text("Some other terms\n")
        source = packages(self.written())["mcuboot"]
        self.assertEqual("Apache-2.0", source["PackageLicenseDeclared"])

    def test_missing_build_record_fails_closed(self):
        self.fixture.meta.unlink()
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("zephyr.meta", result.stderr)
        self.assertIn("CONFIG_BUILD_OUTPUT_META=y in sysbuild/mcuboot.conf", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_malformed_build_record_fails_closed(self):
        for text in ("[]\n", '{"modules": "mcuboot"}\n', '{"modules": [{"name": "mcuboot"}]}\n'):
            with self.subTest(text=text):
                self.fixture.meta.write_text(text)
                result = self.fixture.run()
                self.assertEqual(1, result.returncode, result.stderr)
                self.assertIn("zephyr.meta", result.stderr)
                self.assertFalse(self.fixture.output.exists())

    def test_build_record_without_the_mcuboot_module_fails_closed(self):
        self.fixture.write_meta(self.fixture.revision, name="hal_nxp")
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("no module mcuboot", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_build_record_revision_that_is_not_a_commit_fails_closed(self):
        self.fixture.write_meta("unknown")
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("unknown", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_dirty_build_fails_closed(self):
        self.fixture.write_meta(self.fixture.revision + "-dirty", tags=["v2.5.0"])
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("dirty", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_build_off_the_manifest_fails_closed(self):
        self.fixture.write_meta(self.fixture.revision + "-off", tags=["v2.5.0"])
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("off", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_build_record_off_the_pin_fails_closed(self):
        self.fixture.write_meta("b" * 40)
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("pin", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_more_than_one_release_tag_fails_closed(self):
        self.fixture.write_meta(self.fixture.revision, tags=["v2.5.0", "v2.10.0"])
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("v2.10.0", result.stderr)
        self.assertEqual(1, len(result.stderr.strip().splitlines()), result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_build_record_with_two_mcuboot_modules_fails_closed(self):
        record = self.fixture.meta_record(self.fixture.revision, tags=["v2.5.0"])
        record["modules"].append(dict(record["modules"][0]))
        self.fixture.meta.write_text(json.dumps(record))
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("more than one", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_build_record_revision_in_uppercase_or_short_fails_closed(self):
        for revision in (self.fixture.revision.upper(), self.fixture.revision[:12]):
            with self.subTest(revision=revision):
                self.fixture.write_meta(revision)
                result = self.fixture.run()
                self.assertEqual(1, result.returncode)
                self.assertIn("not a Git commit", result.stderr)
                self.assertFalse(self.fixture.output.exists())

    def test_build_record_tags_that_are_not_a_list_fail_closed(self):
        record = self.fixture.meta_record(self.fixture.revision)
        record["modules"][0]["tags"] = "v2.5.0"
        self.fixture.meta.write_text(json.dumps(record))
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("tags", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_extra_or_combined_states_fail_closed(self):
        for suffix in ("-extra", "-dirty-off"):
            with self.subTest(suffix=suffix):
                self.fixture.write_meta(self.fixture.revision + suffix)
                result = self.fixture.run()
                self.assertEqual(1, result.returncode)
                self.assertIn(suffix.split("-")[1], result.stderr)
                self.assertFalse(self.fixture.output.exists())

    def test_pin_that_is_a_tag_is_resolved_in_the_checkout(self):
        self.fixture.write_manifest("v2.5.0")
        source = packages(self.written())["mcuboot"]
        self.assertIn(self.fixture.revision, source["PackageDownloadLocation"])

    def test_recorded_commit_missing_from_the_checkout_fails_closed(self):
        missing = "c" * 40
        self.fixture.write_meta(missing)
        self.fixture.write_manifest(missing)
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("lacks", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    def test_unreadable_manifest_names_no_absolute_path(self):
        self.fixture.manifest.unlink()
        self.fixture.manifest.mkdir()
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("west.yml", result.stderr)
        self.assertNotIn(str(self.root), result.stderr)
        self.assertEqual(1, len(result.stderr.strip().splitlines()), result.stderr)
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

    def test_supplier_with_a_control_or_line_break_character_is_a_usage_error(self):
        for character in ("\r", "\t", "\x0b", "\x85", " ", " "):
            with self.subTest(character=repr(character)):
                result = self.fixture.run("--supplier", f"Organization: Example{character}Products")
                self.assertEqual(2, result.returncode, result.stderr)
                self.assertIn("--supplier", result.stderr)
                self.assertFalse(self.fixture.output.exists())

    def test_supplier_with_letters_outside_ascii_is_written(self):
        # The control-character rule (str.isprintable) must not refuse ordinary names.
        for supplier in ("Organization: Müller GmbH", "Organization: 한글 제조",
                         "Person: Zoë Ñúñez"):
            with self.subTest(supplier=supplier):
                result = self.fixture.run("--supplier", supplier)
                self.assertEqual(0, result.returncode, result.stderr)
                self.assertIn(f"PackageSupplier: {supplier}\n",
                              self.fixture.output.read_text(encoding="utf-8"))

    def test_project_name_with_other_characters_is_a_usage_error(self):
        for project in ("mcu boot", "mcuboot ", "-mcuboot"):
            with self.subTest(project=repr(project)):
                result = self.fixture.run("--project", project)
                self.assertEqual(2, result.returncode, result.stderr)
                self.assertIn("--project", result.stderr)


class ManifestUrlTest(unittest.TestCase):
    """The manifest URL goes into the document, so it must stay one plain token."""

    def test_url_with_whitespace_a_control_character_or_a_fragment_fails_closed(self):
        for base in ("https://git.example/scm/a b", "https://git.example/scm/acme\\u2028x",
                     "https://git.example/scm/acme\\r", "https://git.example/scm/acme#x"):
            with self.subTest(base=base), tempfile.TemporaryDirectory() as temp:
                fixture = Fixture(Path(temp).resolve(), url_base=base)
                result = fixture.run()
                self.assertEqual(1, result.returncode, result.stderr)
                self.assertIn("URL", result.stderr)
                self.assertFalse(fixture.output.exists())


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

    def test_github_url_other_than_https_gives_no_supplier_or_purl(self):
        # Only https://github.com/<owner>/<repository> gives the owner as supplier and a purl.
        for base, location in (
                ("git@github.com:zephyrproject-rtos", "NOASSERTION"),
                ("ssh://git@github.com/zephyrproject-rtos",
                 "git+ssh://git@github.com/zephyrproject-rtos/mcuboot@{commit}"),
                ("http://github.com/zephyrproject-rtos",
                 "git+http://github.com/zephyrproject-rtos/mcuboot@{commit}")):
            with self.subTest(base=base), tempfile.TemporaryDirectory() as temp:
                fixture = Fixture(Path(temp).resolve(), url_base=base)
                result = fixture.run()
                self.assertEqual(0, result.returncode, result.stderr)
                source = packages(fixture.output.read_text(encoding="utf-8"))["mcuboot"]
                self.assertEqual("NOASSERTION", source["PackageSupplier"])
                self.assertEqual([], source["ExternalRef"])
                self.assertEqual(location.format(commit=fixture.revision),
                                 source["PackageDownloadLocation"])

    def test_tag_with_digits_other_than_ascii_is_not_a_release_tag(self):
        fixture = Fixture(self.root, tag="v٢.٥.٠")
        result = fixture.run()
        self.assertEqual(0, result.returncode, result.stderr)
        found = packages(fixture.output.read_text(encoding="utf-8"))
        self.assertEqual(fixture.revision, found["mcuboot"]["PackageVersion"])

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
        self.assertIn("mcuboot-image.spdx: mcuboot: no purl or CPE", findings)

    def test_github_owner_and_repository_are_lowercase_and_git_suffix_and_slash_are_accepted(self):
        fixture = Fixture(self.root)
        fixture.manifest.write_text(json.dumps({"manifest": {"projects": [
            {"name": "mcuboot", "url": "https://github.com/ZephyrProject-RTOS/MCUboot.git/",
             "revision": fixture.revision, "path": "bootloader/mcuboot"}]}}) + "\n")
        result = fixture.run()
        self.assertEqual(0, result.returncode, result.stderr)
        source = packages(fixture.output.read_text(encoding="utf-8"))["mcuboot"]
        self.assertEqual("Organization: zephyrproject-rtos", source["PackageSupplier"])
        self.assertEqual([f"PACKAGE-MANAGER purl pkg:github/zephyrproject-rtos/mcuboot@{fixture.revision}"],
                         source["ExternalRef"])


class ReleaseModeTest(unittest.TestCase):
    """--release refuses states of Zephyr, other modules and the workspace; without it they are
    warnings, and the document says that it is a developer SBOM."""

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.fixture = Fixture(Path(self.temp.name).resolve())

    def tearDown(self):
        self.temp.cleanup()

    def test_default_document_says_it_is_a_developer_sbom(self):
        result = self.fixture.run()
        self.assertEqual(0, result.returncode, result.stderr)
        comment = document_comment(self.fixture.output.read_text(encoding="utf-8"))
        self.assertTrue(comment.startswith(f"DocumentComment: <text>{DEVELOPER} States that --release "
                                           "refuses: none. The MCUboot image of one sysbuild build"),
                        comment)
        self.assertIn("developer SBOM", result.stderr)

    def test_release_document_has_no_developer_marker(self):
        result = self.fixture.run("--release")
        self.assertEqual(0, result.returncode, result.stderr)
        comment = document_comment(self.fixture.output.read_text(encoding="utf-8"))
        self.assertTrue(comment.startswith("DocumentComment: <text>The MCUboot image of one sysbuild "
                                           "build"), comment)
        self.assertNotIn("eveloper", self.fixture.output.read_text(encoding="utf-8"))
        self.assertNotIn("developer", result.stderr)

    def test_release_refuses_a_state_of_zephyr_another_module_or_the_workspace(self):
        for record, words in STATE_CASES:
            with self.subTest(words=words):
                self.fixture.output.unlink(missing_ok=True)
                write_record(self.fixture, **record)
                result = self.fixture.run("--release")
                self.assertEqual(1, result.returncode, result.stderr)
                self.assertEqual(1, len(result.stderr.strip().splitlines()), result.stderr)
                self.assertIn(f"zephyr.meta marks {words}", result.stderr)
                self.assertIn("leave out --release", result.stderr)
                self.assertNotIn(str(self.fixture.root), result.stderr)
                self.assertFalse(self.fixture.output.exists())

    def test_developer_build_warns_and_lists_the_states_in_the_document(self):
        for record, words in STATE_CASES:
            with self.subTest(words=words):
                write_record(self.fixture, **record)
                result = self.fixture.run()
                self.assertEqual(0, result.returncode, result.stderr)
                self.assertIn(f"warning: zephyr.meta marks {words}; --release refuses it", result.stderr)
                comment = document_comment(self.fixture.output.read_text(encoding="utf-8"))
                self.assertIn(f"{DEVELOPER} States that --release refuses: {words}. ", comment)
                self.assertNotIn(str(self.fixture.root), self.fixture.output.read_text(encoding="utf-8"))

    def test_every_state_is_listed_in_record_order(self):
        write_record(self.fixture, zephyr="a" * 40 + "-dirty",
                     others=[("hal_nxp", "c" * 40 + "-off"), ("cmsis", "unknown")], extra=True)
        result = self.fixture.run("--release")
        self.assertEqual(1, result.returncode, result.stderr)
        self.assertIn("zephyr.meta marks zephyr -dirty, hal_nxp -off, cmsis revision unknown, extra "
                      "modules:", result.stderr)

    def test_mcuboot_states_are_refused_in_both_modes(self):
        for extra in ((), ("--release",)):
            for suffix in ("-dirty", "-off", "-extra"):
                with self.subTest(extra=extra, suffix=suffix):
                    self.fixture.write_meta(self.fixture.revision + suffix, tags=["v2.5.0"])
                    result = self.fixture.run(*extra)
                    self.assertEqual(1, result.returncode, result.stderr)
                    self.assertIn("marks mcuboot", result.stderr)

    def test_clean_record_gives_the_same_release_document_as_before_the_release_flag(self):
        # The release document is the document of the script before --release existed: only the
        # developer document carries the marker.
        result = self.fixture.run("--release")
        self.assertEqual(0, result.returncode, result.stderr)
        released = self.fixture.output.read_text(encoding="utf-8")
        self.assertIn("DocumentComment: <text>The MCUboot image of one sysbuild build and the MCUboot "
                      "source that its build record zephyr.meta names. The files compiled into the "
                      "image are in the documents that west spdx writes for the mcuboot build "
                      "folder.</text>\n", released)


class BlockYamlBuildRecordTest(unittest.TestCase):
    """A real zephyr.meta is block YAML from yaml.dump, which only PyYAML reads."""

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()
        self.fixture = Fixture(self.root)

    def tearDown(self):
        self.temp.cleanup()

    @unittest.skipUnless(HAVE_YAML, "PyYAML is not installed (west installs it)")
    def test_block_yaml_build_record_is_read(self):
        import yaml
        record = self.fixture.meta_record(self.fixture.revision, tags=["v2.5.0"])
        self.fixture.meta.write_text(yaml.dump(record))
        result = self.fixture.run()
        self.assertEqual(0, result.returncode, result.stderr)
        source = packages(self.fixture.output.read_text(encoding="utf-8"))["mcuboot"]
        self.assertEqual("2.5.0", source["PackageVersion"])

    @unittest.skipUnless(HAVE_YAML, "PyYAML is not installed (west installs it)")
    def test_build_record_that_is_not_yaml_fails_closed_in_one_line(self):
        self.fixture.meta.write_text("modules: [\n  - broken: {\n")
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("zephyr.meta", result.stderr)
        self.assertEqual(1, len(result.stderr.strip().splitlines()), result.stderr)
        self.assertFalse(self.fixture.output.exists())

    @unittest.skipUnless(HAVE_YAML, "PyYAML is not installed (west installs it)")
    def test_manifest_that_is_not_yaml_fails_closed_in_one_line(self):
        self.fixture.manifest.write_text("manifest: [\n  - broken: {\n")
        result = self.fixture.run()
        self.assertEqual(1, result.returncode)
        self.assertIn("west.yml", result.stderr)
        self.assertNotIn(str(self.root), result.stderr)
        self.assertEqual(1, len(result.stderr.strip().splitlines()), result.stderr)
        self.assertFalse(self.fixture.output.exists())

    @unittest.skipIf(HAVE_YAML, "PyYAML is installed")
    def test_block_yaml_without_pyyaml_is_a_usage_error(self):
        self.fixture.meta.write_text("modules:\n- name: mcuboot\n")
        result = self.fixture.run()
        self.assertEqual(2, result.returncode)
        self.assertIn("PyYAML", result.stderr)
        self.assertFalse(self.fixture.output.exists())

    @unittest.skipIf(HAVE_YAML, "PyYAML is installed")
    def test_record_that_is_not_json_without_pyyaml_says_so(self):
        record = self.fixture.meta_record(self.fixture.revision, tags=["v2.5.0"])
        self.fixture.meta.write_text("﻿" + json.dumps(record) + "\n", encoding="utf-8")
        result = self.fixture.run()
        self.assertEqual(2, result.returncode)
        self.assertIn("is not JSON", result.stderr)
        self.assertFalse(self.fixture.output.exists())


class GuideTest(unittest.TestCase):
    GUIDE = REPO / "docs/product-composition.md"

    def test_release_commands_of_the_guide_pass_release(self):
        text = self.GUIDE.read_text(encoding="utf-8")
        section = text[text.index("### MCUboot image"):text.index("## Migration notes")]
        for command in ("python3 crux/scripts/write-mcuboot-spdx.py --release ",
                        "python3 crux/scripts/check-mcuboot-spdx.py --release "):
            with self.subTest(command=command):
                self.assertIn(command, section)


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
