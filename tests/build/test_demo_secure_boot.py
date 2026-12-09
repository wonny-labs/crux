# SPDX-License-Identifier: Apache-2.0
"""Check scripts/demo-secure-boot.py, the no-board secure boot demo runner, without SPSDK.

The cases cover the runner's own logic: the step list and its order, --step with its prerequisites,
the tool check, how each scenario is judged, the exit status, the removal of the temporary folder,
the synthetic image and the byte flips. The SPSDK scenarios themselves run when the script runs.
"""
import contextlib
import importlib.util
import io
from pathlib import Path
import struct
import subprocess
import sys
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/demo-secure-boot.py"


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


demo = load("demo_secure_boot_under_test", SCRIPT)
shared = load("test_hab_sign_image_shared_for_demo", REPO / "tests/build/test_hab_sign_image.py")

TALK_ORDER = ["sign", "structure", "structure-negative", "verify", "wrong-key", "tamper", "no-csf",
              "template-build", "mcuboot-tamper", "update-agent"]


def no_missing_tools():
    return []


class Fake:
    """Scripted command results, and a record of the steps that ran."""

    def __init__(self, results=None):
        self.results = list(results or [])
        self.ran = []

    def call(self, argv, cwd):
        return self.results.pop(0) if self.results else (0, "PASS: fine")

    def step(self, name, expect_code=0, phrase="PASS:", needs=(), available=True):
        def body(ctx):
            self.ran.append(name)
            ctx.expect(name, f"run {name}", ["true"], expect_code, phrase)
        return demo.Step(name, f"the {name} step", body, needs=needs, available=available)


def run(argv, steps=None, tools=no_missing_tools, fake=None, work=None):
    fake = fake or Fake()
    out, err = io.StringIO(), io.StringIO()
    kwargs = {"steps": steps, "tools": tools, "call": fake.call, "out": out, "err": err}
    if work is not None:
        kwargs["make_work"] = work
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = demo.main(argv, **{k: v for k, v in kwargs.items() if v is not None})
    return code, out.getvalue(), err.getvalue()


class StepList(unittest.TestCase):
    def test_list_prints_the_steps_in_the_order_of_the_talk(self):
        code, out, _ = run(["--list"], tools=lambda: ["nxpimage"])
        self.assertEqual(0, code)
        self.assertEqual(TALK_ORDER, [line.split()[0] for line in out.splitlines()])

    def test_list_marks_the_container_steps_as_not_available(self):
        _, out, _ = run(["--list"])
        for line in out.splitlines():
            if line.split()[0] in ("template-build", "mcuboot-tamper", "update-agent"):
                self.assertIn("not available", line)

    def test_an_unknown_step_is_a_usage_error(self):
        with self.assertRaises(SystemExit) as raised, contextlib.redirect_stderr(io.StringIO()):
            demo.parse_args(["--step", "no-such-step"])
        self.assertEqual(2, raised.exception.code)


class ToolCheck(unittest.TestCase):
    def test_missing_tools_stop_the_run_with_one_line(self):
        fake = Fake()
        code, out, err = run([], steps=[fake.step("a")], tools=lambda: ["nxpimage", "cryptography"], fake=fake)
        self.assertEqual(2, code)
        self.assertEqual([], fake.ran)
        self.assertEqual(1, len(err.strip().splitlines()), err)
        self.assertIn("nxpimage", err)
        self.assertIn("cryptography", err)
        self.assertIn("docs/boot-hab-signing.md", err)

    def test_a_wrong_spsdk_version_is_reported(self):
        missing = demo.missing_tools(which=lambda name: "/bin/" + name, version=lambda: "3.13.0",
                                     has_module=lambda name: True, pin="3.14.1")
        self.assertEqual(["nxpimage 3.14.1 (found 3.13.0)"], missing)

    def test_absent_commands_and_package_are_reported(self):
        missing = demo.missing_tools(which=lambda name: None, version=lambda: None,
                                     has_module=lambda name: False, pin="3.14.1")
        self.assertEqual(["nxpimage", "nxpcrypto", "cryptography (Python package)"], missing)

    def test_the_pin_is_read_from_the_requirements_file(self):
        self.assertEqual("3.14.1", demo.spsdk_pin())


class Judging(unittest.TestCase):
    def test_a_refusal_is_expected_exit_1_and_a_fail_line(self):
        self.assertTrue(demo.judge(1, "FAIL:", 1, "FAIL: x: the image signature does not verify\n"))

    def test_a_pass_on_a_tampered_image_is_a_failure(self):
        self.assertFalse(demo.judge(1, "FAIL:", 0, "PASS: x: verify\n"))

    def test_a_pass_line_with_exit_1_is_still_a_failure(self):
        self.assertFalse(demo.judge(1, "FAIL:", 1, "PASS: x\nFAIL: y\n"))

    def test_a_pass_needs_exit_0_and_the_phrase(self):
        self.assertTrue(demo.judge(0, "PASS:", 0, "PASS: x\n"))
        self.assertFalse(demo.judge(0, "PASS:", 0, "nothing\n"))
        self.assertFalse(demo.judge(0, "PASS:", 2, "PASS: x\n"))


class Runner(unittest.TestCase):
    def test_every_step_as_expected_exits_0_with_one_line_each(self):
        fake = Fake()
        code, out, _ = run([], steps=[fake.step("a"), fake.step("b")], fake=fake)
        self.assertEqual(0, code)
        self.assertEqual(["a", "b"], fake.ran)
        lines = [line for line in out.splitlines() if line.startswith(("ok ", "FAILED "))]
        self.assertEqual(2, len(lines), out)
        self.assertIn("expected", lines[0])

    def test_an_unexpected_result_stops_the_run_with_exit_1(self):
        fake = Fake([(0, "PASS: fine"), (0, "PASS: a tampered image")])
        steps = [fake.step("a"), fake.step("b", expect_code=1, phrase="FAIL:"), fake.step("c")]
        code, out, _ = run([], steps=steps, fake=fake)
        self.assertEqual(1, code)
        self.assertEqual(["a", "b"], fake.ran)
        self.assertIn("FAILED b", out)

    def test_step_runs_its_prerequisites_first_and_nothing_else(self):
        fake = Fake()
        steps = [fake.step("a"), fake.step("b", needs=("a",)), fake.step("c")]
        code, _, _ = run(["--step", "b"], steps=steps, fake=fake)
        self.assertEqual(0, code)
        self.assertEqual(["a", "b"], fake.ran)

    def test_a_full_run_reports_container_steps_as_not_run(self):
        fake = Fake()
        steps = [fake.step("a"), fake.step("later", available=False)]
        code, out, _ = run([], steps=steps, fake=fake)
        self.assertEqual(0, code)
        self.assertEqual(["a"], fake.ran)
        self.assertIn("not run later", out)

    def test_selecting_a_container_step_exits_2(self):
        fake = Fake()
        code, out, _ = run(["--step", "template-build"], fake=fake)
        self.assertEqual(2, code)
        self.assertIn("not run template-build", out)


class Cleanup(unittest.TestCase):
    def folders(self):
        made = []

        def make():
            made.append(demo.make_work_folder())
            return made[-1]
        return made, make

    def test_the_work_folder_is_outside_the_repository(self):
        folder = demo.make_work_folder()
        try:
            self.assertFalse(folder.resolve().is_relative_to(REPO))
        finally:
            folder.rmdir()

    def test_the_work_folder_path_is_resolved_so_lines_can_shorten_it(self):
        folder = demo.make_work_folder()
        try:
            self.assertEqual(folder.resolve(), folder)
            ctx = demo.Context(folder, None, io.StringIO())
            self.assertEqual("FAIL: <tmp>/a.bin: no CSF", ctx.summary(f"FAIL: {folder}/a.bin: no CSF\n"))
        finally:
            folder.rmdir()

    def test_the_work_folder_is_deleted_after_a_pass(self):
        made, make = self.folders()
        fake = Fake()
        run([], steps=[fake.step("a")], fake=fake, work=make)
        self.assertFalse(made[0].exists())

    def test_the_work_folder_is_deleted_after_a_failure(self):
        made, make = self.folders()
        fake = Fake([(0, "PASS:")])
        run([], steps=[fake.step("a", expect_code=1, phrase="FAIL:")], fake=fake, work=make)
        self.assertFalse(made[0].exists())

    def test_the_work_folder_is_deleted_after_an_error(self):
        made, make = self.folders()

        def broken(ctx):
            (ctx.work / "key.pem").write_text("secret")
            raise OSError("disk full")
        code, out, err = run([], steps=[demo.Step("a", "broken", broken)], work=make)
        self.assertEqual(1, code)
        self.assertIn("disk full", out + err)
        self.assertFalse(made[0].exists())


class Images(unittest.TestCase):
    def test_the_synthetic_image_is_the_tested_nor_layout(self):
        self.assertEqual(shared.zephyr_image("nor"), demo.synthetic_nor_image())

    def test_the_synthetic_image_passes_the_structure_check(self):
        path = demo.make_work_folder() / "nor.bin"
        try:
            path.write_bytes(demo.synthetic_nor_image())
            result = subprocess.run([sys.executable, str(REPO / "tests/target/check_hab_structure.py"), "check",
                                     str(path), "--medium", "nor", "--csf", "absent"],
                                    capture_output=True, text=True, check=False)
            self.assertEqual(0, result.returncode, result.stdout)
        finally:
            path.unlink()
            path.parent.rmdir()

    def changed(self, before, after):
        return [i for i, (a, b) in enumerate(zip(before, after)) if a != b]

    def test_payload_and_dcd_flips_change_one_byte_in_place(self):
        image = demo.synthetic_nor_image()
        dcd = struct.unpack_from("<I", image, 0x1000 + 12)[0] - 0x60000000
        for where, low, high in (("payload", 0x2000, len(image)), ("dcd", dcd, dcd + 24)):
            with self.subTest(where=where):
                after = demo.flip(image, where)
                offsets = self.changed(image, after)
                self.assertEqual(1, len(offsets))
                self.assertTrue(low <= offsets[0] < high, hex(offsets[0]))

    def signed_like(self):
        return shared.device_image("nor", shared.container("nor"))

    def test_csf_and_signature_flips_land_in_the_csf(self):
        image = self.signed_like()
        csf = struct.unpack_from("<I", image, 0x1000 + 24)[0] - 0x60000000
        for where in ("csf", "signature"):
            with self.subTest(where=where):
                offsets = self.changed(image, demo.flip(image, where))
                self.assertEqual(1, len(offsets))
                self.assertGreater(offsets[0], csf)

    def test_zeroing_the_csf_pointer(self):
        image = self.signed_like()
        after = demo.zero_csf(image)
        self.assertEqual(0, struct.unpack_from("<I", after, 0x1000 + 24)[0])
        self.assertEqual(image[:0x1018] + image[0x101C:], after[:0x1018] + after[0x101C:])


if __name__ == "__main__":
    unittest.main()
