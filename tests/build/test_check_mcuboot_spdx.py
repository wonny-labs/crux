# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/check-mcuboot-spdx.py, which compares the MCUboot SBOM with the sysbuild output.

The check regenerates the document from the build output with scripts/write-mcuboot-spdx.py and
passes only when the document in hand is byte-for-byte equal to it, with its own ``Created`` value.
Each test uses the generator test fixture: a throwaway sysbuild-shaped build folder, an MCUboot Git
checkout and a west manifest, in JSON form so the tests run where PyYAML is missing. The generator
writes the document; each test then changes the document or the build and runs the check.
"""
import codecs
import importlib.util
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/check-mcuboot-spdx.py"
SUPPLIER = "Organization: Example Products"


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


writer_tests = load("test_write_mcuboot_spdx", Path(__file__).with_name("test_write_mcuboot_spdx.py"))
IMAGE = writer_tests.IMAGE


def replace_line(text, prefix, line):
    """Replace the first line that starts with prefix."""
    lines = text.split("\n")
    index = next(number for number, item in enumerate(lines) if item.startswith(prefix))
    lines[index] = line
    return "\n".join(lines)


def insert_after(text, prefix, *new):
    """Insert lines after the first line that starts with prefix."""
    lines = text.split("\n")
    index = next(number for number, item in enumerate(lines) if item.startswith(prefix))
    lines[index + 1:index + 1] = list(new)
    return "\n".join(lines)


class CheckCase(unittest.TestCase):
    """The fixture, a document the script wrote without --release, and the check's helpers."""

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()
        self.fixture = writer_tests.Fixture(self.root)
        written = self.fixture.run()
        self.assertEqual(0, written.returncode, written.stderr)
        self.spdx = self.fixture.output
        self.original = self.spdx.read_bytes()
        self.text = self.original.decode("utf-8")
        self.sha256 = writer_tests.hashlib.sha256(IMAGE).hexdigest()
        self.commit = self.fixture.revision

    def tearDown(self):
        self.temp.cleanup()

    def run_check(self, *extra, supplier=SUPPLIER):
        command = [sys.executable, str(SCRIPT), "--build-dir", str(self.fixture.build),
                   "--spdx", str(self.spdx), "--manifest", str(self.fixture.manifest),
                   "--workspace", str(self.fixture.workspace), "--supplier", supplier, *extra]
        env = dict(os.environ)
        env.pop("SOURCE_DATE_EPOCH", None)
        return subprocess.run(command, capture_output=True, text=True, env=env)

    def assert_passes(self, *extra, **options):
        result = self.run_check(*extra, **options)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        return result

    def assert_refused(self, *expected, extra=(), **options):
        result = self.run_check(*extra, **options)
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        self.assertEqual("", result.stdout)
        lines = result.stderr.strip().splitlines()
        self.assertEqual(1, len(lines), result.stderr)
        for text in expected:
            self.assertIn(text, lines[0])
        self.assertNotIn(str(self.root), lines[0])
        return lines[0]

    def write(self, text):
        self.spdx.write_bytes(text.encode("utf-8") if isinstance(text, str) else text)

    def assert_attack_refused(self, text, *expected):
        """The generator's own output passes, and the changed document fails."""
        self.write(self.original)
        self.assert_passes()
        self.write(text)
        line = self.assert_refused(*expected)
        self.assertNotIn("0" * 64, line)  # no content of the document in the message
        return line


class CheckMcubootSpdxTest(CheckCase):
    # The generator's own output

    def test_generator_output_passes(self):
        result = self.assert_passes()
        self.assertIn(self.sha256, result.stdout)
        self.assertIn(self.commit, result.stdout)

    def test_output_written_without_source_date_epoch_passes(self):
        written = self.fixture.run(epoch=None)
        self.assertEqual(0, written.returncode, written.stderr)
        self.assert_passes()

    def test_output_with_another_namespace_prefix_needs_the_same_prefix(self):
        prefix = "https://example.invalid/sbom"
        written = self.fixture.run("--namespace-prefix", prefix)
        self.assertEqual(0, written.returncode, written.stderr)
        self.assert_refused("line 5", "DocumentNamespace")
        self.assert_passes("--namespace-prefix", prefix)

    def test_another_supplier_fails(self):
        self.assert_refused("line 18", "PackageSupplier", supplier="Organization: Other")

    # The Created line

    def test_created_changed_without_its_namespace_fails(self):
        self.write(self.text.replace("Created: 2025-12-06T00:00:00Z", "Created: 2025-12-07T00:00:00Z"))
        self.assert_refused("line 5", "DocumentNamespace")

    def test_created_that_is_not_an_spdx_date_fails(self):
        for value in ("2025-13-06T00:00:00Z", "2025-12-06 00:00:00Z", "2025-12-06T00:00:00",
                      "2025-12-06T00:00:00+00:00", "２025-12-06T00:00:00Z", "2025-02-30T00:00:00Z", ""):
            with self.subTest(value=value):
                self.write(self.text.replace("Created: 2025-12-06T00:00:00Z", f"Created: {value}"))
                self.assert_refused("line 7", "Created")

    def test_document_without_a_created_line_fails(self):
        self.write(self.text.replace("Created: 2025-12-06T00:00:00Z\n", ""))
        self.assert_refused("line 7", "Created")

    # Changes to the build or the inputs

    def test_rebuilt_image_fails(self):
        (self.fixture.build / "mcuboot/zephyr/zephyr.bin").write_bytes(IMAGE + b"\x02")
        self.assert_refused("line 21", "PackageChecksum")

    def test_missing_or_empty_image_fails(self):
        image = self.fixture.build / "mcuboot/zephyr/zephyr.bin"
        image.write_bytes(b"")
        self.assert_refused("zephyr.bin")
        image.unlink()
        self.assert_refused("zephyr.bin")

    def test_missing_build_record_fails(self):
        self.fixture.meta.unlink()
        self.assert_refused("zephyr.meta", "CONFIG_BUILD_OUTPUT_META=y in sysbuild/mcuboot.conf")

    def test_build_record_states_fail(self):
        for suffix, word in (("-dirty", "dirty"), ("-off", "off"), ("-extra", "extra"),
                             ("-dirty-off", "dirty")):
            with self.subTest(suffix=suffix):
                self.fixture.write_meta(self.commit + suffix, tags=["v2.5.0"])
                self.assert_refused("zephyr.meta", word)

    def test_two_release_tags_in_the_build_record_fail(self):
        self.fixture.write_meta(self.commit, tags=["v2.5.0", "v2.10.0"])
        self.assert_refused("more than one release tag")

    def test_build_record_without_its_release_tag_fails(self):
        self.fixture.write_meta(self.commit, tags=None)
        self.assert_refused("line 16", "PackageVersion")

    def test_build_of_another_commit_fails(self):
        checkout = self.fixture.checkout
        (checkout / "README.md").write_text("changed\n")
        writer_tests.git(checkout, "commit", "-q", "-am", "next")
        other = writer_tests.git(checkout, "rev-parse", "HEAD")
        self.fixture.write_meta(other)
        self.fixture.write_manifest(other)
        self.assert_refused("line 16", "PackageVersion")

    def test_build_record_off_the_pin_fails(self):
        self.fixture.write_meta("b" * 40)
        self.assert_refused("pin")

    @unittest.skipUnless(writer_tests.HAVE_YAML, "PyYAML is not installed (west installs it)")
    def test_block_yaml_build_record_is_read(self):
        import yaml
        record = self.fixture.meta_record(self.commit, tags=["v2.5.0"])
        self.fixture.meta.write_text(yaml.dump(record))
        self.assert_passes()

    def test_malformed_supplier_is_a_usage_error(self):
        for supplier in ("Example Products", "Organization: A\rB", "Organization: A B"):
            with self.subTest(supplier=repr(supplier)):
                result = self.run_check(supplier=supplier)
                self.assertEqual(2, result.returncode, result.stderr)

    # The document itself: classes of byte difference

    def test_document_larger_than_one_mebibyte_fails(self):
        self.write(self.original + b"#" * (1024 * 1024))
        self.assert_refused("1 MiB")

    def test_non_ascii_supplier_passes(self):
        supplier = "Organization: Müller 한글 Products"
        written = self.fixture.run("--supplier", supplier)
        self.assertEqual(0, written.returncode, written.stderr)
        self.assert_passes(supplier=supplier)

    def test_missing_document_fails(self):
        self.spdx.unlink()
        self.assert_refused("mcuboot-image.spdx")

    def test_document_that_is_not_utf8_fails(self):
        self.write(self.original.replace(b"Example Products", b"Example Pr\xffducts"))
        self.assert_refused("UTF-8")

    def test_document_with_a_byte_order_mark_fails(self):
        self.write(codecs.BOM_UTF8 + self.original)
        self.assert_refused("byte order mark")

    def test_document_with_crlf_line_ends_fails(self):
        self.write(self.original.replace(b"\n", b"\r\n"))
        self.assert_refused("line 1", "carriage return")

    def test_document_with_a_lone_carriage_return_fails(self):
        # A reader that splits on CR sees a <text> value open here and hide the lines after it.
        text = self.text.replace("PrimaryPackagePurpose: FIRMWARE\n",
                                 "PrimaryPackagePurpose: FIRMWARE\rPackageComment: <text>\n", 1)
        text = text.replace("##### Package: mcuboot\n", "</text>\n##### Package: mcuboot\n", 1)
        self.assert_attack_refused(text, "line 25", "carriage return")

    def test_line_break_characters_inside_a_line_fail(self):
        for character in (" ", " ", "\x0b", "\x0c", "\x1c", "\x85"):
            with self.subTest(character=repr(character)):
                self.write(self.text.replace("FilesAnalyzed: false\n",
                                             f"FilesAnalyzed: false{character}\n", 1))
                self.assert_refused("line 20", f"U+{ord(character):04X}")

    def test_missing_final_newline_fails(self):
        self.write(self.original.rstrip(b"\n"))
        self.assert_refused("final newline")

    def test_text_after_the_end_fails(self):
        self.write(self.original + b"\n")
        self.assert_refused("after line 42")

    def test_trailing_space_fails(self):
        self.write(self.text.replace("FilesAnalyzed: false\n", "FilesAnalyzed: false \n", 1))
        self.assert_refused("line 20", "FilesAnalyzed")

    # Documents that a tag-value reader could misread

    def test_decoy_package_with_a_second_spdxid_fails(self):
        wrong = "0" * 64
        text = self.text.replace(self.sha256, wrong)
        text += "\n".join([
            "PackageName: mcuboot-image", "SPDXID: SPDXRef-decoy", "SPDXID: SPDXRef-mcuboot-image",
            f"PackageChecksum: SHA256: {self.sha256}", ""])
        self.assert_attack_refused(text, "line 21", "PackageChecksum")

    def test_one_package_with_both_spdx_ids_fails(self):
        text = insert_after(self.text, "SPDXID: SPDXRef-mcuboot-image", "SPDXID: SPDXRef-mcuboot")
        self.assert_attack_refused(text, "line 16", "PackageVersion")

    def test_third_package_with_a_wrong_hash_fails(self):
        text = self.text + "\n".join([
            "", "PackageName: mcuboot-image", "SPDXID: SPDXRef-mcuboot-image-2",
            "PackageDownloadLocation: NOASSERTION", f"PackageChecksum: SHA256: {'0' * 64}", ""])
        self.assert_attack_refused(text, "after line 42")

    def test_wrong_purl_checksum_fails(self):
        text = self.text.replace(f"checksum=sha256:{self.sha256}", f"checksum=sha256:{'0' * 64}")
        self.assert_attack_refused(text, "line 26", "ExternalRef")

    def test_repeated_purl_checksum_qualifier_fails(self):
        text = self.text.replace(f"checksum=sha256:{self.sha256}",
                                 f"checksum=&checksum=sha256:{self.sha256}")
        self.assert_attack_refused(text, "line 26", "ExternalRef")

    def test_second_checksum_line_in_another_spelling_fails(self):
        text = insert_after(self.text, "PackageChecksum:", f"PackageChecksum: sha256: {'0' * 64}")
        self.assert_attack_refused(text, "line 22", "PackageLicenseConcluded")

    def test_download_location_with_the_commit_after_a_fragment_fails(self):
        location = f"git+https://github.com/zephyrproject-rtos/mcuboot@{'0' * 40}#@{self.commit}"
        text = replace_line(self.text, "PackageDownloadLocation: git+",
                            f"PackageDownloadLocation: {location}")
        self.assert_attack_refused(text, "line 34", "PackageDownloadLocation")

    def test_text_after_a_closing_text_tag_fails(self):
        text = self.text.replace("build folder.</text>", "build folder.</text> PackageVersion: 9")
        self.assert_attack_refused(text, "line 8", "DocumentComment")

    def test_lowercase_tag_fails(self):
        text = insert_after(self.text, "PackageFileName:", f"packagechecksum: SHA256: {'0' * 64}")
        self.assert_attack_refused(text, "line 18", "PackageSupplier")


class ReleaseModeTest(CheckCase):
    """The check takes --release like the script: a developer document never passes a release
    check, a release document never passes a developer check, and --release refuses states."""

    def test_developer_document_fails_the_release_check(self):
        self.assert_passes()
        self.assert_refused("line 8", "DocumentComment", extra=("--release",))

    def test_release_document_passes_only_the_release_check(self):
        written = self.fixture.run("--release")
        self.assertEqual(0, written.returncode, written.stderr)
        result = self.assert_passes("--release")
        self.assertNotIn("developer", result.stdout + result.stderr)
        self.assert_refused("line 8", "DocumentComment")

    def test_developer_check_passes_and_says_so(self):
        result = self.assert_passes()
        self.assertIn("developer SBOM, not a release SBOM", result.stdout)

    def test_release_check_refuses_each_state_that_the_developer_check_warns_about(self):
        for record, words in writer_tests.STATE_CASES:
            with self.subTest(words=words):
                writer_tests.write_record(self.fixture, **record)
                written = self.fixture.run()
                self.assertEqual(0, written.returncode, written.stderr)
                result = self.assert_passes()
                self.assertIn(f"warning: zephyr.meta marks {words}", result.stderr)
                self.assert_refused(f"zephyr.meta marks {words}", extra=("--release",))

    def test_state_that_appears_after_writing_fails_the_developer_check(self):
        # The developer document lists the states, so a state that the record gains later changes
        # the regenerated document.
        writer_tests.write_record(self.fixture, others=[("hal_nxp", "c" * 40 + "-dirty")])
        self.assert_refused("line 8", "DocumentComment")


class ScpStyleUrlTest(unittest.TestCase):
    """A deliberate relaxation: for a URL that SPDX cannot write as a VCS location, the document
    names no commit, and the check passes it because it equals the regenerated document."""

    def test_tagged_build_from_an_scp_style_url_passes_and_names_no_commit(self):
        with tempfile.TemporaryDirectory() as temp:
            fixture = writer_tests.Fixture(Path(temp).resolve(), url_base="git@git.example:acme")
            written = fixture.run()
            self.assertEqual(0, written.returncode, written.stderr)
            text = fixture.output.read_text(encoding="utf-8")
            self.assertNotIn(fixture.revision, text)
            self.assertIn("PackageDownloadLocation: NOASSERTION\nFilesAnalyzed: false\n"
                          "PackageLicenseConcluded: NOASSERTION\nPackageLicenseDeclared: Apache",
                          text)
            command = [sys.executable, str(SCRIPT), "--build-dir", str(fixture.build),
                       "--spdx", str(fixture.output), "--manifest", str(fixture.manifest),
                       "--workspace", str(fixture.workspace), "--supplier", SUPPLIER]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(0, result.returncode, result.stderr)
            fixture.write_meta("b" * 40, tags=["v2.5.0"])  # a record off the pin still fails
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(1, result.returncode, result.stderr)
            self.assertIn("pin", result.stderr)


class InProcessTest(unittest.TestCase):
    """The comparison itself, called in-process on documents the generator code renders."""

    MODES = {"developer": (), "release": ("--release",)}

    @classmethod
    def setUpClass(cls):
        cls.check = load("check_mcuboot_spdx", SCRIPT)
        cls.documents, cls.regenerators = {}, {}
        with tempfile.TemporaryDirectory() as temp:
            fixture = writer_tests.Fixture(Path(temp).resolve())
            for mode, extra in cls.MODES.items():
                written = fixture.run(*extra)
                assert written.returncode == 0, written.stderr
                cls.documents[mode] = fixture.output.read_bytes()
                regenerate, _facts = cls.check.regenerator(
                    fixture.build, fixture.manifest, fixture.workspace, SUPPLIER, "mcuboot",
                    cls.check.writer.NAMESPACE_PREFIX, release=mode == "release")
                cls.regenerators[mode] = regenerate  # in a dict, so not a method of the test case

    def test_any_valid_created_time_with_its_own_namespace_passes(self):
        for mode, regenerate in self.regenerators.items():
            with self.subTest(mode=mode):
                self.check.compare(regenerate("2030-01-31T23:59:59Z"), regenerate)

    def test_created_time_without_leading_zeros_fails_even_with_its_own_namespace(self):
        # datetime.strptime accepts "2025-1-6T0:0:0Z"; the SPDX form has two digits per field.
        for value in ("2025-1-6T0:0:0Z", "2025-12-6T00:00:00Z", "2025-12-06T0:00:00Z"):
            with self.subTest(value=value):
                with self.assertRaises(self.check.Mismatch):
                    self.check.compare(self.regenerators["release"](value),
                                       self.regenerators["release"])

    def test_a_document_of_one_mode_fails_the_check_of_the_other(self):
        for mode, other in (("developer", "release"), ("release", "developer")):
            with self.subTest(mode=mode):
                with self.assertRaises(self.check.Mismatch):
                    self.check.compare(self.documents[mode], self.regenerators[other])

    def test_every_one_byte_change_is_refused(self):
        check = self.check
        counts = []
        for mode in self.MODES:
            document, regenerate = self.documents[mode], self.regenerators[mode]
            check.compare(document, regenerate)  # the output itself passes
            tested = 0
            for position in range(len(document)):
                for changed in (document[:position] + bytes([document[position] ^ 0x01])
                                + document[position + 1:],
                                document[:position] + document[position + 1:]):
                    with self.assertRaises(check.Mismatch, msg=f"{mode} byte {position}"):
                        check.compare(changed, regenerate)
                    tested += 1
            self.assertEqual(2 * len(document), tested)
            counts.append(f"{mode} {tested} ({len(document)} positions)")
        print(f"\nbyte mutations refused: {', '.join(counts)}", file=sys.stderr)


if __name__ == "__main__":
    unittest.main()
