# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/framework/release/assemble_bundle.py and scripts/framework/release/rebuild_compare.py, and of
scripts/check-release-bundle.py on the bundles that the assembler writes."""

import hashlib
import importlib.util
import json
import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts" / "framework" / "release"))
sys.path.insert(0, str(ROOT / "scripts"))

import assemble_bundle  # noqa: E402
import firmware_identity  # noqa: E402
import rebuild_compare  # noqa: E402

CHECKER_SCRIPT = ROOT / "scripts" / "check-release-bundle.py"
_SPEC = importlib.util.spec_from_file_location("check_release_bundle", CHECKER_SCRIPT)
check_bundle = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(check_bundle)
ALGORITHM = "crux-firmware-identity-v2"

IMAGE = b"\x10\x20\x30\x40" * 16
CONFIG = b"CONFIG_LOG=y\n# a comment\n# CONFIG_SHELL is not set\n\nCONFIG_MAIN_STACK_SIZE=4096\n"
TARGET = "mimxrt1060_evk@B//qspi"
METADATA = {
    "product_version": "0.1.0+1",
    "security_counter": 0,
    "release_tag": "v0.1.0",
    "sdk_version": "1.0.1",
    "runner_image": "ubuntu-24.04",
    "target": TARGET,
}
LOCK = "manifest:\n  projects:\n    - name: crux\n      revision: db5adca\n"
PINS = "CONTRACT crux db5adca28bd3\nOK zephyr dccb09599635\n"
SPDX = {
    "app.spdx": "SPDXVersion: SPDX-2.3\nDocumentName: app\n",
    "zephyr.spdx": "SPDXVersion: SPDX-2.3\nDocumentName: zephyr\n",
}


# The two workspaces of the rebuild comparison in CI and the lines that differed between them
# (run 46205735360).
CI_TOPDIRS = ("/home/runner/work/_temp/first", "/home/runner/work/_temp/second/another/depth")
CI_PATH_LINES = (
    'CONFIG_TF_PSA_CRYPTO_DISPATCH_DIR="{topdir}/modules/crypto/tf-psa-crypto/dispatch"\n'
    'CONFIG_TF_PSA_CRYPTO_MODULE_DIR="{topdir}/modules/crypto/tf-psa-crypto"\n'
)


def make_build_dir(base, image=IMAGE, config=CONFIG, topdir=None):
    """A build directory as west build leaves it; build_info.yml names the workspace (default: base)."""
    build = pathlib.Path(base) / "build"
    (build / "zephyr").mkdir(parents=True)
    (build / "zephyr" / "zephyr.bin").write_bytes(image)
    (build / "zephyr" / ".config").write_bytes(config)
    (build / "build_info.yml").write_text(
        f"west:\n  command: west build\n  topdir: {topdir or base}\n  version: 1.5.0\n"
    )
    return build


def make_inputs(base):
    base = pathlib.Path(base)
    lock = base / "west.lock.yml"
    lock.write_text(LOCK)
    pins = base / "pins.txt"
    pins.write_text(PINS)
    return lock, pins


def make_spdx_dir(base, documents=None):
    """A folder of SPDX documents as west spdx writes them, with a file that is not SPDX."""
    spdx = pathlib.Path(base) / "spdx"
    spdx.mkdir()
    for name, text in (SPDX if documents is None else documents).items():
        (spdx / name).write_text(text)
    (spdx / "notes.txt").write_text("not an SPDX document\n")
    return spdx


def make_bundle(base, **overrides):
    base = pathlib.Path(base)
    build = make_build_dir(base)
    lock, pins = make_inputs(base)
    spdx = make_spdx_dir(base)
    metadata = {**METADATA, **overrides}
    return assemble_bundle.assemble(build, lock, pins, base / "bundle", metadata, spdx_dir=spdx)


def put_item(bundle, name, data):
    """Write an item and list its hash, so only the content under test can be at fault."""
    path = bundle / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    manifest = json.loads((bundle / "release-manifest.json").read_text())
    manifest["bundle_hashes"][name] = hashlib.sha256(data).hexdigest()
    (bundle / "release-manifest.json").write_text(json.dumps(manifest, indent=2))


def read_manifest(bundle):
    return json.loads((bundle / "release-manifest.json").read_text())


def write_manifest(bundle, manifest):
    (bundle / "release-manifest.json").write_text(json.dumps(manifest, indent=2))


class AssembleBundle(unittest.TestCase):
    def test_bundle_holds_the_lock_the_report_and_the_manifest_but_no_image(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            names = sorted(path.name for path in bundle.iterdir())
            self.assertEqual(["pins-report.txt", "release-manifest.json", "west.lock.yml"], names)

    def test_manifest_records_the_image_hash_and_the_documented_identity(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            manifest = read_manifest(bundle)
            image_sha256 = hashlib.sha256(IMAGE).hexdigest()
            self.assertEqual(image_sha256, manifest["image_sha256"])
            self.assertEqual(
                firmware_identity.firmware_identity(image_sha256, CONFIG, TARGET, base),
                manifest["firmware_identity"],
            )
            self.assertEqual("crux-firmware-identity-v2", manifest["identity_algorithm"])
            self.assertEqual("0.1.0+1", manifest["product_version"])
            self.assertEqual("v0.1.0", manifest["release_tag"])

    def test_manifest_follows_the_one_platform_schema(self):
        # docs/schemas/release-manifest.schema.json: generic names, product fields under extensions.
        with tempfile.TemporaryDirectory() as base:
            manifest = read_manifest(make_bundle(base))
            self.assertEqual(1, manifest["schema_version"])
            self.assertEqual("1.0.1", manifest["toolchain_version"])
            self.assertEqual("ubuntu-24.04", manifest["build_image"])
            self.assertEqual({"security_counter": 0}, manifest["extensions"])
            for old in ("zephyr_bin_sha256", "firmware_identity_algorithm", "sdk_version", "runner_image",
                        "security_counter"):
                self.assertNotIn(old, manifest)

    def test_assemble_needs_a_target(self):
        # No default board: the platform schema names no default target.
        with tempfile.TemporaryDirectory() as base:
            metadata = {key: value for key, value in METADATA.items() if key != "target"}
            build = make_build_dir(base)
            lock, pins = make_inputs(base)
            spdx = make_spdx_dir(base)
            with self.assertRaisesRegex(ValueError, "target"):
                assemble_bundle.assemble(build, lock, pins, pathlib.Path(base) / "bundle", metadata, spdx_dir=spdx)

    def test_assemble_refuses_product_metadata_of_another_form(self):
        # The forms that this product's release takes; the platform schema allows more.
        cases = (
            ("product_version", "0.1.0"),
            ("product_version", "0.1+1"),
            ("security_counter", -1),
            ("security_counter", "0"),
            ("security_counter", True),
            ("release_tag", "0.1.0"),
            ("release_tag", "product-x-0.1.0"),
            ("sdk_version", "1.0"),
            ("sdk_version", "v1.0.1"),
            ("runner_image", "ubuntu/24.04"),
            ("runner_image", ""),
        )
        for name, value in cases:
            with self.subTest(name=name, value=value), tempfile.TemporaryDirectory() as base:
                with self.assertRaisesRegex(ValueError, name):
                    make_bundle(base, **{name: value})

    def test_manifest_records_no_workspace_path(self):
        with tempfile.TemporaryDirectory() as base:
            text = (make_bundle(base) / "release-manifest.json").read_text()
            self.assertNotIn(str(pathlib.Path(base)), text)

    def test_assemble_refuses_a_build_without_a_recorded_workspace(self):
        with tempfile.TemporaryDirectory() as base:
            build = make_build_dir(base)
            (build / "build_info.yml").unlink()
            lock, pins = make_inputs(base)
            spdx = make_spdx_dir(base)
            with self.assertRaisesRegex(ValueError, "build_info.yml"):
                assemble_bundle.assemble(
                    build, lock, pins, pathlib.Path(base) / "bundle", METADATA, spdx_dir=spdx
                )

    def test_manifest_hashes_every_other_item(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            hashes = read_manifest(bundle)["bundle_hashes"]
            self.assertEqual({"pins-report.txt", "west.lock.yml"}, set(hashes))
            self.assertEqual(hashlib.sha256(PINS.encode()).hexdigest(), hashes["pins-report.txt"])

    def test_assemble_refuses_a_build_without_an_image(self):
        with tempfile.TemporaryDirectory() as base:
            build = make_build_dir(base)
            (build / "zephyr" / "zephyr.bin").unlink()
            lock, pins = make_inputs(base)
            spdx = make_spdx_dir(base)
            with self.assertRaises(FileNotFoundError):
                assemble_bundle.assemble(
                    build, lock, pins, pathlib.Path(base) / "bundle", METADATA, spdx_dir=spdx
                )

    def test_manifest_records_the_hash_of_each_spdx_file(self):
        with tempfile.TemporaryDirectory() as base:
            manifest = read_manifest(make_bundle(base))
            expected = {
                name: hashlib.sha256(text.encode()).hexdigest() for name, text in SPDX.items()
            }
            self.assertEqual(expected, manifest["spdx_hashes"])

    def test_spdx_files_stay_outside_the_bundle(self):
        # West spdx writes absolute build paths, which check-release-bundle.py refuses in a bundle item.
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            self.assertFalse(any(path.suffix == ".spdx" for path in bundle.rglob("*")))

    def test_assemble_refuses_a_folder_without_spdx_files(self):
        with tempfile.TemporaryDirectory() as base:
            build = make_build_dir(base)
            lock, pins = make_inputs(base)
            spdx = make_spdx_dir(base, documents={})
            with self.assertRaises(ValueError):
                assemble_bundle.assemble(
                    build, lock, pins, pathlib.Path(base) / "bundle", METADATA, spdx_dir=spdx
                )


class CheckBundle(unittest.TestCase):
    def test_schema_accepts_complete_manifest(self):
        with tempfile.TemporaryDirectory() as base:
            self.assertEqual([], check_bundle.check(make_bundle(base)))

    def test_schema_rejects_missing_hash(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            manifest = read_manifest(bundle)
            del manifest["image_sha256"]
            write_manifest(bundle, manifest)
            problems = check_bundle.check(bundle)
            self.assertTrue(any("image_sha256" in problem for problem in problems), problems)

    def test_schema_rejects_a_malformed_hash(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            manifest = read_manifest(bundle)
            manifest["firmware_identity"] = "not-a-hash"
            write_manifest(bundle, manifest)
            problems = check_bundle.check(bundle)
            self.assertTrue(any("firmware_identity" in problem for problem in problems), problems)

    def test_check_rejects_a_record_of_another_identity_definition(self):
        # A record from before crux-firmware-identity-v2 has no algorithm field; its identity is v1. The release
        # names the definition it expects (--identity-algorithm), because the platform schema allows others.
        for value in (None, "crux-firmware-identity-v1", "crux-firmware-identity-v3"):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                bundle = make_bundle(base)
                manifest = read_manifest(bundle)
                if value is None:
                    del manifest["identity_algorithm"]
                else:
                    manifest["identity_algorithm"] = value
                write_manifest(bundle, manifest)
                problems = check_bundle.check(bundle, identity_algorithm=ALGORITHM)
                self.assertTrue(any("identity_algorithm" in problem for problem in problems), problems)

    def test_check_accepts_the_expected_identity_definition(self):
        with tempfile.TemporaryDirectory() as base:
            self.assertEqual([], check_bundle.check(make_bundle(base), identity_algorithm=ALGORITHM))

    def test_schema_rejects_a_manifest_without_spdx_hashes(self):
        # spdx_hashes is optional in the platform schema; the release requires it by giving --spdx-dir.
        for value in (None, {}, {"app.txt": "0" * 64}, {"app.spdx": "short"}):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                bundle = make_bundle(base)
                manifest = read_manifest(bundle)
                if value is None:
                    del manifest["spdx_hashes"]
                else:
                    manifest["spdx_hashes"] = value
                write_manifest(bundle, manifest)
                problems = check_bundle.check(bundle, spdx_dir=pathlib.Path(base) / "spdx")
                self.assertTrue(any("spdx_hashes" in problem for problem in problems), problems)

    def test_check_accepts_spdx_files_that_match_the_manifest(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            spdx = pathlib.Path(base) / "spdx"
            self.assertEqual([], check_bundle.check(bundle, spdx_dir=spdx))

    def test_check_rejects_an_spdx_file_changed_after_hashing(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            spdx = pathlib.Path(base) / "spdx"
            (spdx / "app.spdx").write_text(SPDX["app.spdx"] + "PackageName: added\n")
            problems = check_bundle.check(bundle, spdx_dir=spdx)
            self.assertTrue(any("app.spdx" in problem for problem in problems), problems)

    def test_check_rejects_an_spdx_file_missing_from_either_side(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            spdx = pathlib.Path(base) / "spdx"
            (spdx / "zephyr.spdx").unlink()
            (spdx / "build.spdx").write_text("SPDXVersion: SPDX-2.3\n")
            problems = check_bundle.check(bundle, spdx_dir=spdx)
            self.assertTrue(any("zephyr.spdx" in problem for problem in problems), problems)
            self.assertTrue(any("build.spdx" in problem for problem in problems), problems)

    def test_command_line_checks_the_spdx_hashes_when_given_the_folder(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            spdx = pathlib.Path(base) / "spdx"
            script = str(CHECKER_SCRIPT)
            command = [sys.executable, script, str(bundle), "--spdx-dir", str(spdx),
                       "--identity-algorithm", ALGORITHM]
            clean = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(0, clean.returncode, clean.stderr)
            (spdx / "app.spdx").write_text("changed\n")
            changed = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(1, changed.returncode)
            self.assertIn("app.spdx", changed.stderr)
            other = read_manifest(bundle)
            other["identity_algorithm"] = "crux-firmware-identity-v1"
            write_manifest(bundle, other)
            (spdx / "app.spdx").write_text(SPDX["app.spdx"])
            refused = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(1, refused.returncode)
            self.assertIn("identity_algorithm", refused.stderr)

    def test_command_line_warns_when_no_spdx_folder_is_given(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            script = str(CHECKER_SCRIPT)
            result = subprocess.run([sys.executable, script, str(bundle)], capture_output=True, text=True)
            self.assertIn("SPDX files were not checked", result.stderr)

    def test_check_rejects_elf_in_bundle(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            (bundle / "zephyr.elf").write_bytes(b"\x7fELF")
            problems = check_bundle.check(bundle)
            self.assertTrue(any("zephyr.elf" in problem for problem in problems), problems)

    def test_check_rejects_map_and_image_files_in_bundle(self):
        for name in ("zephyr.map", "zephyr.bin", "app.hex", "signed.img"):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as base:
                bundle = make_bundle(base)
                (bundle / name).write_bytes(b"x")
                problems = check_bundle.check(bundle)
                self.assertTrue(any(name in problem for problem in problems), problems)

    def test_check_rejects_a_raw_image_under_another_name(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            put_item(bundle, "firmware.dat", IMAGE)  # the very bytes of zephyr.bin
            problems = check_bundle.check(bundle)
            self.assertTrue(any("firmware.dat" in problem for problem in problems), problems)

    def test_check_rejects_binary_content_under_a_text_name(self):
        for name, data in (
            ("notes.txt", b"\x7fELF\x02\x01\x01 not text"),
            ("payload", bytes(range(128, 256)) * 4),
            ("sub/dir/ZEPHYR.ELF", b"x"),
            ("archive.dat", b"PK\x03\x04" + b"A" * 20),
            ("archive2.dat", b"\x1f\x8b\x08" + b"A" * 20),
        ):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as base:
                bundle = make_bundle(base)
                put_item(bundle, name, data)
                problems = check_bundle.check(bundle)
                self.assertTrue(any(name in problem for problem in problems), problems)

    def test_check_rejects_hex_and_srecord_text(self):
        for name, text in (
            ("image.txt", ":10010000214601360121470136007EFE09D2190140\n:00000001FF\n"),
            ("image2.txt", "S1137AF00A0A0D0000000000000000000000000061\nS9030000FC\n"),
        ):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as base:
                bundle = make_bundle(base)
                put_item(bundle, name, text.encode())
                problems = check_bundle.check(bundle)
                self.assertTrue(any(name in problem for problem in problems), problems)

    def test_check_rejects_absolute_path_in_item(self):
        for text in (
            "path: /Users/someone/work/app\n",
            "path: /home/runner/work/crux-controller\n",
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
        ):
            with self.subTest(text=text), tempfile.TemporaryDirectory() as base:
                bundle = make_bundle(base)
                put_item(bundle, "pins-report.txt", (PINS + text).encode())
                problems = check_bundle.check(bundle)
                self.assertTrue(any("pins-report.txt" in problem for problem in problems), problems)

    def test_check_accepts_urls_and_relative_paths(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            text = (
                PINS
                + "remote: https://github.com/zephyrproject-rtos/zephyr\n"
                + "remote: https://github.com/wonny-labs/home/tmp/usr\n"
                + "remote: git://example.org/var/lib/x.git\n"
                + "remote: ssh://git@example.org/opt/x.git\n"
                + "path: modules/hal/nxp\n"
                + "path: crux-controller/build/net\n"
                + "path: a/home/b\n"
            )
            put_item(bundle, "pins-report.txt", text.encode())
            self.assertEqual([], check_bundle.check(bundle))

    def test_check_rejects_private_string(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            text = PINS + "note: the throwaway-private-name project\n"
            (bundle / "pins-report.txt").write_text(text)
            manifest = read_manifest(bundle)
            manifest["bundle_hashes"]["pins-report.txt"] = hashlib.sha256(text.encode()).hexdigest()
            write_manifest(bundle, manifest)
            self.assertEqual([], check_bundle.check(bundle))
            problems = check_bundle.check(bundle, private_strings=["Throwaway-Private-Name"])
            self.assertTrue(any("pins-report.txt" in problem for problem in problems), problems)

    def test_check_rejects_an_item_changed_after_hashing(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            (bundle / "west.lock.yml").write_text(LOCK + "# edited\n")
            problems = check_bundle.check(bundle)
            self.assertTrue(any("west.lock.yml" in problem for problem in problems), problems)

    def test_check_rejects_an_item_missing_from_the_hash_list(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            (bundle / "extra.txt").write_text("extra\n")
            problems = check_bundle.check(bundle)
            self.assertTrue(any("extra.txt" in problem for problem in problems), problems)

    def test_private_string_file_skips_comments_after_stripping(self):
        with tempfile.TemporaryDirectory() as base:
            names = pathlib.Path(base) / "private.txt"
            names.write_text("  # indented comment\n\nreal-name\n")
            self.assertEqual(["real-name"], check_bundle.read_private_strings(names))

    def test_command_line_warns_when_no_private_string_list_is_given(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            script = str(CHECKER_SCRIPT)
            result = subprocess.run([sys.executable, script, str(bundle)], capture_output=True, text=True)
            self.assertEqual(0, result.returncode, result.stderr)
            self.assertIn("no private-string list", result.stderr)

    def test_command_line_reads_the_private_string_list_from_a_file(self):
        with tempfile.TemporaryDirectory() as base:
            bundle = make_bundle(base)
            text = PINS + "note: the throwaway-private-name project\n"
            (bundle / "pins-report.txt").write_text(text)
            manifest = read_manifest(bundle)
            manifest["bundle_hashes"]["pins-report.txt"] = hashlib.sha256(text.encode()).hexdigest()
            write_manifest(bundle, manifest)
            names = pathlib.Path(base) / "private.txt"
            names.write_text("# a comment\n\nthrowaway-private-name\n")
            script = str(CHECKER_SCRIPT)
            clean = subprocess.run([sys.executable, script, str(bundle)], capture_output=True, text=True)
            self.assertEqual(0, clean.returncode, clean.stderr)
            found = subprocess.run(
                [sys.executable, script, str(bundle), "--private-strings", str(names)],
                capture_output=True,
                text=True,
            )
            self.assertEqual(1, found.returncode)
            self.assertIn("pins-report.txt", found.stderr)


class RebuildCompare(unittest.TestCase):
    def record(self, base):
        return read_manifest(make_bundle(base))

    def test_rebuild_compare_passes_on_match(self):
        with tempfile.TemporaryDirectory() as base:
            record = self.record(base)
            other = make_build_dir(pathlib.Path(base) / "other")
            self.assertEqual([], rebuild_compare.compare(record, other, TARGET))

    def test_rebuild_compare_fails_on_hash_difference(self):
        with tempfile.TemporaryDirectory() as base:
            record = self.record(base)
            other = make_build_dir(pathlib.Path(base) / "other", image=IMAGE + b"\x00")
            problems = rebuild_compare.compare(record, other, TARGET)
            self.assertTrue(any("image_sha256" in problem for problem in problems), problems)

    def test_rebuild_compare_fails_on_identity_difference(self):
        with tempfile.TemporaryDirectory() as base:
            record = self.record(base)
            other = make_build_dir(pathlib.Path(base) / "other", config=CONFIG + b"CONFIG_NEW=y\n")
            problems = rebuild_compare.compare(record, other, TARGET)
            self.assertEqual(1, len(problems), problems)
            self.assertIn("firmware_identity", problems[0])

    def test_rebuild_compare_passes_for_the_two_workspaces_of_the_ci_rebuild(self):
        with tempfile.TemporaryDirectory() as base:
            first, second = (pathlib.Path(base) / name for name in ("first", "second"))
            configs = [CONFIG + CI_PATH_LINES.format(topdir=topdir).encode() for topdir in CI_TOPDIRS]
            build = make_build_dir(first, config=configs[0], topdir=CI_TOPDIRS[0])
            lock, pins = make_inputs(base)
            spdx = make_spdx_dir(base)
            record = read_manifest(assemble_bundle.assemble(
                build, lock, pins, pathlib.Path(base) / "bundle", METADATA, spdx_dir=spdx))
            other = make_build_dir(second, config=configs[1], topdir=CI_TOPDIRS[1])
            self.assertEqual([], rebuild_compare.compare(record, other, TARGET))
            # The same module path outside the workspace is another configuration.
            moved = make_build_dir(pathlib.Path(base) / "moved", topdir=CI_TOPDIRS[1],
                                   config=CONFIG + CI_PATH_LINES.format(topdir="/opt/w").encode())
            problems = rebuild_compare.compare(record, moved, TARGET)
            self.assertEqual(1, len(problems), problems)
            self.assertIn("firmware_identity", problems[0])

    def test_rebuild_compare_refuses_a_record_of_another_identity_definition(self):
        for value in (None, "crux-firmware-identity-v1"):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as base:
                record = self.record(base)
                if value is None:
                    del record["identity_algorithm"]
                else:
                    record["identity_algorithm"] = value
                other = make_build_dir(pathlib.Path(base) / "other")
                problems = rebuild_compare.compare(record, other, TARGET)
                self.assertEqual(1, len(problems), problems)
                self.assertIn("identity_algorithm", problems[0])
                self.assertIn("crux-firmware-identity-v2", problems[0])
                self.assertIn(str(value or "crux-firmware-identity-v1"), problems[0])

    def test_rebuild_compare_still_compares_the_image_of_a_record_of_another_definition(self):
        with tempfile.TemporaryDirectory() as base:
            record = self.record(base)
            del record["identity_algorithm"]
            other = make_build_dir(pathlib.Path(base) / "other", image=IMAGE + b"\x00")
            problems = rebuild_compare.compare(record, other, TARGET)
            self.assertEqual(2, len(problems), problems)
            self.assertTrue(any("image_sha256" in problem for problem in problems), problems)

    def test_rebuild_compare_needs_a_target(self):
        # No default board.
        with tempfile.TemporaryDirectory() as base:
            record = self.record(base)
            other = make_build_dir(pathlib.Path(base) / "other")
            with self.assertRaises(TypeError):
                rebuild_compare.compare(record, other)
            script = str(ROOT / "scripts" / "framework" / "release" / "rebuild_compare.py")
            record_file = pathlib.Path(base) / "record.json"
            record_file.write_text(json.dumps(record))
            result = subprocess.run([sys.executable, script, "--record", str(record_file), "--build-dir", str(other)],
                                    capture_output=True, text=True)
            self.assertEqual(2, result.returncode)
            self.assertIn("--target", result.stderr)

    def test_rebuild_compare_ignores_comment_only_configuration_changes(self):
        with tempfile.TemporaryDirectory() as base:
            record = self.record(base)
            other = make_build_dir(
                pathlib.Path(base) / "other", config=CONFIG + b"# a path /tmp/elsewhere\n"
            )
            self.assertEqual([], rebuild_compare.compare(record, other, TARGET))


if __name__ == "__main__":
    unittest.main()
