# SPDX-License-Identifier: Apache-2.0
"""Checks of the commands that a product's modules add to the framework's command line.

The decision whether such a command may run is portable C with host tests
(tests/framework/host/test_app_commands.c and test_app_contract.c). The parts that need Zephyr are
read here as text: the options of framework/Kconfig, the two permission names, where the framework
grants them, and where the supervisor marks a latched fault.
"""

import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]


def read(path):
    return (ROOT / path).read_text()


def c_code(text):
    """C text without its comments."""
    return re.sub(r"/\*.*?\*/", " ", text, flags=re.DOTALL)


def body(code, signature):
    """The body of a function, from its signature to the closing brace in column 0."""
    rest = code[code.index(signature):]
    return rest[:rest.index("\n}\n")]


def kconfig_entry(name):
    match = re.search(rf"^config {name}\n(.*?)(?=^\S)", read("framework/Kconfig"),
                      flags=re.DOTALL | re.MULTILINE)
    assert match, f"framework/Kconfig has no config {name}"
    return match.group(1)


class Kconfig(unittest.TestCase):
    def test_the_most_modules_are_sixteen_by_default(self):
        entry = kconfig_entry("CRUX_FRAMEWORK_CLI_MODULES_MAX")
        self.assertIn("\tint ", entry)
        self.assertIn("\tdefault 16\n", entry)
        self.assertIn("\tdepends on CRUX_FRAMEWORK_CLI_SERIAL\n", entry)

    def test_product_commands_over_ssh_are_off_by_default(self):
        entry = kconfig_entry("CRUX_FRAMEWORK_APP_COMMANDS_SSH")
        self.assertIn("\tbool ", entry)
        self.assertNotIn("default y", entry)

    def test_the_frameworks_own_commands_can_be_left_out(self):
        entry = kconfig_entry("CRUX_FRAMEWORK_SUPERVISION_CLI")
        self.assertIn("\tbool ", entry)
        self.assertIn("\tdefault y\n", entry)
        self.assertIn("\tdepends on CRUX_FRAMEWORK_SUPERVISION && CRUX_FRAMEWORK_CLI_SERIAL\n", entry)


    def test_leaving_them_out_leaves_out_their_table(self):
        zone = c_code(read("framework/compose/supervision_start.c"))
        table = zone.index("static const crux_cli_command_t commands[]")
        opening = zone.rindex("\n#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI\n", 0, table)
        self.assertNotIn("\n#ifdef CONFIG_CRUX_FRAMEWORK_CLI_SERIAL\n", zone)
        # Every handler lies in the same block, so none is left in the image.
        for handler in ("status_command(", "application_stop_command(", "factory_reset_command("):
            self.assertGreater(zone.index(f"static crux_cli_result_t {handler}"), opening)


class Permissions(unittest.TestCase):
    def test_the_interface_names_both(self):
        header = c_code(read("framework/include/crux/app_management.h"))
        self.assertIn('#define CRUX_APP_PERMISSION_READ "app.read"', header)
        self.assertIn('#define CRUX_APP_PERMISSION_WRITE "app.write"', header)


class Fault(unittest.TestCase):
    def test_the_supervisor_marks_the_fault_before_anything_else(self):
        latched = body(c_code(read("framework/src/framework.c")),
                       "static void supervisor_latched(void)\n{")
        first = latched[latched.index("{") + 1:].strip()
        self.assertTrue(first.startswith("crux_framework_contract_latch_fault(&fw.app);"), first)


class Guard(unittest.TestCase):
    def test_the_decision_gets_the_contract_and_the_safe_mode_of_the_boot(self):
        allowed = body(c_code(read("framework/src/framework.c")),
                       "bool crux_framework_control_app_command(app_command_access_t access)")
        self.assertRegex(allowed, r"crux_framework_contract_conditions\(\s*"
                                  r"&fw\.app, atomic_load\(&fw\.safe_mode\)\)")
        self.assertRegex(allowed, r"return crux_framework_app_command_allowed\(access, &\w+\);")


if __name__ == "__main__":
    unittest.main()
