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
        table = zone.index("const crux_cli_command_t crux_framework_supervision_commands[")
        opening = zone.rindex("\n#ifdef CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI\n", 0, table)
        self.assertNotIn("\n#ifdef CONFIG_CRUX_FRAMEWORK_CLI_SERIAL\n", zone)
        # Every handler lies in the same block, so none is left in the image.
        for handler in ("status_command(", "application_stop_command(", "factory_reset_command("):
            self.assertGreater(zone.index(f"static crux_cli_result_t {handler}"), opening)


    def test_leaving_them_out_leaves_out_their_record(self):
        # The record is the only thing that names the table outside its own file.
        compose = read("framework/compose/CMakeLists.txt")
        block = re.search(r"if\(CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI\)(.*?)\n    ?endif\(\)", compose,
                          flags=re.DOTALL)
        self.assertIsNotNone(block)
        self.assertIn("supervision_record.c", block.group(1))
        self.assertEqual(1, compose.count("supervision_record.c"))


class FaultCommand(unittest.TestCase):
    """The command that causes a fatal error on purpose is for development images only."""

    OPTION = "CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND"

    def test_the_option_is_off_by_default_and_needs_a_development_image(self):
        entry = kconfig_entry("CRUX_FRAMEWORK_FAULT_COMMAND")
        self.assertIn("\tbool ", entry)
        self.assertNotIn("default", entry.split("\thelp\n")[0])
        self.assertIn("\tdepends on CRUX_FRAMEWORK_SUPERVISION_CLI && CRUX_DEVELOPMENT_IMAGE\n", entry)
        self.assertIn("development image", entry.split("\thelp\n")[1])
        for folder in ("framework", "zephyr", "components"):
            for path in (ROOT / folder).rglob("Kconfig*"):
                self.assertNotRegex(path.read_text(), r"(select|imply) CRUX_FRAMEWORK_FAULT_COMMAND")

    def test_the_code_is_compiled_with_the_option_only(self):
        zone = c_code(read("framework/compose/supervision_start.c"))
        guarded = re.findall(rf"#ifdef {self.OPTION}\n(.*?)#endif", zone, flags=re.DOTALL)
        rest = re.sub(rf"#ifdef {self.OPTION}\n.*?#endif", "", zone, flags=re.DOTALL)
        for name in ("test_fault_command", "crux_framework_supv_port_fatal", '"test fault"'):
            with self.subTest(name=name):
                self.assertTrue(any(name in block for block in guarded))
                self.assertNotIn(name, rest)

    def test_only_the_ssh_build_of_the_reference_board_and_scenarios_turn_it_on(self):
        on = {path.relative_to(ROOT).as_posix()
              for folder in ("framework", "samples", "templates", "tests")
              for path in (ROOT / folder).rglob("*.conf") if f"{self.OPTION}=y" in path.read_text()}
        self.assertEqual({"templates/product/app/boards/mimxrt1060_evk_mimxrt1062_qspi_wolf_ssh.conf",
                          "tests/framework/recovery/prj.conf", "tests/framework/ssh/prj.conf"}, on)


class Record(unittest.TestCase):
    def test_the_framework_states_its_table_with_one_record(self):
        record = c_code(read("framework/compose/supervision_record.c"))
        self.assertIn("CRUX_CLI_MODULE(crux_framework, crux_framework_supervision_commands);", record)
        header = c_code(read("framework/compose/supervision_start.h"))
        self.assertRegex(header, r"extern const crux_cli_command_t\s+"
                                 r"crux_framework_supervision_commands\[SUPERVISION_COMMAND_COUNT\];")
        for path in sorted((ROOT / "framework").rglob("*.[ch]")):
            name = path.relative_to(ROOT).as_posix()
            if name not in ("framework/compose/supervision_record.c", "framework/compose/supervision_start.c",
                            "framework/compose/supervision_start.h"):
                self.assertNotIn("crux_framework_supervision_commands", c_code(path.read_text()), name)

    def test_the_record_is_built_into_the_zephyr_library(self):
        # Zephyr links its own libraries whole. The library of the composition zone is a plain one,
        # so the linker would drop an object that nothing refers to, without a word.
        compose = read("framework/compose/CMakeLists.txt")
        self.assertRegex(compose, r"target_sources\(crux_framework PRIVATE\s+"
                                  r'"\$\{CMAKE_CURRENT_LIST_DIR\}/supervision_record\.c"\)')
        self.assertIn("target_link_libraries(crux_framework PRIVATE crux::cli_zephyr)", compose)


class Permissions(unittest.TestCase):
    def test_the_interface_names_both(self):
        header = c_code(read("framework/include/crux/app_management.h"))
        self.assertIn('#define CRUX_APP_PERMISSION_READ "app.read"', header)
        self.assertIn('#define CRUX_APP_PERMISSION_WRITE "app.write"', header)


    def test_both_roles_read_and_the_administrator_writes(self):
        code = c_code(read("framework/src/framework.c"))
        start = code.index("application_grants[] = {")
        table = re.findall(r"\{(MANAGEMENT_PERMISSION_\w+),\s*(CRUX_APP_PERMISSION_\w+)\}",
                           code[start:code.index("};", start)])
        self.assertEqual([("MANAGEMENT_PERMISSION_STATUS_READ", "CRUX_APP_PERMISSION_READ"),
                          ("MANAGEMENT_PERMISSION_ACCESS_MANAGE", "CRUX_APP_PERMISSION_READ"),
                          ("MANAGEMENT_PERMISSION_ACCESS_MANAGE", "CRUX_APP_PERMISSION_WRITE")], table)

    def test_only_an_image_with_an_application_record_gives_them(self):
        config = body(c_code(read("framework/src/framework.c")),
                      "static management_port_config_t management_config(void)")
        self.assertRegex(config, r"if \(crux_framework_cli_port_app_commands\(\)\) \{\s*"
                                 r"add_grants\(&config, application_grants, APPLICATION_GRANTS\);")


class Health(unittest.TestCase):
    def test_a_refused_module_degrades_the_command_line_and_not_the_step(self):
        phase = body(c_code(read("framework/src/framework.c")), "static int phase_command_line(void)")
        self.assertIn("crux_framework_cli_port_modules_refused() ? SERVICE_DEGRADED", phase)
        self.assertIn("return result;", phase)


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
