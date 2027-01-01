# SPDX-License-Identifier: Apache-2.0
"""Checks of the framework's file area, CRUX_FRAMEWORK_FILE_AREA of framework/Kconfig.

The symbol carries the area "update" of the Crux File service: its start, the binding of its
directory, the file permissions of the roles and its size options. SFTP turns it on, and an image
without SSH may turn it on alone. The host test test_file_area_start.c runs the start, and the
native_sim scenario serial_only.file_area runs the area without SSH. What an image with SSH does is
in test_framework_ssh.py.
"""

import os
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

from test_framework_ssh import (ROOT, c_code, cmake_code, conf_values, depends, function_body, guarded,
                                kconfig_entry, read)

sys.path.insert(0, str(ROOT / "tests" / "build"))
from test_board_neutral_zephyr import KCONFIGLIB  # noqa: E402

AREA = "CRUX_FRAMEWORK_FILE_AREA"
LIMITS = {"CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES": "4194304",
          "CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES": "2097152",
          "CRUX_FRAMEWORK_SFTP_MAX_ENTRIES": "16"}
# The Crux and Zephyr symbols that framework/Kconfig reads here, as plain prompted symbols.
BASE = ("CRUX_TIME", "CRUX_LOGGING", "MULTITHREADING", "CRUX_ACCESS", "CRUX_CONFIG_SERVICE",
        "CRUX_MGMT_STATUS", "CRUX_SYSTEM", "FILE_SYSTEM", "CRUX_FRAMEWORK")
STUBS = tuple(name for name in BASE if name != "CRUX_FRAMEWORK") + (
    "CRUX_FILE_SERVICE", "CRUX_CLI_CONSOLE", "CRUX_SSH", "CRUX_SSH_CLI", "CRUX_SSH_SFTP")


@unittest.skipUnless(KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class KconfigEvaluation(unittest.TestCase):
    """framework/Kconfig itself, evaluated."""

    def kconf(self, *enabled, **values):
        with tempfile.TemporaryDirectory() as directory:
            stub = pathlib.Path(directory) / "Kconfig"
            stub.write_text("".join(f'config {name}\n\tbool "{name}"\n' for name in STUBS) +
                            f'source "{ROOT / "framework/Kconfig"}"\n')
            kconf = KCONFIGLIB.Kconfig(str(stub), warn=False)
        for name in BASE + enabled:
            kconf.syms[name].set_value("y")
        for name, value in values.items():
            kconf.syms[name].set_value(value)
        return kconf

    def value(self, kconf, name):
        return kconf.syms[name].str_value

    def assertArea(self, kconf, on):
        self.assertEqual("y" if on else "n", self.value(kconf, AREA))
        for name, default in LIMITS.items():
            self.assertEqual(default if on else "", self.value(kconf, name), name)

    def test_sftp_turns_the_area_on_and_it_cannot_be_turned_off(self):
        sftp = ("CRUX_FILE_SERVICE", "CRUX_SSH", "CRUX_SSH_SFTP")
        self.assertArea(self.kconf(*sftp), True)
        self.assertArea(self.kconf(*sftp, **{AREA: "n"}), True)

    def test_an_image_without_sftp_has_no_area_unless_it_asks(self):
        for enabled in (("CRUX_FILE_SERVICE",), ("CRUX_FILE_SERVICE", "CRUX_SSH")):
            with self.subTest(enabled=enabled):
                self.assertArea(self.kconf(*enabled), False)
                self.assertArea(self.kconf(*enabled, AREA), True)

    def test_sftp_that_the_framework_does_not_start_leaves_the_choice_to_the_product(self):
        enabled = ("CRUX_FILE_SERVICE", "CRUX_SSH", "CRUX_SSH_SFTP")
        self.assertArea(self.kconf(*enabled, CRUX_FRAMEWORK_SSH="n"), False)
        self.assertArea(self.kconf(*enabled, AREA, CRUX_FRAMEWORK_SSH="n"), True)

    def test_the_area_needs_the_file_service_and_access(self):
        self.assertArea(self.kconf(AREA), False)
        self.assertArea(self.kconf("CRUX_FILE_SERVICE", AREA, CRUX_FRAMEWORK_ACCESS="n"), False)


class Kconfig(unittest.TestCase):
    def test_the_symbol_needs_nothing_of_ssh(self):
        needed = depends(kconfig_entry(AREA))
        self.assertIn("CRUX_FRAMEWORK_ACCESS && CRUX_FILE_SERVICE", needed)
        self.assertNotIn("SSH", needed)


class Zone(unittest.TestCase):
    def test_the_zone_builds_the_area_under_its_symbol(self):
        compose = cmake_code(read("framework/compose/CMakeLists.txt"))
        start = compose.index(f"if(CONFIG_{AREA})")
        block = compose[start:compose.index("\nendif()", start)]
        self.assertIn("file_area_start.c", block)
        self.assertIn("crux::file_service", block)
        self.assertEqual(1, compose.count("file_area_start.c"))
        self.assertEqual(1, compose.count("crux::file_service"))

    def test_one_file_starts_the_file_service_and_it_names_nothing_of_ssh(self):
        starts = [path.name for path in sorted((ROOT / "framework").rglob("*.c"))
                  if "crux_file_service_start(" in c_code(path.read_text())]
        self.assertEqual(["file_area_start.c"], starts)
        code = c_code(read("framework/compose/file_area_start.c"))
        self.assertNotRegex(code, r"(?i)ssh_port|crux_ssh|zephyr/")

    def test_the_port_header_includes_nothing(self):
        self.assertNotIn("#include", c_code(read("framework/src/file_area_port.h")))


class Start(unittest.TestCase):
    def setUp(self):
        self.code = c_code(read("framework/src/framework.c"))
        table = self.code[self.code.index("static const startup_step_t steps[]"):]
        self.table = table[:table.index("\n};")]

    def test_the_symbol_alone_binds_the_directory_and_grants_the_permissions(self):
        position = self.code.index("config.file_area = true;")
        self.assertTrue(guarded(self.code, position, f"CONFIG_{AREA}"))
        opening = self.code.rfind("#if", 0, position)
        self.assertEqual(f"#ifdef CONFIG_{AREA}", self.code[opening:].split("\n", 1)[0])

    def test_the_step_runs_before_the_command_line_and_only_when_ssh_does_not_start_the_area(self):
        # No operation of the File service may run before its start returned
        # (<crux/file_service.h>), so the step comes before anything that takes a command.
        step = self.table.index('{{"file area", phase_file_area, false}, DEADLINE_MANAGEMENT_MS, NULL}')
        self.assertTrue(guarded(self.table, step, "FILE_AREA_STEP"))
        self.assertGreater(step, self.table.index('{{"device services",'))
        self.assertLess(step, self.table.index('{{"command line",'))
        # SftpTexts evaluates FILE_AREA_PORT_SFTP for each combination of the two SSH symbols.
        self.assertRegex(self.code, r"#ifdef CONFIG_CRUX_FRAMEWORK_FILE_AREA\n"
                                    r'#include "file_area_port.h"\n'
                                    r"#ifndef FILE_AREA_PORT_SFTP\n#define FILE_AREA_STEP 1\n")

    def test_the_step_needs_the_services(self):
        phase = function_body(self.code, "static int phase_file_area(void)")
        self.assertLess(phase.index("!management_services_started"),
                        phase.index("crux_framework_file_area_port_start()"))


class SftpTexts(unittest.TestCase):
    """The texts for the operator say SFTP only in an image that the framework serves SFTP from:
    Crux's CONFIG_CRUX_SSH_SFTP alone does not start the server."""

    SSH = "CONFIG_CRUX_FRAMEWORK_SSH"
    SFTP = "CONFIG_CRUX_SSH_SFTP"
    SFTP_TEXTS = ("sftp root not bound: sftp is not available",
                  "factory reset: the SFTP files could not be removed")
    OTHER_TEXTS = ("file area not bound: it is not available",
                   "factory reset: the uploaded files could not be removed")

    def texts(self, *symbols):
        """The two messages of access_start.c, as the C preprocessor chooses them."""
        source = read("framework/compose/access_start.c")
        choice = re.search(r"^#ifdef FILE_AREA_PORT_SFTP\n.*?^#endif$", source, re.DOTALL | re.MULTILINE)
        self.assertIsNotNone(choice, "access_start.c chooses its texts by FILE_AREA_PORT_SFTP")
        program = (f'#include "{ROOT / "framework/src/file_area_port.h"}"\n{choice.group(0)}\n'
                   "FILE_AREA_NOT_BOUND\nFILE_AREA_NOT_REMOVED\n")
        done = subprocess.run(["cc", "-E", "-P", *(f"-D{symbol}=1" for symbol in symbols), "-"],
                              input=program, capture_output=True, text=True, check=True)
        return tuple(re.findall(r'"([^"]*)"', done.stdout))

    def test_sftp_is_named_only_when_the_framework_serves_it(self):
        self.assertEqual(self.SFTP_TEXTS, self.texts(self.SSH, self.SFTP))
        for symbols in ((), (self.SSH,), (self.SFTP,)):
            with self.subTest(symbols=symbols):
                self.assertEqual(self.OTHER_TEXTS, self.texts(*symbols))

    def test_both_texts_are_logged(self):
        code = c_code(read("framework/compose/access_start.c"))
        for name in ("FILE_AREA_NOT_BOUND", "FILE_AREA_NOT_REMOVED"):
            self.assertIn(f"note(CRUX_LOG_ERROR, {name});", code)


class AdapterInclude(unittest.TestCase):
    """crux::access keeps the adapter header private, so a scenario that includes it adds the
    folder itself. Only a Zephyr build shows a missing one."""

    def test_a_scenario_that_includes_the_adapter_header_adds_its_folder(self):
        users = [path for path in sorted((ROOT / "tests/framework").glob("*/src/*.c"))
                 if "<crux_access_adapter.h>" in path.read_text()]
        self.assertIn("test_file_area.c", [path.name for path in users])
        for path in users:
            with self.subTest(source=path.name):
                cmake = cmake_code((path.parents[1] / "CMakeLists.txt").read_text())
                # In a file with a branch for each scenario, the branch of this source.
                branch = [part for part in re.split(r"\n(?:else)?if\(CRUX_SERIAL_ONLY", cmake)
                          if f"src/{path.name}" in part]
                self.assertEqual(1, len(branch))
                self.assertIn('target_include_directories(app PRIVATE '
                              '"${ZEPHYR_CRUX_MODULE_DIR}/components/access/adapter")', branch[0])


class Scenario(unittest.TestCase):
    FOLDER = "tests/framework/serial_only"

    def test_the_scenario_runs_the_area_without_ssh(self):
        cases = read(f"{self.FOLDER}/testcase.yaml")
        case = cases[cases.index("crux.framework.native_sim.serial_only.file_area:"):]
        for text in ("CRUX_SERIAL_ONLY_SCENARIO=file_area", "CONFIG_CRUX_FILE_SERVICE=y",
                     f"CONFIG_{AREA}=y"):
            self.assertIn(text, case)
        self.assertNotIn("CONFIG_CRUX_SSH", conf_values(f"{self.FOLDER}/prj.conf"))
        source = read(f"{self.FOLDER}/src/test_file_area.c")
        for text in ('"phase file area ok"', "CRUX_FILE_SERVICE_ERR_DENIED", '"read-only"'):
            self.assertIn(text, source)


if __name__ == "__main__":
    unittest.main()
