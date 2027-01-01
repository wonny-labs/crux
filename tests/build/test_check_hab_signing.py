# SPDX-License-Identifier: Apache-2.0
"""Check scripts/check-hab-signing.py, the HAB signing check of a built MCUboot image, without SPSDK.

The cases cover the script's own logic with scripted tool results: the order of the steps, which SRK
hash each verification uses, how each result is judged, the exit status, the byte change of the
changed-image control, the RAM limit read from the MCUboot configuration and the removal of the
temporary folder. tests/build/check_hab_signing_spsdk/test_hab_signing.py runs the real tools.
"""
import contextlib
import hashlib
import importlib.util
import io
from pathlib import Path
import re
import shutil
import struct
import sys
import tempfile
import unittest
import unittest.mock

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/check-hab-signing.py"


def load(name, path):
    """Import a file as a module without writing __pycache__ beside it."""
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


check = load("check_hab_signing_under_test", SCRIPT)
shared = load("test_hab_sign_image_shared_for_check", REPO / "tests/build/test_hab_sign_image.py")

HASH = {"release": "11" * 32, "other": "22" * 32}


def signed_like(medium):
    """A device image with a CSF, laid out as the signing step writes it."""
    return shared.device_image(medium, shared.container(medium))


class FakeTools:
    """Plays the signing tool, nxpcrypto and the verifier as their documented results say.

    The verifier passes only the image that the fake signer wrote, checked against the hash of the key
    set that signed it; another hash is a wrong root of trust and a changed image a bad signature.
    """

    def __init__(self, medium="emmc", verify_override=None):
        self.medium, self.verify_override = medium, verify_override
        self.calls, self.signed, self.signed_with = [], None, None

    def __call__(self, argv, cwd):
        self.calls.append(argv)
        if argv[1].endswith("hab_sign_image.py") and argv[2] == "keys":
            key_set = Path(argv[argv.index("-o") + 1])
            (key_set / "crts").mkdir(parents=True)
            for number in range(1, 5):
                (key_set / "crts" / f"SRK{number}_rsa3072_ca_cert.pem").write_text("certificate")
            return 0, f"throwaway RSA-3072 key set: {key_set}"
        if argv[1].endswith("hab_sign_image.py") and argv[2] == "sign":
            output = Path(argv[argv.index("-o") + 1])
            self.signed = signed_like(self.medium)
            self.signed_with = Path(argv[argv.index("--keys") + 1]).name
            output.write_bytes(self.signed)
            return 0, "HAB-signed for emmc with a throwaway RSA-3072 set; the image has a well-formed CSF"
        if argv[0].endswith("nxpcrypto"):
            key_set = Path(argv[argv.index("-k") + 1]).parents[1].name
            return 0, f"RoT hash: '{HASH[key_set]}'"
        if argv[1].endswith("hab_verify_image.py"):
            if self.verify_override:
                return self.verify_override(argv, self.verify)
            return self.verify(argv)
        raise AssertionError(f"unexpected command {argv}")

    def verify(self, argv):
        image, expected = Path(argv[2]), argv[argv.index("--srk-hash") + 1]
        if expected != HASH[self.signed_with]:
            return 1, f"FAIL: {image}: the SRK table hash {HASH[self.signed_with]} differs from the expected"
        if image.read_bytes() != self.signed:
            return 1, f"FAIL: {image}: the image signature does not verify with its key"
        return 0, f"PASS: {image}: verified"

    def verifications(self):
        return [argv for argv in self.calls if argv[1].endswith("hab_verify_image.py")]


def run(argv, fake=None, tools=lambda: [], work=None):
    fake = fake or FakeTools()
    out, err = io.StringIO(), io.StringIO()
    kwargs = {"tools": tools, "call": fake, "out": out, "err": err}
    if work is not None:
        kwargs["make_work"] = work
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = check.main(argv, **kwargs)
    return code, out.getvalue(), err.getvalue()


class InputImage:
    """An unsigned eMMC image in a folder of its own, outside the repository."""

    def __init__(self, testcase, medium="emmc"):
        folder = tempfile.TemporaryDirectory(prefix="crux-hab-check-input-")
        testcase.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.path = self.folder / "mcuboot.bootable.bin"
        self.path.write_bytes(shared.zephyr_image(medium))


class Steps(unittest.TestCase):
    def test_the_real_image_passes_and_both_controls_are_refused(self):
        image = InputImage(self)
        fake = FakeTools()
        code, out, err = run([str(image.path), "--medium", "emmc"], fake=fake)
        self.assertEqual(0, code, out + err)
        self.assertIn("ok step=verify", out)
        self.assertIn("ok step=control-wrong-root", out)
        self.assertIn("ok step=control-changed-image", out)
        self.assertIn("result=pass", out.splitlines()[-1])

    def test_the_image_is_signed_with_the_release_set_and_rsa_3072(self):
        image = InputImage(self)
        fake = FakeTools()
        run([str(image.path), "--medium", "emmc"], fake=fake)
        sign = [argv for argv in fake.calls if argv[2:3] == ["sign"]]
        self.assertEqual(1, len(sign))
        self.assertEqual(str(image.path.resolve()), sign[0][3])
        self.assertEqual("release", Path(sign[0][sign[0].index("--keys") + 1]).name)
        self.assertEqual("3072", sign[0][sign[0].index("--key-size") + 1])
        self.assertEqual("emmc", sign[0][sign[0].index("--medium") + 1])

    def test_each_verification_uses_the_intended_hash_and_image(self):
        image = InputImage(self)
        fake = FakeTools()
        run([str(image.path), "--medium", "emmc"], fake=fake)
        used = [(Path(argv[2]).name, argv[argv.index("--srk-hash") + 1]) for argv in fake.verifications()]
        self.assertEqual(3, len(used))
        self.assertEqual(HASH["release"], used[0][1])
        self.assertEqual(HASH["other"], used[1][1])
        self.assertEqual(used[0][0], used[1][0], "the wrong-root control verifies the signed image itself")
        self.assertEqual(HASH["release"], used[2][1])
        self.assertNotEqual(used[0][0], used[2][0], "the changed-image control verifies a changed copy")

    def test_a_control_that_passes_fails_the_check(self):
        image = InputImage(self)
        fake = FakeTools(verify_override=lambda argv, default: (0, f"PASS: {argv[2]}: verified"))
        code, out, _ = run([str(image.path), "--medium", "emmc"], fake=fake)
        self.assertEqual(1, code)
        self.assertIn("FAILED step=control-wrong-root", out)
        self.assertIn("result=fail", out.splitlines()[-1])

    def test_a_changed_image_that_passes_fails_the_check(self):
        image = InputImage(self)

        def changed_passes(argv, default):
            if argv[argv.index("--srk-hash") + 1] == HASH["other"]:
                return default(argv)
            return 0, f"PASS: {argv[2]}: verified"
        code, out, _ = run([str(image.path), "--medium", "emmc"], fake=FakeTools(verify_override=changed_passes))
        self.assertEqual(1, code)
        self.assertIn("ok step=control-wrong-root", out)
        self.assertIn("FAILED step=control-changed-image", out)

    def test_a_control_refused_for_another_reason_fails_the_check(self):
        image = InputImage(self)

        def other_reason(argv, default):
            if argv[argv.index("--srk-hash") + 1] == HASH["other"]:
                return 1, f"FAIL: {argv[2]}: no CSF"
            return default(argv)
        code, out, _ = run([str(image.path), "--medium", "emmc"], fake=FakeTools(verify_override=other_reason))
        self.assertEqual(1, code)
        self.assertIn("FAILED step=control-wrong-root", out)

    def test_a_refused_real_image_fails_the_check_before_the_controls(self):
        image = InputImage(self)
        fake = FakeTools(verify_override=lambda argv, default: (1, f"FAIL: {argv[2]}: the image signature "
                                                                   "does not verify"))
        code, out, _ = run([str(image.path), "--medium", "emmc"], fake=fake)
        self.assertEqual(1, code)
        self.assertIn("FAILED step=verify", out)
        self.assertEqual(1, len(fake.verifications()))

    def test_a_refused_signing_fails_the_check(self):
        image = InputImage(self)
        fake = FakeTools()
        real = fake.__call__

        def refuse_sign(argv, cwd):
            if argv[2:3] == ["sign"]:
                return 1, "error: the image already has a CSF"
            return real(argv, cwd)
        code, out, _ = run([str(image.path), "--medium", "emmc"], fake=refuse_sign)
        self.assertEqual(1, code)
        self.assertIn("FAILED step=sign", out)

    def test_a_pass_line_with_exit_1_is_not_a_refusal(self):
        self.assertFalse(check.judge(1, "differs", 1, "PASS: x\nFAIL: differs\n"))
        self.assertTrue(check.judge(1, "differs", 1, "FAIL: x differs\n"))
        self.assertFalse(check.judge(0, "PASS:", 0, "nothing\n"))
        self.assertFalse(check.judge(0, "PASS:", 2, "PASS: x\n"))

    def test_the_phrases_are_the_verifiers_own(self):
        source = (REPO / "zephyr/boot/hab_verify_image.py").read_text()
        self.assertIn(check.WRONG_ROOT, source)
        # The verifier formats the signature name into its text and names the image signature "image".
        self.assertIn(check.CHANGED_IMAGE.replace("image", "{what}", 1), source)
        self.assertIn('img_key, "image")', source)


class Inputs(unittest.TestCase):
    def test_missing_tools_stop_the_check_with_exit_2_and_run_nothing(self):
        image = InputImage(self)
        fake = FakeTools()
        code, _, err = run([str(image.path), "--medium", "emmc"], fake=fake,
                           tools=lambda: ["nxpimage", "cryptography (Python package)"])
        self.assertEqual(2, code)
        self.assertEqual([], fake.calls)
        self.assertIn("nxpimage", err)
        self.assertIn("docs/boot-hab-signing.md", err)

    def test_a_missing_image_is_exit_2(self):
        fake = FakeTools()
        code, _, err = run(["/nonexistent/mcuboot.bootable.bin", "--medium", "emmc"], fake=fake)
        self.assertEqual(2, code)
        self.assertEqual([], fake.calls)
        self.assertIn("image=", err)

    def test_the_ram_limit_comes_from_the_mcuboot_configuration(self):
        image = InputImage(self)
        config = image.folder / ".config"
        config.write_text("CONFIG_FOO=y\nCONFIG_SRAM_SIZE=448\n")
        fake = FakeTools()
        code, _, _ = run([str(image.path), "--medium", "emmc", "--mcuboot-config", str(config)], fake=fake)
        self.assertEqual(0, code)
        sign = [argv for argv in fake.calls if argv[2:3] == ["sign"]][0]
        self.assertEqual(str(448 * 1024), sign[sign.index("--max-size") + 1])

    def test_a_configuration_without_the_ram_size_is_exit_2(self):
        image = InputImage(self)
        config = image.folder / ".config"
        config.write_text("CONFIG_FOO=y\n")
        fake = FakeTools()
        code, _, err = run([str(image.path), "--medium", "emmc", "--mcuboot-config", str(config)], fake=fake)
        self.assertEqual(2, code)
        self.assertEqual([], fake.calls)
        self.assertIn("CONFIG_SRAM_SIZE", err)

    def test_max_size_and_configuration_are_exclusive(self):
        with self.assertRaises(SystemExit) as raised, contextlib.redirect_stderr(io.StringIO()):
            check.parse_args(["a.bin", "--medium", "emmc", "--max-size", "1", "--mcuboot-config", "c"])
        self.assertEqual(2, raised.exception.code)

    def test_missing_tools_are_reported(self):
        missing = check.missing_tools(which=lambda name: None, version=lambda: None,
                                      has_module=lambda name: False, pin="3.14.1", python=(3, 12))
        self.assertEqual(["nxpimage", "nxpcrypto", "cryptography (Python package)"], missing)
        missing = check.missing_tools(which=lambda name: "/bin/" + name, version=lambda: "3.13.0",
                                      has_module=lambda name: True, pin="3.14.1", python=(3, 11))
        self.assertEqual(["Python 3.12 (found 3.11)", "nxpimage 3.14.1 (found 3.13.0)"], missing)


class Output(unittest.TestCase):
    def test_lines_name_no_temporary_path_and_end_with_the_input_digest(self):
        image = InputImage(self)
        made = []

        def make():
            made.append(check.make_work_folder())
            return made[-1]
        code, out, _ = run([str(image.path), "--medium", "emmc"], work=make)
        self.assertEqual(0, code)
        self.assertNotIn(str(made[0]), out)
        digest = hashlib.sha256(image.path.read_bytes()).hexdigest()
        self.assertIn(f"input_sha256={digest}", out.splitlines()[-1])
        for line in out.splitlines():
            self.assertFalse(line.endswith("."), line)
            self.assertNotIn("PRIVATE KEY", line)

    def temporary_roots(self, *folders):
        """The work folder and the temporary directory, as given and resolved."""
        roots = {tempfile.gettempdir(), str(Path(tempfile.gettempdir()).resolve())}
        for folder in folders:
            roots |= {str(folder), str(Path(folder).resolve())}
        return roots

    def test_an_error_naming_a_temporary_path_prints_neither_path(self):
        image = InputImage(self)
        made = []

        def make():
            made.append(check.make_work_folder())
            return made[-1]

        def broken(argv, cwd):
            raise OSError(13, "Permission denied", str(made[0] / "release" / "crts" / "SRK1.pem"))
        code, out, err = run([str(image.path), "--medium", "emmc"], fake=broken, work=make)
        self.assertEqual(1, code)
        self.assertIn("Permission denied", err)
        self.assertIn("<tmp>", err)
        for root in self.temporary_roots(made[0]):
            self.assertNotIn(root, out + err)

    def test_a_failed_step_does_not_print_the_signing_tools_folder(self):
        image = InputImage(self)
        signer_folder = Path(tempfile.gettempdir()) / "crux-hab-sign-abc123"
        fake = FakeTools()
        real = fake.__call__

        def refuse_sign(argv, cwd):
            if argv[2:3] == ["sign"]:
                return 1, f"error: nxpimage failed; see {signer_folder}/csf.bd"
            return real(argv, cwd)
        code, out, err = run([str(image.path), "--medium", "emmc"], fake=refuse_sign)
        self.assertEqual(1, code)
        self.assertIn("FAILED step=sign", out)
        self.assertIn("<tmp>/crux-hab-sign-abc123/csf.bd", out)
        for root in self.temporary_roots():
            self.assertNotIn(root, out + err)


class Cleanup(unittest.TestCase):
    def folders(self):
        made = []

        def make():
            made.append(check.make_work_folder())
            return made[-1]
        return made, make

    def test_the_work_folder_is_private_and_outside_the_repository(self):
        folder = check.make_work_folder()
        try:
            self.assertFalse(folder.resolve().is_relative_to(REPO))
            self.assertEqual(0o700, folder.stat().st_mode & 0o777)
        finally:
            folder.rmdir()

    def test_the_work_folder_is_deleted_after_a_pass(self):
        image = InputImage(self)
        made, make = self.folders()
        code, _, _ = run([str(image.path), "--medium", "emmc"], work=make)
        self.assertEqual(0, code)
        self.assertFalse(made[0].exists())

    def test_the_work_folder_is_deleted_after_a_failure(self):
        image = InputImage(self)
        made, make = self.folders()
        fake = FakeTools(verify_override=lambda argv, default: (0, "PASS: x"))
        code, _, _ = run([str(image.path), "--medium", "emmc"], fake=fake, work=make)
        self.assertEqual(1, code)
        self.assertFalse(made[0].exists())

    def test_the_work_folder_is_deleted_after_an_error(self):
        image = InputImage(self)
        made, make = self.folders()

        def broken(argv, cwd):
            (made[0] / "key.pem").write_text("secret")
            raise OSError("disk full")
        code, out, err = run([str(image.path), "--medium", "emmc"], fake=broken, work=make)
        self.assertEqual(1, code)
        self.assertIn("disk full", out + err)
        self.assertFalse(made[0].exists())

    def test_a_work_folder_inside_the_repository_is_refused(self):
        image = InputImage(self)
        fake = FakeTools()
        inside = REPO / "build" / "crux-hab-check-inside"

        def make():
            inside.mkdir(parents=True)
            return inside
        try:
            code, out, err = run([str(image.path), "--medium", "emmc"], fake=fake, work=make)
        finally:
            if inside.exists():
                inside.rmdir()
        self.assertEqual(2, code)
        self.assertEqual([], fake.calls)
        self.assertIn("TMPDIR", err)
        self.assertNotIn(str(REPO), out + err)
        self.assertIn("result=fail", out.splitlines()[-1])

    def test_a_work_folder_left_after_removal_fails_the_check(self):
        image = InputImage(self)
        made, make = self.folders()
        self.addCleanup(lambda: made and made[0].exists() and shutil.rmtree(made[0]))
        with unittest.mock.patch.object(check.shutil, "rmtree"):
            code, out, err = run([str(image.path), "--medium", "emmc"], work=make)
        self.assertTrue(made[0].exists())
        self.assertEqual(1, code)
        self.assertIn("not removed", err)
        self.assertNotIn(str(made[0]), out + err)
        self.assertIn("result=fail", out.splitlines()[-1])


class ChangedImage(unittest.TestCase):
    def changed(self, before, after):
        return [i for i, (a, b) in enumerate(zip(before, after)) if a != b]

    def test_the_payload_offsets_are_the_signers(self):
        signer = load("hab_sign_image_for_check", REPO / "zephyr/boot/hab_sign_image.py")
        for medium in ("nor", "emmc"):
            self.assertEqual(signer.LAYOUTS[medium]["load"], check.PAYLOAD[medium])
            self.assertEqual(signer.LAYOUTS[medium]["ivt"], check.IVT[medium])

    def test_one_signed_payload_byte_changes(self):
        for medium in ("nor", "emmc"):
            with self.subTest(medium=medium):
                image = signed_like(medium)
                after = check.change_payload_byte(image, medium)
                offsets = self.changed(image, after)
                self.assertEqual(len(image), len(after))
                self.assertEqual(1, len(offsets))
                csf = struct.unpack_from("<I", image, check.IVT[medium] + 24)[0] - shared.START[medium]
                self.assertTrue(check.PAYLOAD[medium] <= offsets[0] < csf, hex(offsets[0]))

    def test_an_image_without_a_csf_is_refused(self):
        with self.assertRaisesRegex(ValueError, "no CSF"):
            check.change_payload_byte(shared.zephyr_image("emmc"), "emmc")

    def test_a_csf_before_the_changed_byte_is_refused(self):
        image = bytearray(signed_like("emmc"))
        start = struct.unpack_from("<I", image, check.IVT["emmc"] + 0x20)[0]
        struct.pack_into("<I", image, check.IVT["emmc"] + 24, start + check.PAYLOAD["emmc"])
        with self.assertRaisesRegex(ValueError, "not before the CSF"):
            check.change_payload_byte(bytes(image), "emmc")


class Script(unittest.TestCase):
    def test_the_script_has_no_vendor_name_in_its_messages(self):
        messages = re.findall(r'f?"([^"\n]*)"', SCRIPT.read_text())
        for message in messages:
            self.assertNotIn("NXP", message)
            self.assertNotIn("SPSDK", message)


if __name__ == "__main__":
    unittest.main()
