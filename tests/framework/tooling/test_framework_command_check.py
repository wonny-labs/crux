# SPDX-License-Identifier: Apache-2.0
"""The framework's rules for the build check of the commands (scripts/check-cli-commands.py).

The framework passes them in framework/cmake/cli_commands.cmake. A small CMake project includes that
file as a build does, from a module, and the test reads the argument file that the check gets. The
rules then run on the framework's own commands and on a product's: on plain data, and on linked
images, which need pyelftools and a compiler that links ELF files (tests/build/test_cli_commands.py
says how to give one).
"""

import contextlib
import importlib.util
import io
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tests/build"))
import cli_commands_support as support  # noqa: E402

check = support.load_check()
COMPILER = support.elf_compiler()
HAS_IMAGES = COMPILER is not None and importlib.util.find_spec("elftools") is not None
REQUIRED = os.environ.get("CRUX_REQUIRE_CLI_IMAGES") == "1"

PROJECT = """cmake_minimum_required(VERSION 3.20)
project(image LANGUAGES NONE)
set(ZEPHYR_BINARY_DIR "${{CMAKE_BINARY_DIR}}/zephyr")
set(PYTHON_EXECUTABLE python3)
set(KERNEL_ELF_NAME zephyr.elf)
set(KERNEL_MAP_NAME zephyr.map)
set(CONFIG_CRUX_CLI_TOKENS_MAX 10)
{options}
add_subdirectory(module)
"""
MODULE = f"""include("{ROOT}/components/cli/ports/zephyr/cli_commands.cmake")
include("{ROOT}/framework/cmake/cli_commands.cmake")
"""
SSH_IMAGE = {"CRUX_FRAMEWORK_SSH": "y", "CRUX_SSH_CLI": "y"}
SSH_OPTION = "CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH"
PRODUCT = ["--application-permission", "app.read", "--application-permission", "app.write"]


def read(path):
    return (ROOT / path).read_text()


def arguments_of(modules_max=16, **options):
    """The argument file of the check, from a configure run with these options."""
    options = {"CRUX_FRAMEWORK_CLI_MODULES_MAX": modules_max, **options}
    lines = "\n".join(f"set(CONFIG_{name} {value})" for name, value in options.items())
    with tempfile.TemporaryDirectory() as folder:
        source = pathlib.Path(folder)
        (source / "module").mkdir()
        (source / "CMakeLists.txt").write_text(PROJECT.format(options=lines))
        (source / "module/CMakeLists.txt").write_text(MODULE)
        subprocess.run(["cmake", "-S", folder, "-B", f"{folder}/build"], check=True,
                       capture_output=True, text=True)
        return (source / "build/zephyr/crux_cli_commands.args").read_text().splitlines()


def framework_part(arguments):
    """The arguments after those that every image has."""
    start = arguments.index("--tokens-max") + 2
    return [word for word in arguments[start:] if word != "--ssh"]


def framework_permissions():
    """The permissions that only a platform module may name: every one that the framework publishes, without
    the two of the product's commands."""
    published = re.findall(r'^#define MANAGEMENT_PERMISSION_\w+ "([^"]+)"',
                           read("framework/src/management_policy.h"), flags=re.MULTILINE)
    return [permission for permission in published if permission not in ("app.read", "app.write")]


@unittest.skipUnless(shutil.which("cmake"), "needs cmake")
class Arguments(unittest.TestCase):
    def test_the_check_gets_the_option_for_the_most_modules(self):
        # Two values, so a number in the build file cannot pass.
        for value in (16, 5):
            part = framework_part(arguments_of(modules_max=value))
            self.assertEqual(["--modules-max", str(value)], part[:2])

    def test_the_check_gets_the_two_permissions_of_the_interface(self):
        header = read("framework/include/crux/app_management.h")
        # The header also publishes the permissions of the file areas, which no command may name.
        names = re.findall(r'^#define CRUX_APP_PERMISSION_\w+ "(app\.[^"]+)"', header, flags=re.MULTILINE)
        part = framework_part(arguments_of())
        given = [part[index + 1] for index, word in enumerate(part)
                 if word == "--application-permission"]
        self.assertEqual(sorted(names), sorted(given))
        self.assertEqual(2, len(given))

    def test_product_commands_over_ssh_are_refused_only_while_the_option_is_off(self):
        refused = ["--application-ssh-refused-by", SSH_OPTION]
        off = arguments_of(**SSH_IMAGE)
        self.assertIn("--ssh", off)
        self.assertEqual(refused, framework_part(off)[-2:])
        on = arguments_of(**SSH_IMAGE, CRUX_FRAMEWORK_APP_COMMANDS_SSH="y")
        self.assertIn("--ssh", on)
        self.assertNotIn(refused[0], on)

    def test_the_framework_includes_the_file_with_its_command_line(self):
        text = re.sub(r"^\s*#.*$", "", read("framework/CMakeLists.txt"), flags=re.MULTILINE)
        line = 'include("${crux_framework_root}/framework/cmake/cli_commands.cmake")'
        self.assertEqual(1, text.count(line))
        block = text[text.rindex("\n    if(", 0, text.index(line)):text.index(line)]
        self.assertTrue(block.startswith("\n    if(CONFIG_CRUX_FRAMEWORK_CLI_SERIAL)\n"), block)
        self.assertNotIn("endif()", block)


class Rules(unittest.TestCase):
    """The product rules on plain data."""

    @staticmethod
    def problems(module, permission):
        command = check.Command(name="pump show", summary="s", access=check.ACCESS_PERMISSION,
                                permission=permission, min_args=0, max_args=0,
                                flags=check.CHANNEL_SERIAL, has_handler=True)
        return check.application_problems([check.Module(module, [command])],
                                          ["app.read", "app.write"], True, SSH_OPTION)

    def test_a_framework_permission_is_for_a_platform_module_only(self):
        permissions = framework_permissions()
        self.assertIn("status.read", permissions)
        self.assertIn("access.manage", permissions)
        for permission in permissions:
            self.assertEqual([], self.problems("crux_framework", permission), permission)
            self.assertEqual(1, len(self.problems("pump", permission)), permission)


@unittest.skipUnless(HAS_IMAGES or REQUIRED, "needs pyelftools and a compiler that links ELF files")
class LinkedImages(unittest.TestCase):
    """The framework's real table and record, linked beside a product's module."""

    def setUp(self):
        self.assertTrue(HAS_IMAGES, "CRUX_REQUIRE_CLI_IMAGES=1 needs pyelftools and an ELF compiler")
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.project = support.Project(pathlib.Path(folder.name) / "p", COMPILER)
        self.rules = framework_part(arguments_of(modules_max=2, **SSH_IMAGE))
        includes = [ROOT / "framework/include"]
        for pattern in ("components/*/include", "components/*/ports/zephyr/include"):
            includes += sorted(ROOT.glob(pattern))
        flags = [word for path in includes for word in ("-I", str(path))]
        flags += [f"-DCONFIG_CRUX_FRAMEWORK_{name}=1" for name in
                  ("ACCESS", "CLI_SERIAL", "SUPERVISION", "SUPERVISION_CLI", "REBOOT")]
        flags.append("-DCONFIG_CRUX_FRAMEWORK_APP_STATUS_ITEMS=8")
        self.flags = flags

    def run_check(self, *products, options=()):
        for source in ("supervision_start.c", "supervision_record.c"):
            self.project.compile("framework", ROOT / "framework/compose" / source,
                                 [*self.flags, *(f"-D{option}=1" for option in options)])
        for index, (name, permission, channels) in enumerate(products):
            self.project.module(f"product{index}", self.project.product, name, support.command(
                f"{name} show", f'CRUX_CLI_PERMISSION("{permission}")', flags=channels))
        self.project.image(whole=("framework", *[f"product{index}" for index in range(len(products))]))
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            status = check.main(self.project.arguments("--ssh", "--crux-root", str(ROOT), *self.rules))
        return status, out.getvalue(), err.getvalue()

    def test_the_frameworks_commands_and_a_product_module_are_accepted(self):
        status, out, err = self.run_check(("pump", "app.read", "CRUX_CLI_CHANNEL_SERIAL"))
        self.assertEqual((0, ""), (status, err))
        rows = [line.split("\t") for line in out.splitlines()]
        own = {row[1]: row[3:5] for row in rows if row[0] == "crux_framework"}
        self.assertEqual({"status", "application stop", "application start", "reboot",
                          "recovery clear", "recovery exit", "factory reset"}, set(own))
        self.assertEqual(["access.manage", "serial"], own["factory reset"])
        self.assertEqual(["status.read", "serial"], own["status"])
        self.assertIn(["pump", "pump show"], [row[:2] for row in rows])

    def test_the_fault_command_is_in_an_image_with_its_option_and_serial_only(self):
        status, out, err = self.run_check(options=("CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND",))
        self.assertEqual((0, ""), (status, err))
        rows = [line.split("\t") for line in out.splitlines()]
        own = {row[1]: row[3:5] for row in rows if row[0] == "crux_framework"}
        self.assertEqual(["system.reboot", "serial"], own["test fault"])
        self.assertEqual(own["reboot"], own["test fault"])

    def test_a_product_command_with_a_framework_permission_is_refused(self):
        status, _, err = self.run_check(("pump", "access.manage", "CRUX_CLI_CHANNEL_SERIAL"))
        self.assertEqual(1, status)
        self.assertIn("'pump show' of module pump needs the permission app.read or app.write", err)
        self.assertNotIn("crux_framework", err)

    def test_a_product_command_on_ssh_is_refused_with_the_option_named(self):
        status, _, err = self.run_check(
            ("pump", "app.read", "CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH"))
        self.assertEqual(1, status)
        self.assertIn(f"{SSH_OPTION}=n", err)

    def test_the_frameworks_module_counts_towards_the_most_modules(self):
        status, _, err = self.run_check(("pump", "app.read", "CRUX_CLI_CHANNEL_SERIAL"),
                                        ("valve", "app.read", "CRUX_CLI_CHANNEL_SERIAL"))
        self.assertEqual(1, status)
        self.assertIn("3 modules with commands, and the composition takes at most 2", err)


if __name__ == "__main__":
    unittest.main()
