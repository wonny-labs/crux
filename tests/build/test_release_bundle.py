# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/check-release-bundle.py and docs/schemas/release-manifest.schema.json.

The cases that check what a bundle may hold are ported from the unit tests of the public consumer
repository wonny-labs/crux-controller (tests/tooling/test_bundle.py at commit f03dc79, Apache-2.0). The
cases for the schema version, the identity algorithm, the extensions object, the absence of a default
target, the hashes-only default and the other additions of this checker are new.

The tests write bundles by hand. The firmware identity in them comes from the real functions of
scripts/record-build-provenance.py, which uses scripts/firmware_identity.py. The bundles that the
framework release assembler writes are checked in tests/framework/tooling/test_bundle.py.
"""
import ast
import hashlib
import importlib.util
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/check-release-bundle.py"
SCHEMA = REPO / "docs/schemas/release-manifest.schema.json"


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


PROVENANCE = load("provenance", REPO / "scripts/record-build-provenance.py")
IDENTITY = load("firmware_identity", REPO / "scripts/firmware_identity.py")
CHECKER = load("check_release_bundle", SCRIPT)

IMAGE = b"\x10\x20\x30\x40" * 16
CONFIG = b"CONFIG_LOG=y\n# a comment\n# CONFIG_SHELL is not set\n\nCONFIG_MAIN_STACK_SIZE=4096\n"
TARGET = "example_board@1//qspi"
TOPDIR = "/workspace"  # the west workspace that build_info.yml of the build would name
LOCK = "manifest:\n  projects:\n    - name: crux-pilot\n      revision: db5adca\n"
PINS = "CONTRACT crux-pilot db5adca28bd3\nOK zephyr dccb09599635\n"
HASH_A = "a" * 64
HASH_B = "b" * 64
REQUIRED = (
    "schema_version", "identity_algorithm", "product_version", "release_tag", "toolchain_version",
    "build_image", "target", "bundle_hashes", "image_sha256", "firmware_identity",
)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def firmware_identity(base, image=IMAGE, config=CONFIG, target=TARGET):
    build = Path(base) / "build"
    build.mkdir(exist_ok=True)
    (build / "zephyr.bin").write_bytes(image)
    (build / ".config").write_bytes(config)
    identity = PROVENANCE.firmware_identity(build, target, TOPDIR)
    return identity, PROVENANCE.firmware_digest(identity)


def write_manifest(bundle, manifest):
    (Path(bundle) / "release-manifest.json").write_text(json.dumps(manifest, indent=2))


def read_manifest(bundle):
    return json.loads((Path(bundle) / "release-manifest.json").read_text())


def make_bundle(base, **overrides):
    """A complete bundle of two text items. An override of None removes that manifest field."""
    base = Path(base)
    bundle = base / "bundle"
    bundle.mkdir()
    (bundle / "west.lock.yml").write_text(LOCK)
    (bundle / "pins-report.txt").write_text(PINS)
    identity, digest = firmware_identity(base)
    manifest = {
        "schema_version": 1,
        "identity_algorithm": IDENTITY.ALGORITHM,
        "product_version": "1.2.3",
        "release_tag": "product-x-1.2.3",
        "toolchain_version": "1.0.1",
        "build_image": "ubuntu-24.04",
        "target": TARGET,
        "bundle_hashes": {
            "pins-report.txt": sha256(PINS.encode()),
            "west.lock.yml": sha256(LOCK.encode()),
        },
        "image_sha256": identity["image_sha256"],
        "firmware_identity": digest,
    }
    manifest.update(overrides)
    write_manifest(bundle, {key: value for key, value in manifest.items() if value is not None})
    return bundle


def put_item(bundle, name, data):
    """Write an item and list its hash, so only the content under test can be at fault."""
    path = Path(bundle) / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    manifest = read_manifest(bundle)
    manifest["bundle_hashes"][name] = sha256(data)
    write_manifest(bundle, manifest)


def run_cli(*arguments):
    return subprocess.run([sys.executable, str(SCRIPT), *arguments], capture_output=True, text=True)


class BundleTestCase(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.base = Path(self.temporary.name)

    def bundle(self, **overrides):
        return make_bundle(self.base, **overrides)

    def assertRefused(self, problems, *words):
        for word in words:
            self.assertTrue(any(word in problem for problem in problems), problems)


class SchemaFile(BundleTestCase):
    def test_schema_is_marked_provisional_and_versioned(self):
        schema = json.loads(SCHEMA.read_text())
        self.assertIn("PROVISIONAL", schema["description"])
        self.assertEqual(1, schema["properties"]["schema_version"]["const"])
        self.assertFalse(schema["additionalProperties"])

    def test_schema_requires_exactly_the_generic_fields(self):
        schema = json.loads(SCHEMA.read_text())
        self.assertEqual(set(REQUIRED), set(schema["required"]))

    def test_product_fields_are_not_platform_fields(self):
        properties = json.loads(SCHEMA.read_text())["properties"]
        self.assertNotIn("security_counter", properties)
        self.assertNotIn("runner_image", properties)
        self.assertNotIn("support_period", properties)
        self.assertNotIn("sdk_version", properties)

    def test_schema_names_no_default_target(self):
        text = SCHEMA.read_text() + SCRIPT.read_text()
        self.assertNotIn('"default"', text)
        self.assertNotIn("mimxrt1060", text)

    def test_the_zephyr_identity_algorithm_is_named_as_such_and_equals_the_build_record(self):
        properties = json.loads(SCHEMA.read_text())["properties"]
        description = properties["identity_algorithm"]["description"]
        self.assertIn("Zephyr", description)
        self.assertIn("Kconfig", description)
        self.assertEqual("crux-firmware-identity-v2", IDENTITY.ALGORITHM)
        self.assertIn(IDENTITY.ALGORITHM, description)
        self.assertNotIn("enum", properties["identity_algorithm"])

    def test_descriptions_say_what_is_zephyr_and_what_is_generic(self):
        properties = json.loads(SCHEMA.read_text())["properties"]
        self.assertIn("SDK or toolchain release", properties["toolchain_version"]["description"])
        self.assertIn("such as a Zephyr board target", properties["target"]["description"])
        self.assertIn("There is no default", properties["target"]["description"])
        self.assertIn("build host", properties["build_image"]["description"])

    def test_the_checker_names_no_zephyr_or_west_file_in_its_code(self):
        source = SCRIPT.read_text()
        code = source.replace(ast.get_docstring(ast.parse(source), clean=False), "").lower()
        for word in ("west", "zephyr", "kconfig", ".config"):
            self.assertNotIn(word, code)

    def test_every_keyword_of_the_schema_is_one_that_the_checker_applies(self):
        def keywords(node):
            if isinstance(node, dict):
                for key, value in node.items():
                    yield key
                    if key in ("properties",):
                        for child in value.values():
                            yield from keywords(child)
                    elif key in ("items", "additionalProperties", "propertyNames"):
                        yield from keywords(value)
        unknown = set(keywords(json.loads(SCHEMA.read_text()))) - CHECKER.SUPPORTED_KEYWORDS
        self.assertEqual(set(), unknown)


class ManifestFields(BundleTestCase):
    def test_complete_manifest_is_accepted(self):
        self.assertEqual([], CHECKER.check(self.bundle()))

    def test_identity_of_the_build_record_is_accepted(self):
        identity, digest = firmware_identity(self.base, image=IMAGE + b"\x01")
        bundle = self.bundle(image_sha256=identity["image_sha256"], firmware_identity=digest)
        self.assertEqual([], CHECKER.check(bundle))

    def test_each_required_field_is_required(self):
        for name in REQUIRED:
            with self.subTest(name=name), tempfile.TemporaryDirectory() as base:
                problems = CHECKER.check(make_bundle(base, **{name: None}))
                self.assertRefused(problems, name)

    def test_target_has_no_default(self):
        self.assertRefused(CHECKER.check(self.bundle(target=None)), "target")

    def test_unknown_field_is_refused(self):
        self.assertRefused(CHECKER.check(self.bundle(colour="red")), "colour")

    def test_product_fields_are_refused_at_the_top_level(self):
        for name, value in (("security_counter", 0), ("runner_image", "ubuntu-24.04"), ("support_period", "5 years"), ("sdk_version", "1.0.1")):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as base:
                self.assertRefused(CHECKER.check(make_bundle(base, **{name: value})), name)

    def test_schema_version_must_be_the_one_this_checker_knows(self):
        for value in (0, 2, "1", True):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                self.assertRefused(CHECKER.check(make_bundle(base, schema_version=value)), "schema_version")

    def test_identity_algorithm_must_be_a_known_one(self):
        for value in ("sha256", "", "Crux-Firmware-v1", "no-version", "x-v", "-v1", "has space-v1", "a/b-v1"):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                self.assertRefused(CHECKER.check(make_bundle(base, identity_algorithm=value)), "identity_algorithm")

    def test_a_product_may_name_its_own_identity_algorithm(self):
        for value in ("crux-firmware-identity-v1", "acme-image-v2", "linux-rootfs-digest-v10", "x1.y-v3"):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                self.assertEqual([], CHECKER.check(make_bundle(base, identity_algorithm=value)))

    def test_the_toolchain_version_and_the_target_are_not_tied_to_zephyr(self):
        for name, value in (
            ("toolchain_version", "1.0.1"), ("toolchain_version", "gcc-13.2"), ("toolchain_version", "17"),
            ("target", "linux-aarch64"), ("target", "my_board"), ("target", "board@2//qspi"),
        ):
            with self.subTest(name=name, value=value), tempfile.TemporaryDirectory() as base:
                self.assertEqual([], CHECKER.check(make_bundle(base, **{name: value})))

    def test_a_bundle_needs_no_west_file(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            (bundle / "west.lock.yml").unlink()
            (bundle / "pins-report.txt").unlink()
            put_item(bundle, "build-notes.txt", b"built by a script, no west\n")
            manifest = read_manifest(bundle)
            manifest["bundle_hashes"] = {"build-notes.txt": sha256(b"built by a script, no west\n")}
            write_manifest(bundle, manifest)
            self.assertEqual([], CHECKER.check(bundle))

    def test_malformed_values_are_refused(self):
        cases = (
            ("firmware_identity", "not-a-hash"),
            ("image_sha256", "A" * 64),
            ("product_version", "1.2"),
            ("product_version", "v1.2.3"),
            ("release_tag", "has space"),
            ("release_tag", "../escape"),
            ("toolchain_version", "has space"),
            ("toolchain_version", "../escape"),
            ("build_image", "/abs/path"),
            ("target", "bad target"),
            ("bundle_hashes", {"x": "short"}),
            ("bundle_hashes", []),
        )
        for name, value in cases:
            with self.subTest(name=name, value=value), tempfile.TemporaryDirectory() as base:
                self.assertRefused(CHECKER.check(make_bundle(base, **{name: value})), name)

    def test_product_version_may_carry_build_metadata_or_a_prerelease(self):
        for value in ("1.2.3+4", "1.2.3-rc.1", "1.2.3-rc.1+build.7"):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                self.assertEqual([], CHECKER.check(make_bundle(base, product_version=value)))

    def test_release_tag_is_not_tied_to_one_form(self):
        for value in ("v1.2.3", "product-x-1.2.3", "release_1.2.3"):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                self.assertEqual([], CHECKER.check(make_bundle(base, release_tag=value)))

    def test_extensions_hold_product_fields(self):
        extensions = {"security_counter": 7, "build_number": 12, "nested": {"free": ["form"]}}
        self.assertEqual([], CHECKER.check(self.bundle(extensions=extensions)))

    def test_extensions_must_be_an_object(self):
        for value in ([], "x", 3):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                self.assertRefused(CHECKER.check(make_bundle(base, extensions=value)), "extensions")

    def test_extensions_are_still_scanned_for_paths_and_private_strings(self):
        bundle = self.bundle(extensions={"note": "built in /home/runner/work/app"})
        self.assertRefused(CHECKER.check(bundle), "release-manifest.json", "absolute path")
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base, extensions={"note": "for the secret-customer"})
            problems = CHECKER.check(bundle, private_strings=["Secret-Customer"])
            self.assertRefused(problems, "release-manifest.json", "private string")


class SpdxHashes(BundleTestCase):
    """The SHA-256 of each SPDX document of the build; the documents stay outside the bundle."""

    DOCUMENTS = {"app.spdx": b"SPDXVersion: SPDX-2.3\nDocumentName: app\n",
                 "zephyr.spdx": b"SPDXVersion: SPDX-2.3\nDocumentName: zephyr\n"}

    def spdx_dir(self):
        folder = self.base / "spdx"
        folder.mkdir(exist_ok=True)
        for name, data in self.DOCUMENTS.items():
            (folder / name).write_bytes(data)
        (folder / "notes.txt").write_text("not an SPDX document\n")
        return folder

    def listed(self):
        return {name: sha256(data) for name, data in self.DOCUMENTS.items()}

    def test_spdx_hashes_are_optional_and_accepted_when_well_formed(self):
        self.assertNotIn("spdx_hashes", json.loads(SCHEMA.read_text())["required"])
        self.assertEqual([], CHECKER.check(self.bundle(spdx_hashes=self.listed())))

    def test_malformed_spdx_hashes_are_refused(self):
        for value in ({}, {"app.txt": HASH_A}, {"app.spdx": "short"}, {"../app.spdx": HASH_A}, []):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                self.assertRefused(CHECKER.check(make_bundle(base, spdx_hashes=value)), "spdx_hashes")

    def test_the_documents_are_compared_when_their_folder_is_given(self):
        folder = self.spdx_dir()
        bundle = self.bundle(spdx_hashes=self.listed())
        self.assertEqual([], CHECKER.check(bundle, spdx_dir=folder))
        (folder / "app.spdx").write_text("changed\n")
        self.assertRefused(CHECKER.check(bundle, spdx_dir=folder), "app.spdx", "spdx_hashes")

    def test_a_document_missing_on_either_side_is_refused(self):
        folder = self.spdx_dir()
        bundle = self.bundle(spdx_hashes=self.listed())
        (folder / "zephyr.spdx").unlink()
        (folder / "build.spdx").write_text("SPDXVersion: SPDX-2.3\n")
        self.assertRefused(CHECKER.check(bundle, spdx_dir=folder), "zephyr.spdx", "build.spdx")

    def test_a_folder_given_without_spdx_hashes_is_refused(self):
        self.assertRefused(CHECKER.check(self.bundle(), spdx_dir=self.spdx_dir()), "spdx_hashes")

    def test_the_command_line_warns_when_listed_documents_are_not_compared(self):
        bundle = self.bundle(spdx_hashes=self.listed())
        result = run_cli(str(bundle))
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("SPDX files were not checked", result.stderr)
        compared = run_cli(str(bundle), "--spdx-dir", str(self.spdx_dir()))
        self.assertEqual(0, compared.returncode, compared.stderr)
        self.assertNotIn("SPDX files were not checked", compared.stderr)
        self.assertNotIn("SPDX", run_cli(str(self.bundle_without_spdx())).stderr)

    def bundle_without_spdx(self):
        return make_bundle(tempfile.mkdtemp(dir=self.base))


class ExpectedIdentityAlgorithm(BundleTestCase):
    """A release names the identity definition it expects; the schema alone accepts any -vN name."""

    def test_the_expected_algorithm_passes_and_any_other_is_refused(self):
        expected = IDENTITY.ALGORITHM
        self.assertEqual([], CHECKER.check(self.bundle(), identity_algorithm=expected))
        for value in ("crux-firmware-identity-v1", "acme-image-v2"):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                problems = CHECKER.check(make_bundle(base, identity_algorithm=value), identity_algorithm=expected)
                self.assertRefused(problems, "identity_algorithm", expected)

    def test_a_manifest_without_the_algorithm_is_refused_whatever_the_schema(self):
        schema = self.base / "loose.schema.json"
        schema.write_text(json.dumps({"type": "object"}))
        problems = CHECKER.check(self.bundle(identity_algorithm=None), schema_path=schema,
                                 identity_algorithm=IDENTITY.ALGORITHM)
        self.assertRefused(problems, "identity_algorithm", IDENTITY.ALGORITHM)

    def test_the_command_line_takes_the_expected_algorithm(self):
        bundle = self.bundle(identity_algorithm="crux-firmware-identity-v1")
        self.assertEqual(0, run_cli(str(bundle)).returncode)
        result = run_cli(str(bundle), "--identity-algorithm", IDENTITY.ALGORITHM)
        self.assertEqual(1, result.returncode)
        self.assertIn("identity_algorithm", result.stderr)


class SecurityCounterExtension(BundleTestCase):
    def test_a_security_counter_in_extensions_must_be_a_non_negative_integer(self):
        self.assertEqual([], CHECKER.check(self.bundle(extensions={"security_counter": 0})))
        for value in (-1, "0", True, 1.5):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                problems = CHECKER.check(make_bundle(base, extensions={"security_counter": value}))
                self.assertRefused(problems, "security_counter")


class VendorDeliveriesAndReplacedModules(BundleTestCase):
    DELIVERY = {"project": "vendor-runtime", "delivery_tag": "delivery-2026-10", "hash_list_sha256": HASH_A}

    def test_optional_fields_are_accepted_when_well_formed(self):
        bundle = self.bundle(
            vendor_deliveries=[self.DELIVERY],
            replaced_modules=[{"original": "hal_nxp", "replacement": "hal_nxp_fork"}],
        )
        self.assertEqual([], CHECKER.check(bundle))

    def test_empty_lists_are_accepted(self):
        self.assertEqual([], CHECKER.check(self.bundle(vendor_deliveries=[], replaced_modules=[])))

    def test_a_delivery_needs_each_of_its_fields(self):
        for name in self.DELIVERY:
            with self.subTest(name=name), tempfile.TemporaryDirectory() as base:
                delivery = {key: value for key, value in self.DELIVERY.items() if key != name}
                self.assertRefused(CHECKER.check(make_bundle(base, vendor_deliveries=[delivery])), name)

    def test_a_delivery_refuses_a_malformed_hash_list_hash_and_an_extra_field(self):
        for change in ({"hash_list_sha256": "xyz"}, {"licence": "x"}):
            with self.subTest(change=change), tempfile.TemporaryDirectory() as base:
                delivery = {**self.DELIVERY, **change}
                problems = CHECKER.check(make_bundle(base, vendor_deliveries=[delivery]))
                self.assertRefused(problems, "vendor_deliveries[0]")

    def test_a_delivery_tag_in_the_guides_vendor_and_work_forms_is_accepted(self):
        # The Product Composition Guide tags a delivery upstream/<delivery> and a released
        # working-branch commit work/<delivery>-<org><n>.
        for tag in ("upstream/1.1.0", "work/1.0.1-acme1"):
            with self.subTest(tag=tag), tempfile.TemporaryDirectory() as base:
                bundle = make_bundle(base, vendor_deliveries=[{**self.DELIVERY, "delivery_tag": tag}])
                self.assertEqual([], CHECKER.check(bundle))

    def test_a_delivery_tag_refuses_empty_absolute_and_dot_segments(self):
        for tag in ("/upstream/1.1.0", "upstream//1.1.0", "upstream/", "upstream/../x", "upstream/.x", ""):
            with self.subTest(tag=tag), tempfile.TemporaryDirectory() as base:
                delivery = {**self.DELIVERY, "delivery_tag": tag}
                problems = CHECKER.check(make_bundle(base, vendor_deliveries=[delivery]))
                self.assertRefused(problems, "vendor_deliveries[0]")

    def test_vendor_deliveries_must_be_a_list_of_objects(self):
        for value in ({}, "x", ["x"]):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                self.assertRefused(CHECKER.check(make_bundle(base, vendor_deliveries=value)), "vendor_deliveries")

    def test_a_replaced_module_needs_both_names(self):
        for entry in ({"original": "a"}, {"replacement": "b"}, {"original": "a", "replacement": "b", "x": 1}):
            with self.subTest(entry=entry), tempfile.TemporaryDirectory() as base:
                self.assertRefused(CHECKER.check(make_bundle(base, replaced_modules=[entry])), "replaced_modules[0]")


class HashesOnly(BundleTestCase):
    """The default mode refuses every form of the image, an ELF and a map."""

    def test_every_forbidden_suffix_is_refused_in_any_case(self):
        for suffix in sorted(CHECKER.FORBIDDEN_SUFFIXES):
            for name in (f"firmware{suffix}", f"sub/dir/FIRMWARE{suffix.upper()}"):
                with self.subTest(name=name), tempfile.TemporaryDirectory() as base:
                    bundle = make_bundle(base)
                    put_item(bundle, name, b"plain text\n")
                    self.assertRefused(CHECKER.check(bundle), name)

    def test_the_forbidden_suffixes_are_exactly_the_documented_ones(self):
        self.assertEqual(
            {".elf", ".map", ".bin", ".hex", ".srec", ".s19", ".uf2", ".img"}, set(CHECKER.FORBIDDEN_SUFFIXES)
        )

    def test_an_unlisted_forbidden_file_is_refused_too(self):
        bundle = self.bundle()
        (bundle / "zephyr.elf").write_bytes(b"\x7fELF")
        self.assertRefused(CHECKER.check(bundle), "zephyr.elf")

    def test_elf_magic_is_refused_under_a_text_name(self):
        bundle = self.bundle()
        put_item(bundle, "notes.txt", b"\x7fELF\x02\x01\x01 not text")
        self.assertRefused(CHECKER.check(bundle), "notes.txt")

    def test_the_bytes_of_the_image_are_refused_under_another_name(self):
        bundle = self.bundle()
        put_item(bundle, "firmware.dat", IMAGE)
        self.assertRefused(CHECKER.check(bundle), "firmware.dat", "image_sha256")

    def test_archives_are_refused(self):
        for name, data in (
            ("a.dat", b"PK\x03\x04" + b"A" * 20),
            ("b.dat", b"\x1f\x8b\x08" + b"A" * 20),
            ("c.dat", b"BZh9" + b"A" * 20),
            ("d.dat", b"\xfd7zXZ\x00" + b"A" * 20),
            ("e.dat", b"7z\xbc\xaf\x27\x1c" + b"A" * 20),
            ("f.dat", b"\x28\xb5\x2f\xfd" + b"A" * 20),
        ):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as base:
                bundle = make_bundle(base)
                put_item(bundle, name, data)
                # The magic is checked before the UTF-8 rule, so the message names the archive.
                self.assertRefused(CHECKER.check(bundle), name, "archive")

    def test_binary_content_under_a_text_name_is_refused(self):
        bundle = self.bundle()
        put_item(bundle, "payload", bytes(range(128, 256)) * 4)
        self.assertRefused(CHECKER.check(bundle), "payload", "UTF-8")

    def test_a_nul_byte_is_refused_although_it_is_valid_utf8(self):
        bundle = self.bundle()
        put_item(bundle, "plain.txt", b"looks like text\x00but has a NUL byte\n")
        self.assertRefused(CHECKER.check(bundle), "plain.txt", "NUL")

    def test_hex_and_srecord_text_are_refused(self):
        for name, text in (
            ("image.txt", ":10010000214601360121470136007EFE09D2190140\n:00000001FF\n"),
            ("image2.txt", "S1137AF00A0A0D0000000000000000000000000061\nS9030000FC\n"),
        ):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as base:
                bundle = make_bundle(base)
                put_item(bundle, name, text.encode())
                self.assertRefused(CHECKER.check(bundle), name)

    def test_a_symbolic_link_is_refused_even_to_text(self):
        bundle = self.bundle()
        target = self.base / "outside.txt"
        target.write_text("text\n")
        (bundle / "link.txt").symlink_to(target)
        self.assertRefused(CHECKER.check(bundle), "link.txt", "symbolic link")

    def test_a_symbolic_link_to_a_folder_is_refused(self):
        bundle = self.bundle()
        outside = self.base / "outside"
        outside.mkdir()
        (outside / "inner.txt").write_text("text\n")
        (bundle / "folder").symlink_to(outside, target_is_directory=True)
        problems = CHECKER.check(bundle)
        self.assertRefused(problems, "folder", "symbolic link")
        self.assertFalse(any("inner.txt" in problem for problem in problems), problems)

    @unittest.skipUnless(hasattr(os, "mkfifo"), "needs mkfifo")
    def test_an_item_that_is_not_a_regular_file_is_refused(self):
        bundle = self.bundle()
        os.mkfifo(bundle / "pipe")
        self.assertRefused(CHECKER.check(bundle), "pipe", "not a regular file")

    def test_there_is_no_mode_that_allows_images(self):
        result = run_cli(str(self.bundle()), "--mode", "included")
        self.assertNotEqual(0, result.returncode)
        self.assertIn("unrecognized arguments", result.stderr)


class PathsAndPrivateStrings(BundleTestCase):
    def test_absolute_paths_are_refused(self):
        for text in (
            "path: /Users/someone/work/app\n",
            "path: /home/runner/work/product-x\n",
            "path: C:\\Users\\someone\\app\n",
            "path: C:/Users/someone/app\n",
            "path: \\\\server\\share\\app\n",
            "uri: file:///home/runner/work/app\n",
            "flags: -I/home/runner/work/app/include\n",
            "flags: -L/usr/lib\n",
            "env: PATH=/usr/bin:/home/runner/tools\n",
            "path: /Volumes/disk/app\n",
            "path: /github/workspace/app\n",
            "path: /srv/build/app\n",
            "path: /nix/store/abc\n",
            "path: /build/app\n",
            "flags: -O2 -I/home/runner/work/app/include\n",
            "-I/home/runner/work/app/include\n",
            "flags: -DX=1 -Wl,-L/usr/lib\n",
        ):
            with self.subTest(text=text), tempfile.TemporaryDirectory() as base:
                bundle = make_bundle(base)
                put_item(bundle, "pins-report.txt", (PINS + text).encode())
                self.assertRefused(CHECKER.check(bundle), "pins-report.txt")

    def test_urls_and_relative_paths_are_accepted(self):
        bundle = self.bundle()
        text = (
            PINS
            + "remote: https://github.com/zephyrproject-rtos/zephyr\n"
            + "remote: https://example.org/home/tmp/usr\n"
            + "remote: git://example.org/var/lib/x.git\n"
            + "remote: ssh://git@example.org/opt/x.git\n"
            + "path: modules/hal/nxp\n"
            + "path: product-x/build/app\n"
            + "path: a/home/b\n"
        )
        put_item(bundle, "pins-report.txt", text.encode())
        self.assertEqual([], CHECKER.check(bundle))

    def test_private_string_is_refused_without_regard_to_case(self):
        bundle = self.bundle()
        put_item(bundle, "pins-report.txt", (PINS + "note: the throwaway-private-name project\n").encode())
        self.assertEqual([], CHECKER.check(bundle))
        self.assertRefused(CHECKER.check(bundle, private_strings=["Throwaway-Private-Name"]), "pins-report.txt")

    def test_private_string_file_skips_comments_after_stripping(self):
        names = self.base / "private.txt"
        names.write_text("  # indented comment\n\nreal-name\n")
        self.assertEqual(["real-name"], CHECKER.read_private_strings(names))


class BundleContent(BundleTestCase):
    def test_item_changed_after_hashing_is_refused(self):
        bundle = self.bundle()
        (bundle / "west.lock.yml").write_text(LOCK + "# edited\n")
        self.assertRefused(CHECKER.check(bundle), "west.lock.yml", "hash differs")

    def test_item_missing_from_the_hash_list_is_refused(self):
        bundle = self.bundle()
        (bundle / "extra.txt").write_text("extra\n")
        self.assertRefused(CHECKER.check(bundle), "extra.txt", "not listed")

    def test_listed_item_missing_from_the_bundle_is_refused(self):
        bundle = self.bundle()
        (bundle / "west.lock.yml").unlink()
        self.assertRefused(CHECKER.check(bundle), "west.lock.yml", "not in the bundle")

    def test_items_in_subfolders_are_checked(self):
        bundle = self.bundle()
        put_item(bundle, "licences/zephyr/LICENSE.txt", b"Apache License\n")
        self.assertEqual([], CHECKER.check(bundle))
        (bundle / "licences/zephyr/LICENSE.txt").write_text("changed\n")
        self.assertRefused(CHECKER.check(bundle), "licences/zephyr/LICENSE.txt")

    def test_missing_manifest_is_refused(self):
        bundle = self.bundle()
        (bundle / "release-manifest.json").unlink()
        self.assertRefused(CHECKER.check(bundle), "release-manifest.json", "missing")

    def test_invalid_manifest_is_refused(self):
        for text in ("{", "[]", '"x"', "\xff\xfe"):
            with self.subTest(text=text), tempfile.TemporaryDirectory() as base:
                bundle = make_bundle(base)
                (bundle / "release-manifest.json").write_bytes(text.encode("latin-1"))
                self.assertRefused(CHECKER.check(bundle), "release-manifest.json")

    def test_a_bundle_folder_that_does_not_exist_is_refused(self):
        self.assertRefused(CHECKER.check(self.base / "absent"), "not a folder")


class SchemaOption(BundleTestCase):
    def schema_file(self, schema):
        path = self.base / "other.schema.json"
        path.write_text(json.dumps(schema))
        return path

    def test_another_schema_can_be_given(self):
        schema = {"type": "object", "required": ["colour"], "properties": {"colour": {"type": "string"}}}
        bundle = self.bundle()
        problems = CHECKER.check(bundle, schema_path=self.schema_file(schema))
        self.assertRefused(problems, "colour")
        result = run_cli(str(bundle), "--schema", str(self.schema_file(schema)))
        self.assertEqual(1, result.returncode)
        self.assertIn("colour", result.stderr)

    def test_the_object_count_and_name_keywords_are_applied(self):
        schema = {"type": "object", "properties": {"bundle_hashes": {
            "type": "object", "minProperties": 3, "propertyNames": {"type": "string", "pattern": "^west"}}}}
        problems = CHECKER.check(self.bundle(), schema_path=self.schema_file(schema))
        self.assertRefused(problems, "at least 3", "pins-report.txt")

    def test_a_name_schema_without_a_string_type_is_refused(self):
        schema = {"type": "object", "propertyNames": {"pattern": "^x"}}
        self.assertRefused(CHECKER.check(self.bundle(), schema_path=self.schema_file(schema)), "type")

    def test_a_schema_keyword_that_is_not_applied_is_refused(self):
        schema = {"type": "object", "oneOf": [{"required": ["x"]}]}
        problems = CHECKER.check(self.bundle(), schema_path=self.schema_file(schema))
        self.assertRefused(problems, "oneOf", "not supported")

    def test_a_keyword_on_a_node_without_a_type_is_refused(self):
        schema = {"type": "object", "properties": {"colour": {"enum": ["red"]}}}
        problems = CHECKER.check(self.bundle(), schema_path=self.schema_file(schema))
        self.assertRefused(problems, "colour", "type")

    def test_a_keyword_that_does_not_belong_to_the_type_is_refused(self):
        for node in (
            {"type": "string", "minimum": 3},
            {"type": "integer", "pattern": "^x$"},
            {"type": "array", "required": ["x"]},
            {"type": "object", "items": {"type": "string"}},
        ):
            with self.subTest(node=node):
                schema = {"type": "object", "properties": {"colour": node}}
                problems = CHECKER.check(self.bundle_again(), schema_path=self.schema_file(schema))
                self.assertRefused(problems, "colour", "does not apply")

    def test_a_malformed_schema_gives_messages_not_tracebacks(self):
        for schema in (
            {"type": ["string", "null"]},
            {"type": "object", "properties": []},
            {"type": "object", "properties": {"a": "string"}},
            {"type": "object", "items": 3},
            [],
        ):
            with self.subTest(schema=schema):
                problems = CHECKER.check(self.bundle_again(), schema_path=self.schema_file(schema))
                self.assertTrue(problems)

    def bundle_again(self):
        """A fresh bundle for each subtest of a test, in its own folder."""
        folder = tempfile.mkdtemp(dir=self.base)
        return make_bundle(folder)

    def test_an_unreadable_schema_is_refused(self):
        path = self.base / "bad.json"
        path.write_text("{")
        bundle = self.bundle()
        self.assertRefused(CHECKER.check(bundle, schema_path=path), "schema")
        self.assertRefused(CHECKER.check(bundle, schema_path=self.base / "none.json"), "schema")

    def test_the_default_schema_is_the_one_in_the_repository(self):
        self.assertEqual(SCHEMA.resolve(), Path(CHECKER.DEFAULT_SCHEMA).resolve())


class CommandLine(BundleTestCase):
    def test_a_good_bundle_passes_with_a_warning_about_the_private_string_list(self):
        result = run_cli(str(self.bundle()))
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("no private-string list", result.stderr)
        self.assertIn("bundle check passed", result.stdout)

    def test_a_given_list_silences_the_warning_and_is_applied(self):
        bundle = self.bundle()
        put_item(bundle, "pins-report.txt", (PINS + "note: the throwaway-private-name project\n").encode())
        names = self.base / "private.txt"
        names.write_text("# a comment\n\nother-name\n")
        clean = run_cli(str(bundle), "--private-strings", str(names))
        self.assertEqual(0, clean.returncode, clean.stderr)
        self.assertNotIn("no private-string list", clean.stderr)
        names.write_text("# a comment\n\nthrowaway-private-name\n")
        found = run_cli(str(bundle), "--private-strings", str(names))
        self.assertEqual(1, found.returncode)
        self.assertIn("pins-report.txt", found.stderr)

    def test_a_bad_bundle_exits_with_one_and_names_the_item(self):
        bundle = self.bundle()
        (bundle / "zephyr.elf").write_bytes(b"\x7fELF")
        result = run_cli(str(bundle))
        self.assertEqual(1, result.returncode)
        self.assertIn("zephyr.elf", result.stderr)
        self.assertNotIn("bundle check passed", result.stdout)

    def test_an_unreadable_private_string_list_is_an_error_not_a_pass(self):
        result = run_cli(str(self.bundle()), "--private-strings", str(self.base / "absent.txt"))
        self.assertEqual(2, result.returncode)

    def test_the_check_leaves_the_bundle_unchanged(self):
        bundle = self.bundle()
        before = {p.relative_to(bundle).as_posix(): p.read_bytes() for p in bundle.rglob("*") if p.is_file()}
        run_cli(str(bundle))
        after = {p.relative_to(bundle).as_posix(): p.read_bytes() for p in bundle.rglob("*") if p.is_file()}
        self.assertEqual(before, after)

    def test_the_script_names_its_source_and_licence(self):
        head = SCRIPT.read_text()[:1500]
        self.assertIn("SPDX-License-Identifier: Apache-2.0", head)
        self.assertIn("wonny-labs/crux-controller", head)
        self.assertIn("f03dc79", head)
        self.assertIn("release/check_bundle.py", head)
        self.assertTrue(re.search(r"\bAdapted\b|\bPorted\b", head))


if __name__ == "__main__":
    unittest.main()
