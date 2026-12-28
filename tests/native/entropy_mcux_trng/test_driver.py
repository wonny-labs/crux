#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The build-local i.MX RT TRNG driver serialises its callers; the pinned driver does not.

The model (model.c) compiles the whole driver against host stand-ins for the Zephyr headers, the HAL's own
TRNG_GetRandomData() from the workspace's hal_nxp, and a model of the TRNG registers, the k_mutex and a
single core with priority preemption. It does not reproduce the hardware's timing or a board run.

ZEPHYR_BASE names the pinned Zephyr checkout (default: ../zephyr beside the repository), and hal_nxp is
read from modules/hal/nxp beside it. The Zephyr v4.4.2 driver is read from CRUX_ZEPHYR_V4_4_2, a tree of
that revision, or else from the ZEPHYR_BASE Git history.
"""
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
ZEPHYR = Path(os.environ.get("ZEPHYR_BASE", ROOT.parent / "zephyr"))
HAL = ZEPHYR.parent / "modules/hal/nxp/mcux/mcux-sdk-ng/drivers/trng/fsl_trng.c"
# fsl_trng.c at the hal_nxp revision that Zephyr v4.5.0 pins (a8b437ef366ff9a6f9bee3377dc189c4d2623f5b).
HAL_SHA256 = "ad595ff9f24f833b0cf248777bc0bc3344f3e4a2e4e96c3a6a53b7e9ffd3b854"
V4_4_2_REVISION = "dccb09599635bdff17633fa7e9dab014b91dce90"
V4_5_0 = "620b9f16b7745fc3fe25c4fe4235b87aa842771d26341aae13ac2ba3d44b6e26"
V4_4_2 = "eccf60f5a078013f9370d6c7a640b5c646783fcf7484746b98bc3b760d1d5363"
SCRIPT = ROOT / "zephyr/prepare_entropy_mcux_trng.py"


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


PREPARE = load("prepare_entropy_mcux_trng", SCRIPT)


def definition(text, pattern):
    """The function whose header matches pattern at the start of a line, through the first closing brace
    at the start of a line. Counting braces would not work: the HAL closes its loop in both branches of an
    #if."""
    match = re.search(pattern, text, re.MULTILINE)
    if match is None:
        raise AssertionError(f"no definition matches {pattern!r}")
    return text[match.start():text.index("\n}\n", match.end()) + 2]


def pinned_source():
    return (ZEPHYR / PREPARE.RELATIVE_SOURCE).read_bytes()


def v4_4_2_source():
    tree = os.environ.get("CRUX_ZEPHYR_V4_4_2")
    if tree:
        return (Path(tree) / PREPARE.RELATIVE_SOURCE).read_bytes()
    result = subprocess.run(["git", "-C", str(ZEPHYR), "show",
                             f"{V4_4_2_REVISION}:{PREPARE.RELATIVE_SOURCE.as_posix()}"],
                            capture_output=True, check=False)
    if result.returncode != 0:
        raise AssertionError(f"Zephyr v4.4.2 ({V4_4_2_REVISION}) is not in {ZEPHYR}: fetch it, or set "
                             "CRUX_ZEPHYR_V4_4_2 to a tree of that revision")
    return result.stdout


def fake_zephyr(root, source):
    """A Zephyr tree holding only the given driver bytes."""
    zephyr = root / "zephyr"
    (zephyr / PREPARE.RELATIVE_SOURCE).parent.mkdir(parents=True)
    (zephyr / PREPARE.RELATIVE_SOURCE).write_bytes(source)
    return zephyr


def run_model(driver):
    """Compile the driver bytes into the model and run every schedule."""
    hal = HAL.read_bytes()
    if hashlib.sha256(hal).hexdigest() != HAL_SHA256:
        raise AssertionError(f"{HAL} is not the fsl_trng.c that this model was written against")
    text = hal.decode()
    with tempfile.TemporaryDirectory(prefix="crux-trng-") as directory:
        work = Path(directory)
        (work / "driver.c").write_bytes(driver)
        (work / "hal_functions.inc").write_text(
            definition(text, r"^static uint32_t trng_ReadEntropy\(TRNG_Type \*base, uint32_t index\)\n\{")
            + "\n\n"
            + definition(text, r"^status_t TRNG_GetRandomData\(TRNG_Type \*base, void \*data, size_t dataSize\)\n\{")
            + "\n")
        subprocess.run([os.environ.get("CC", "cc"), "-std=c17", "-Wall", "-Wextra", "-Werror", "-pthread",
                        "-DCONFIG_PM_DEVICE=1", "-I", str(HERE / "include"), "-I", str(work),
                        str(work / "driver.c"), str(HERE / "hal_model.c"), str(HERE / "model.c"),
                        "-o", str(work / "model")], check=True)
        return subprocess.run([str(work / "model")], capture_output=True, text=True, check=False, timeout=120)


class Model(unittest.TestCase):
    def assert_serialised(self, driver):
        result = run_model(driver)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS", result.stdout)

    def test_generated_driver_at_the_pin_serialises_its_callers(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "entropy_mcux_trng.c"
            PREPARE.prepare(ZEPHYR, output)
            self.assert_serialised(output.read_bytes())

    def test_generated_driver_of_v4_4_2_serialises_its_callers(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "out/entropy_mcux_trng.c"
            PREPARE.prepare(fake_zephyr(root, v4_4_2_source()), output)
            self.assert_serialised(output.read_bytes())

    def test_pinned_drivers_let_a_second_caller_in(self):
        # Negative control: the model must see the unpatched drivers fail.
        for source in (pinned_source(), v4_4_2_source()):
            result = run_model(source)
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
            for scenario in ("aligned read against aligned read", "read against power-management turn-on",
                             "turn-on against read"):
                self.assertRegex(result.stdout, scenario + r": .*between A's accesses: [1-9]")


class Preparation(unittest.TestCase):
    def test_the_workspace_holds_the_pinned_driver(self):
        self.assertEqual(hashlib.sha256(pinned_source()).hexdigest(), V4_5_0)

    def test_exactly_the_v4_5_0_and_v4_4_2_drivers_are_accepted(self):
        self.assertEqual({V4_5_0, V4_4_2}, set(PREPARE.SOURCES))
        self.assertEqual(hashlib.sha256(v4_4_2_source()).hexdigest(), V4_4_2)

    def test_each_driver_has_its_own_patch_in_patches(self):
        self.assertEqual(ROOT / "patches/zephyr/entropy-mcux-trng-lock.patch", PREPARE.SOURCES[V4_5_0][0])
        self.assertEqual(ROOT / "patches/zephyr/entropy-mcux-trng-lock-v4.4.2.patch", PREPARE.SOURCES[V4_4_2][0])
        for patch, _ in PREPARE.SOURCES.values():
            self.assertTrue(patch.is_file(), patch)

    def test_good_run_writes_the_driver_and_its_record(self):
        for source in (pinned_source(), v4_4_2_source()):
            with tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                zephyr = fake_zephyr(root, source)
                output = root / "out/entropy_mcux_trng.c"
                metadata = PREPARE.prepare(zephyr, output)
                generated = output.read_bytes()
                upstream = hashlib.sha256(source).hexdigest()
                self.assertEqual(metadata["upstream_sha256"], upstream)
                self.assertEqual(metadata["generated_sha256"], PREPARE.SOURCES[upstream][1])
                self.assertEqual(hashlib.sha256(generated).hexdigest(), PREPARE.SOURCES[upstream][1])
                self.assertIn(b"k_mutex_lock(", generated)
                self.assertEqual((zephyr / PREPARE.RELATIVE_SOURCE).read_bytes(), source)
                self.assertTrue(output.with_suffix(".json").is_file())

    def test_driver_with_one_changed_byte_is_rejected(self):
        changed = bytearray(pinned_source())
        changed[len(changed) // 2] ^= 0x01
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "out/entropy_mcux_trng.c"
            with self.assertRaises(ValueError):
                PREPARE.prepare(fake_zephyr(root, bytes(changed)), output)
            self.assertFalse(output.exists())
            self.assertFalse(output.with_suffix(".json").exists())

    def test_output_inside_zephyr_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            zephyr = fake_zephyr(Path(directory), pinned_source())
            output = zephyr / "drivers/entropy/generated/entropy_mcux_trng.c"
            with self.assertRaises(ValueError):
                PREPARE.prepare(zephyr, output)
            self.assertFalse(output.exists())

    def test_the_other_version_s_patch_does_not_fit(self):
        for source, other in ((pinned_source(), V4_4_2), (v4_4_2_source(), V4_5_0)):
            with tempfile.TemporaryDirectory() as directory:
                work = Path(directory)
                target = work / PREPARE.RELATIVE_SOURCE
                target.parent.mkdir(parents=True)
                target.write_bytes(source)
                result = subprocess.run(["git", "apply", "--no-index", "--check",
                                         str(PREPARE.SOURCES[other][0])], cwd=work,
                                        capture_output=True, check=False)
                self.assertNotEqual(result.returncode, 0)

    def test_the_command_line_names_the_failure_and_writes_nothing(self):
        changed = bytearray(pinned_source())
        changed[0] ^= 0x01
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "out/entropy_mcux_trng.c"
            result = subprocess.run([sys.executable, str(SCRIPT), str(fake_zephyr(root, bytes(changed))),
                                     str(output)], capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 1)
            self.assertIn("FAIL:", result.stderr)
            self.assertIn("patches/zephyr/README.md", result.stderr)
            self.assertFalse(output.exists())


class Replacement(unittest.TestCase):
    def test_missing_or_duplicate_driver_source_rejected(self):
        source = ZEPHYR / PREPARE.RELATIVE_SOURCE
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            for count in (0, 2):
                project = work / str(count)
                project.mkdir()
                listing = " ".join('"' + str(source) + '"' for _ in range(count))
                (project / "CMakeLists.txt").write_text(
                    'cmake_minimum_required(VERSION 3.20)\nproject(trng_replacement C)\n'
                    'add_library(drivers__entropy STATIC)\n'
                    + ('target_sources(drivers__entropy PRIVATE ' + listing + ')\n' if count else '')
                    + 'set(ZEPHYR_BASE "' + str(ZEPHYR) + '")\n'
                    + 'set(PYTHON_EXECUTABLE "' + sys.executable + '")\n'
                    + 'include("' + str(ROOT / 'zephyr/entropy_mcux_trng_lock.cmake') + '")\n')
                result = subprocess.run(["cmake", "-S", str(project), "-B", str(project / "build")],
                                        capture_output=True, text=True, check=False)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("Expected exactly one pinned TRNG driver source, found " + str(count),
                              result.stdout + result.stderr)

    def test_exactly_one_driver_source_is_replaced(self):
        source = ZEPHYR / PREPARE.RELATIVE_SOURCE
        with tempfile.TemporaryDirectory() as directory:
            project = Path(directory)
            (project / "CMakeLists.txt").write_text(
                'cmake_minimum_required(VERSION 3.20)\nproject(trng_replacement C)\n'
                'add_library(drivers__entropy STATIC "' + str(source) + '")\n'
                + 'set(ZEPHYR_BASE "' + str(ZEPHYR) + '")\n'
                + 'set(PYTHON_EXECUTABLE "' + sys.executable + '")\n'
                + 'include("' + str(ROOT / 'zephyr/entropy_mcux_trng_lock.cmake') + '")\n'
                + 'get_target_property(listed drivers__entropy SOURCES)\n'
                + 'message(STATUS "TRNG sources: ${listed}")\n')
            result = subprocess.run(["cmake", "-S", str(project), "-B", str(project / "build")],
                                    capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            listed = re.search(r"TRNG sources: (.*)", result.stdout).group(1)
            self.assertNotIn(str(source), listed)
            self.assertIn("crux-entropy-mcux-trng/entropy_mcux_trng.c", listed)


if __name__ == "__main__":
    unittest.main()
