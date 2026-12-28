# SPDX-License-Identifier: Apache-2.0
"""The patch that lets MCUboot build and run with RAM load and serial recovery together (zephyr/patches.yml).

The tests apply the patch to a copy of MCUboot's ram_load.c, never to the workspace, and run MCUboot's real loader and
image check on the host (fixtures/mcuboot_ram_load_recovery). They need the MCUboot of the west group crux-boot, or the
path of an MCUboot checkout in CRUX_MCUBOOT, and are skipped without one. The other half of the tests shows what goes
wrong without each part of the patch: when one of those fails after an update of MCUboot, the patch can go.
"""
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
PATCHES = REPO / "zephyr/patches"
PATCH_LIST = REPO / "zephyr/patches.yml"
FIXTURE = Path(__file__).resolve().parent / "fixtures/mcuboot_ram_load_recovery"
MCUBOOT = Path(os.environ.get("CRUX_MCUBOOT",
                              Path(os.environ.get("CRUX_WORKSPACE", REPO.parent)) / "bootloader/mcuboot"))
RAM_LOAD = "boot/bootutil/src/ram_load.c"
CC = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")

SOURCES = ("bootutil_area", "bootutil_find_key", "bootutil_img_hash", "bootutil_img_security_cnt", "bootutil_loader",
           "bootutil_misc", "bootutil_public", "image_validate", "loader", "swap_misc", "swap_scratch", "tlv")
LEVELS = ("OFF", "LOW", "MEDIUM")
SCENARIOS = ("start", "damaged copy", "recovery first", "recovery after a start")
PANIC = "MCUboot stopped in its fault injection panic"

DECLARATION = "static FIH_DECLARE(image_data_in_ram, FIH_FAILURE);"
CONSTANT = "static fih_ret image_data_in_ram = FIH_NEGATIVE_VALUE;"
NO_VALUE = "static fih_ret image_data_in_ram;"
HARDENED_RETURN = "\tFIH_RET(image_data_in_ram);"
PLAIN_RETURN = "\treturn image_data_in_ram;"


def listed_patches():
    """The entries of patches.yml, read without a YAML package. They are flat maps of one-line values."""
    text = PATCH_LIST.read_text() if PATCH_LIST.is_file() else ""
    return [dict(re.findall(r"^(?:  - |    )([a-z0-9-]+): (\S.*)$", entry, re.MULTILINE))
            for entry in re.split(r"(?m)^(?=  - )", text)[1:]]


class PatchListTest(unittest.TestCase):
    def test_the_list_names_the_patch_and_its_hash(self):
        entry, = listed_patches()
        self.assertEqual("bootloader/mcuboot", entry["module"])
        self.assertEqual(hashlib.sha256((PATCHES / entry["path"]).read_bytes()).hexdigest(), entry["sha256sum"])

    def test_the_patch_changes_one_file_of_mcuboot(self):
        """The approval of the patch covers this file only."""
        entry, = listed_patches()
        changed = re.findall(r"^(?:---|\+\+\+) (\S+)", (PATCHES / entry["path"]).read_text(), re.MULTILINE)
        self.assertEqual([f"a/{RAM_LOAD}", f"b/{RAM_LOAD}"], changed)


@unittest.skipUnless(CC and shutil.which("git"), "a C compiler and git are needed")
@unittest.skipUnless((MCUBOOT / RAM_LOAD).is_file(), "the workspace has no MCUboot (west group crux-boot)")
class RamLoadWithRecoveryTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def patched(self):
        """ram_load.c after the listed patches, applied as west patch does."""
        copy = self.folder / RAM_LOAD
        copy.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(MCUBOOT / RAM_LOAD, copy)
        for entry in listed_patches():
            applied = subprocess.run(["git", "apply", str(PATCHES / entry["path"])], cwd=self.folder,
                                     capture_output=True, text=True, check=False)
            self.assertEqual(0, applied.returncode, applied.stderr)
        return copy.read_text()

    def changed(self, *changes):
        text = (MCUBOOT / RAM_LOAD).read_text()
        for old, new in changes:
            self.assertEqual(1, text.count(old), f"MCUboot's {RAM_LOAD} no longer has: {old}")
            text = text.replace(old, new)
        return text

    def build(self, ram_load, level):
        source = self.folder / "ram_load.c"
        source.write_text(ram_load)
        program = self.folder / "test"
        bootutil = MCUBOOT / "boot/bootutil"
        tinycrypt = MCUBOOT / "ext/tinycrypt/lib"
        includes = (FIXTURE / "include", bootutil / "include", bootutil / "src", tinycrypt / "include")
        built = subprocess.run(
            [CC, "-std=gnu11", "-O1", "-Wall", "-Werror", "-DNDEBUG", "-D__BOOTSIM__", f"-DMCUBOOT_FIH_PROFILE_{level}",
             *(f"-I{folder}" for folder in includes), str(source),
             *(str(bootutil / f"src/{name}.c") for name in SOURCES),
             *(str(tinycrypt / f"source/{name}.c") for name in ("sha256", "utils")),
             str(FIXTURE / "fault_injection.c"), str(FIXTURE / "test_recovery.c"), "-o", str(program)],
            capture_output=True, text=True, check=False)
        return program, built

    def program(self, ram_load, level):
        program, built = self.build(ram_load, level)
        self.assertEqual(0, built.returncode, built.stderr)
        return program

    def run_scenario(self, program, scenario):
        result = subprocess.run([str(program), scenario], capture_output=True, text=True, check=False, timeout=60)
        return result.returncode, result.stdout

    def test_with_the_patch_every_scenario_passes(self):
        source = self.patched()
        for level in LEVELS:
            with self.subTest(level=level):
                program = self.program(source, level)
                for scenario in SCENARIOS:
                    with self.subTest(scenario=scenario):
                        self.assertEqual((0, ""), self.run_scenario(program, scenario))

    def test_without_the_patch_the_file_does_not_compile(self):
        for level in LEVELS:
            with self.subTest(level=level):
                _, built = self.build(self.changed(), level)
                self.assertNotEqual(0, built.returncode)
                self.assertIn("image_data_in_ram", built.stderr)

    def test_without_an_initial_value_recovery_judges_the_ram_and_not_the_slot(self):
        """Zero is not FIH_NEGATIVE_VALUE at any level, so it means that the image is in RAM."""
        source = self.changed((DECLARATION, NO_VALUE), (HARDENED_RETURN, PLAIN_RETURN))
        for level in LEVELS:
            with self.subTest(level=level):
                returncode, output = self.run_scenario(self.program(source, level), "recovery first")
                self.assertEqual(1, returncode, output)
                self.assertIn("recovery_accepts_the_slot()", output)

    def test_with_the_hardened_return_a_good_image_stops_in_a_panic(self):
        """FIH_RET lowers the control-flow counter that only FIH_CALL raises, and no reader uses FIH_CALL."""
        source = self.changed((DECLARATION, CONSTANT))
        self.assertEqual((0, ""), self.run_scenario(self.program(source, "OFF"), "start"))
        for level in ("LOW", "MEDIUM"):
            with self.subTest(level=level):
                returncode, output = self.run_scenario(self.program(source, level), "start")
                self.assertEqual(3, returncode, output)
                self.assertIn(PANIC, output)


if __name__ == "__main__":
    unittest.main()
