#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The measurement build of the base image (tests/board_images/base_measurement).

The measurement build is the base image of tests/framework/fixture/image with one more Zephyr module and
one more configuration fragment. These checks keep it opt-in, keep the normal base image free of the
measurement options, and keep the build command of its README equal to the base image's CI build.
"""

import re
import unittest
from pathlib import Path

try:
    import tomllib
except ModuleNotFoundError:  # Python before 3.11
    tomllib = None

ROOT = Path(__file__).resolve().parents[2]
MEASUREMENT = ROOT / "tests" / "board_images" / "base_measurement"
IMAGE = ROOT / "tests" / "framework" / "fixture" / "image"
CHECKS = ROOT / "scripts" / "ci" / "checks.toml"

# The Zephyr options that only the measurement build turns on.
MEASUREMENT_OPTIONS = ("THREAD_ANALYZER", "SYS_HEAP_RUNTIME_STATS", "SYS_HEAP_ARRAY_SIZE",
                       "CRUX_BASE_MEASUREMENT")
# The lines that the report prints, as its README documents them.
REPORT_LINES = ("MEASURE-START", "MEASURE-HEAP", "MEASURE-REPORT")


def read(path):
    return path.read_text(encoding="utf-8")


def assignments(path):
    """The CONFIG_ assignments of a Kconfig fragment, as name -> value."""
    values = {}
    for line in read(path).splitlines():
        match = re.match(r"^CONFIG_(\w+)=(.*)$", line.strip())
        if match:
            values[match.group(1)] = match.group(2)
    return values


def base_overlays():
    """The overlays of the base image's Budget build in scripts/ci/checks.toml."""
    text = read(CHECKS)
    block = text.split("[jobs.framework-budget-base]", 1)[1].split("\n[", 1)[0]
    return re.search(r'OVERLAY = "([^"]*)"', block).group(1)


class NormalImageIsUnchanged(unittest.TestCase):
    def test_no_file_of_the_base_image_names_a_measurement_option(self):
        for path in sorted(p for p in IMAGE.rglob("*") if p.is_file()):
            text = read(path)
            for option in MEASUREMENT_OPTIONS:
                with self.subTest(path=path.relative_to(ROOT).as_posix(), option=option):
                    self.assertNotIn(option, text)

    def test_the_base_image_does_not_name_the_measurement_folder(self):
        for path in sorted(p for p in IMAGE.rglob("*") if p.is_file()):
            with self.subTest(path=path.relative_to(ROOT).as_posix()):
                self.assertNotIn("base_measurement", read(path))


class Module(unittest.TestCase):
    def test_the_folder_is_a_zephyr_module_with_cmake_and_kconfig(self):
        text = read(MEASUREMENT / "zephyr" / "module.yml")
        self.assertRegex(text, r"(?m)^\s+cmake: \.$")
        self.assertRegex(text, r"(?m)^\s+kconfig: Kconfig$")

    def test_the_option_is_off_unless_the_fragment_turns_it_on(self):
        kconfig = read(MEASUREMENT / "Kconfig")
        block = kconfig.split("config CRUX_BASE_MEASUREMENT\n", 1)[1].split("\nconfig ", 1)[0]
        self.assertIn("bool", block)
        self.assertNotRegex(block, r"(?m)^\s+default y")

    def test_the_option_uses_zephyrs_thread_analyzer_and_heap_statistics(self):
        kconfig = read(MEASUREMENT / "Kconfig")
        block = kconfig.split("config CRUX_BASE_MEASUREMENT\n", 1)[1].split("\nconfig ", 1)[0]
        self.assertRegex(block, r"(?m)^\s+select THREAD_ANALYZER\b")
        self.assertRegex(block, r"(?m)^\s+select SYS_HEAP_RUNTIME_STATS$")
        self.assertRegex(block, r"(?m)^\s+depends on !ARCH_POSIX$")

    def test_every_kconfig_symbol_carries_the_enabling_prefix(self):
        symbols = re.findall(r"(?m)^config\s+(\w+)", read(MEASUREMENT / "Kconfig"))
        self.assertIn("CRUX_BASE_MEASUREMENT", symbols)
        self.assertEqual([], [s for s in symbols
                              if s != "CRUX_BASE_MEASUREMENT" and not s.startswith("CRUX_BASE_MEASUREMENT_")])

    def test_the_module_builds_its_source_only_when_the_option_is_on(self):
        text = read(MEASUREMENT / "CMakeLists.txt")
        self.assertIn("if(CONFIG_CRUX_BASE_MEASUREMENT)", text)
        self.assertIn("src/base_measurement.c", text)

    def test_the_source_prints_the_documented_lines(self):
        source = read(MEASUREMENT / "src" / "base_measurement.c")
        readme = read(MEASUREMENT / "README.md")
        for line in REPORT_LINES:
            with self.subTest(line=line):
                self.assertIn(f'"{line}', source)
                self.assertIn(f"`{line}", readme)
        self.assertIn("thread_analyzer_print(", source)
        self.assertIn("sys_heap_array_get(", source)
        self.assertIn("sys_heap_runtime_stats_get(", source)

    def test_the_source_includes_the_kernel_before_any_other_zephyr_header(self):
        # zephyr/debug/thread_analyzer.h reaches the Arm architecture headers, which use struct
        # k_thread, before zephyr/kernel.h defines it: the board build failed with "invalid use of
        # undefined type 'struct k_thread'". Zephyr's own thread_analyzer.c includes kernel.h first.
        source = read(MEASUREMENT / "src" / "base_measurement.c")
        zephyr = re.findall(r"(?m)^#include <(zephyr/[^>]+)>", source)
        self.assertEqual("zephyr/kernel.h", zephyr[0], zephyr)


class Fragment(unittest.TestCase):
    def test_the_fragment_turns_on_the_measurement_and_a_heap_array(self):
        values = assignments(MEASUREMENT / "measurement.conf")
        self.assertEqual("y", values.get("CRUX_BASE_MEASUREMENT"))
        self.assertGreater(int(values.get("SYS_HEAP_ARRAY_SIZE", "0")), 0)

    def test_the_fragment_enlarges_the_log_buffer_for_the_report(self):
        base = int(assignments(IMAGE / "conf" / "base.conf")["LOG_BUFFER_SIZE"])
        self.assertGreater(int(assignments(MEASUREMENT / "measurement.conf")["LOG_BUFFER_SIZE"]), base)


class BuildCommand(unittest.TestCase):
    def command(self):
        text = read(MEASUREMENT / "README.md")
        blocks = re.findall(r"```(?:sh|bash|console)?\n(.*?)```", text, re.DOTALL)
        builds = [b for b in blocks if "west build" in b]
        self.assertEqual(1, len(builds), "one west build command")
        return builds[0]

    def test_it_builds_the_base_image_with_the_measurement_module_and_fragment(self):
        command = self.command()
        self.assertIn("tests/framework/fixture/image", command)
        self.assertIn("-DZEPHYR_EXTRA_MODULES=", command)
        self.assertIn("tests/board_images/base_measurement", command)
        self.assertIn("-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", command)
        self.assertRegex(command, r"-DEXTRA_CONF_FILE=conf/base\.conf;[^\"\s]*base_measurement/measurement\.conf")

    def test_it_uses_the_overlays_of_the_base_images_ci_build(self):
        self.assertIn(f'"-DEXTRA_DTC_OVERLAY_FILE={base_overlays()}"', self.command())

    def test_the_test_guide_lists_the_folder(self):
        self.assertIn("`tests/board_images/base_measurement/`", read(ROOT / "tests" / "suites.md"))


@unittest.skipIf(tomllib is None, "reading scripts/ci/checks.toml needs Python 3.11 or later (tomllib)")
class CiBuild(unittest.TestCase):
    """CI compiles the measurement source for the board: build only, nothing is programmed."""

    def check(self, check_id):
        checks = tomllib.loads(read(CHECKS))["check"]
        found = [c for c in checks if c["id"] == check_id]
        self.assertEqual(1, len(found), check_id)
        return found[0]

    def test_the_base_job_builds_the_measurement_image_after_the_base_image(self):
        check = self.check("base-measurement-build")
        self.assertEqual("framework-base", check["job"])
        run = check["run"]
        self.assertIn("west build -p always -b \"$BOARD\" -d crux/build/base-measurement", run)
        self.assertIn("crux/tests/framework/fixture/image", run)
        self.assertIn("-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", run)
        self.assertIn('-DZEPHYR_EXTRA_MODULES=$PWD/crux/tests/board_images/base_measurement', run)
        self.assertIn('"-DEXTRA_CONF_FILE=conf/base.conf;$PWD/crux/tests/board_images/base_measurement/'
                      'measurement.conf"', run)
        self.assertIn(f'"-DEXTRA_DTC_OVERLAY_FILE={base_overlays()}"', run)

    def test_the_build_fails_when_the_measurement_source_is_left_out(self):
        # The option depends on other options; an unmet dependency only warns and would leave the
        # source out of a build that still passes.
        run = self.check("base-measurement-build")["run"]
        for option in ("CONFIG_CRUX_BASE_MEASUREMENT=y", "CONFIG_THREAD_ANALYZER=y",
                       "CONFIG_SYS_HEAP_RUNTIME_STATS=y"):
            with self.subTest(option=option):
                self.assertIn(option, run)
        self.assertIn("_k_thread_obj_crux_base_measurement", run)

    def test_it_runs_no_board_command(self):
        run = self.check("base-measurement-build")["run"]
        self.assertNotRegex(run, r"west\s+(flash|debug|debugserver|attach|rtt)\b")
        self.assertNotRegex(run.lower(), r"jlink|pyocd|uhubctl")


if __name__ == "__main__":
    unittest.main()
