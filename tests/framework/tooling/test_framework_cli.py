# SPDX-License-Identifier: Apache-2.0
"""Checks of the serial command line of the framework and the base image.

The framework starts the Crux serial console, with its login and first-account setup, through the
composition interface <crux/cli_zephyr.h> in the composition zone (framework/compose/cli_start.c),
behind a port header of the portable core (framework/src/cli_port.h). The service is the Kconfig
symbol CRUX_FRAMEWORK_CLI_SERIAL of framework/Kconfig. The board file of the RT1060-EVKB
names the console's UART with the alias crux-serial0, and the native_sim scenario of the base
image types the first-account setup into an emulated UART.
"""

import pathlib
import re
import sys
import unittest

import ci_map

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts" / "framework"))

import framework_trees  # noqa: E402
SYMBOL = "CRUX_FRAMEWORK_CLI_SERIAL"


def read(path):
    return (ROOT / path).read_text()


def code_of(text):
    """C text without its comments."""
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", " ", text)


def kconfig_entry(name):
    text = read("framework/Kconfig")
    match = re.search(rf"^config {name}\n(.*?)(?=^\S)", text, flags=re.DOTALL | re.MULTILINE)
    assert match, f"framework/Kconfig has no config {name}"
    return match.group(1)


def conf_values(path):
    values = {}
    for line in read(path).splitlines():
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            key, value = line.split("=", 1)
            values[key] = value
    return values


class Kconfig(unittest.TestCase):
    def test_the_service_is_on_by_default_when_crux_offers_the_console(self):
        entry = kconfig_entry(SYMBOL)
        self.assertIn("bool ", entry)
        self.assertIn("default y", entry)
        self.assertRegex(entry, r"depends on .*CRUX_CLI_CONSOLE")
        # Approved behaviour change (gap C7, work package of 22 December 2026): the console logs in
        # against Access, which the framework's Access service starts with or without web
        # management, so the console depends on that service and no longer on web management.
        self.assertRegex(entry, r"depends on .*CRUX_FRAMEWORK_ACCESS")
        self.assertNotRegex(entry, r"depends on .*CRUX_FRAMEWORK_MANAGEMENT")

    def test_the_service_sits_inside_the_framework_menu(self):
        text = read("framework/Kconfig")
        start = text.index("if CRUX_FRAMEWORK\n")
        end = text.index("endif # CRUX_FRAMEWORK")
        self.assertIn(f"config {SYMBOL}\n", text[start:end])

    def test_no_service_excludes_another(self):
        code = "\n".join(line for line in read("framework/Kconfig").splitlines()
                         if not line.strip().startswith("#"))
        self.assertNotRegex(code, r"depends on [^\n]*!CRUX_FRAMEWORK")


class PortAndZone(unittest.TestCase):
    def test_the_port_header_is_plain_c(self):
        code = code_of(read("framework/src/cli_port.h"))
        includes = re.findall(r"#\s*include\s*[<\"]([^>\"]+)[>\"]", code)
        for name in includes:
            self.assertFalse(name.startswith(("zephyr/", "crux/")), name)
        self.assertIn("crux_framework_cli_port_start(", code)
        self.assertIn("setup_role", code)

    def test_the_zone_starts_the_registry_and_then_the_console(self):
        code = code_of(read("framework/compose/cli_start.c"))
        self.assertIn("#include <crux/cli_zephyr.h>", code)
        self.assertIn('#include "../src/cli_port.h"', code)
        self.assertLess(code.index("crux_cli_set_guard("), code.index("crux_cli_init("))
        self.assertLess(code.index("crux_cli_init("), code.index("crux_cli_serial_start("))
        self.assertNotIn("crux_access_provision", code)
        self.assertNotRegex(code, r"#\s*include\s*<zephyr/")

    def test_only_the_zone_links_the_console_composition_target(self):
        compose = read("framework/compose/CMakeLists.txt")
        block = re.search(rf"if\(CONFIG_{SYMBOL}\)(.*?)endif\(\)", compose, flags=re.DOTALL)
        self.assertIsNotNone(block, "framework/compose/CMakeLists.txt builds cli_start.c under the symbol")
        self.assertIn("cli_start.c", block.group(1))
        self.assertIn("crux::cli_zephyr", block.group(1))
        # The framework's own paths (framework_trees.py); Crux's components and tests use the target.
        trees = [ROOT / t for t in framework_trees.TREES if (ROOT / t).is_dir()]
        for path in sorted(p for tree in trees for pattern in ("CMakeLists.txt", "*.cmake")
                           for p in tree.rglob(pattern)):
            relative = path.relative_to(ROOT).as_posix()
            if relative.startswith(("build/", "framework/compose/")):
                continue
            # Approved behaviour change (module commands, specification section 3.2): a product
            # module states its command record with CRUX_CLI_MODULE() of <crux/cli_zephyr.h>, so
            # the commands scenario links the target for its record. No source of it starts a console.
            if relative == "tests/framework/application/CMakeLists.txt":
                for source in sorted((path.parent / "src").glob("*.[ch]")):
                    code = code_of(source.read_text())
                    self.assertNotIn("crux_cli_serial_start", code, source.name)
                    self.assertEqual(source.name == "pump_record.c", "crux/cli_zephyr.h" in code, source.name)
                continue
            with self.subTest(path=relative):
                self.assertNotIn("crux::cli_zephyr", path.read_text())

    def test_the_start_function_runs_the_command_line_after_web_management(self):
        code = code_of(read("framework/src/framework.c"))
        self.assertIn(f"#ifdef CONFIG_{SYMBOL}", code)
        self.assertIn('#include "cli_port.h"', code)
        table = code[code.index("static const startup_step_t steps[]"):]
        table = table[:table.index("\n};")]
        # The table as an image with web management builds it: without web management the services
        # step is named "device services" (#elif branch, test_framework_access.py).
        table = re.sub(r"#elif defined\(CONFIG_CRUX_FRAMEWORK_ACCESS\).*?(?=#endif)", "", table,
                       flags=re.DOTALL)
        names = re.findall(r'\{\{"([^"]+)",', table)
        # Health supervision adds the supervisor (step 2) after the clock and the application step
        # (step 12) at the end; the command line stays after web management. Changed with the
        # application interface (specification section 4.1): the management step is split around the
        # application's init (step 5), and the start prerequisites (step 11) come before step 12.
        # SSH, in an image on the Wolf profile, comes right after the command line, whose registry
        # it needs (test_framework_ssh.py). The file area, in an image whose SSH step does not start
        # it, comes before the command line, whose commands may use it (test_framework_file_area.py).
        # The check of the reset record and the reset input, in an image that has them, come before the
        # volume is mounted (test_framework_reset_input.py).
        self.assertEqual(["clock", "supervisor", "reset record", "reset input", "storage access",
                          "app init", "web management",
                          "file area", "command line", "ssh", "time synchronisation", "start prerequisites",
                          "application"],
                         names)

    def test_the_first_account_gets_the_role_that_manages_accounts(self):
        code = code_of(read("framework/src/framework.c"))
        self.assertIn("MANAGEMENT_ROLE_ADMINISTRATOR", code)

    def test_the_command_line_needs_the_management_services_to_have_started(self):
        # Access and the configuration and status services are started before the command line; the
        # console must not start without them. A refused TLS certificate leaves them started and
        # turns only web management off (specification section 4.1), so the console still starts.
        code = code_of(read("framework/src/framework.c"))
        phase = code[code.index("static int phase_command_line"):]
        phase = phase[:phase.index("\n}\n")]
        self.assertIn("management_services_started", phase)
        management = code[code.index("static int phase_management"):]
        management = management[:management.index("\n}\n")]
        self.assertIn("MANAGEMENT_PORT_ERR_TLS_CERTIFICATE", management)


class BaseImage(unittest.TestCase):
    def test_the_fragment_turns_on_the_console(self):
        values = conf_values("tests/framework/fixture/image/conf/base.conf")
        for key in ("CONFIG_CRUX_SERIAL", "CONFIG_CRUX_CLI", "CONFIG_CRUX_CLI_CONSOLE"):
            self.assertEqual("y", values.get(key), key)
        self.assertEqual("n", values.get("CONFIG_SHELL"))

    def test_the_console_runs_in_the_device_management_band(self):
        for path in ("tests/framework/fixture/image/conf/base.conf", "tests/framework/base/prj.conf"):
            with self.subTest(path=path):
                priority = int(conf_values(path)["CONFIG_CRUX_CLI_CONSOLE_PRIORITY"])
                self.assertTrue(11 <= priority <= 13, priority)

    def test_the_board_file_names_the_console_uart(self):
        text = code_of(read("tests/framework/fixture/image/boards/mimxrt1060_evk_mimxrt1062_qspi.overlay"))
        self.assertRegex(text, r"crux-serial0\s*=\s*&lpuart3\s*;")
        self.assertRegex(text, r"&lpuart3\s*\{[^}]*status\s*=\s*\"okay\"")
        # Logging keeps LPUART1, so the console and the log never share a UART.
        self.assertRegex(text, r"uarts\s*=\s*<&lpuart1>")
        self.assertNotRegex(text, r"crux-serial0\s*=\s*&lpuart1\b")

    def test_no_other_board_file_or_fragment_names_the_alias(self):
        for path in sorted((ROOT / "tests" / "framework" / "fixture" / "image").rglob("*")):
            if path.suffix not in (".overlay", ".conf") or path.name == "mimxrt1060_evk_mimxrt1062_qspi.overlay":
                continue
            code = "\n".join(line.split("#", 1)[0] if path.suffix == ".conf" else line
                             for line in path.read_text().splitlines())
            if path.suffix == ".overlay":
                code = code_of(code)
            with self.subTest(path=path.relative_to(ROOT).as_posix()):
                self.assertNotIn("crux-serial0", code)

    @ci_map.needs_tomllib
    def test_ci_checks_what_the_base_build_resolved(self):
        config = ci_map.run("base-config")
        for option in (f"CONFIG_{SYMBOL}=y", "CONFIG_CRUX_CLI_CONSOLE=y", "CONFIG_CRUX_SERIAL=y"):
            self.assertIn(option, config)
        self.assertIn("crux-serial0", config)
        symbols = ci_map.run("base-symbols")
        for symbol in ("crux_framework_cli_port_start", "crux_cli_serial_start", "crux_cli_init"):
            self.assertIn(symbol, symbols)
        self.assertIn(f"CONFIG_{SYMBOL}=y", ci_map.job_env("framework-budget-base")["REQUIRE"])


class ContributingTable(unittest.TestCase):
    def test_the_boundary_table_names_every_composition_interface(self):
        import sys
        sys.path.insert(0, str(ROOT / "scripts" / "framework"))
        import check_boundary

        text = read("docs/framework/contributing.md")
        rows = {line.split("|")[1].strip(): line for line in text.splitlines()
                if line.startswith(("| `tests/framework/fixture/image/", "| `framework/"))}
        for name in sorted(check_boundary.COMPOSITION_CRUX_HEADERS):
            with self.subTest(header=name):
                for tree in ("`tests/framework/fixture/image/src` (`main()` of `base` and `minimal`)",
                             "`framework/compose/` (the composition zone of the module)"):
                    self.assertIn(f"`<{name}>`", rows[tree], tree)


class NativeSimScenario(unittest.TestCase):
    SCENARIO = "tests/framework/base"

    def test_the_scenario_turns_on_the_console(self):
        values = conf_values(f"{self.SCENARIO}/prj.conf")
        for key in ("CONFIG_CRUX_SERIAL", "CONFIG_CRUX_CLI", "CONFIG_CRUX_CLI_CONSOLE",
                    "CONFIG_UART_INTERRUPT_DRIVEN", "CONFIG_UART_USE_RUNTIME_CONFIGURE"):
            self.assertEqual("y", values.get(key), key)

    def test_the_console_has_its_own_emulated_uart(self):
        text = code_of(read(f"{self.SCENARIO}/app.overlay"))
        self.assertRegex(text, r"crux-serial0\s*=\s*&serial_test\s*;")
        self.assertRegex(text, r"serial_test:\s*serial-test\s*\{[^}]*zephyr,uart-emul")
        self.assertRegex(text, r"uarts\s*=\s*<&logging_test>")

    def test_the_scenario_types_the_first_account_setup(self):
        code = code_of(read(f"{self.SCENARIO}/src/test_base.c"))
        for text in ('"!setup"', '"account created"', '"setup not available"', '"login failed"',
                     '"logout"', "startup done phases=7 failed=0", "phase command line ok"):
            self.assertIn(text, code)

    # Crux's built-in commands at the pin (components/cli/src/cli_commands.c): every registry holds
    # them. The scenario's help case checks the full list against the registry at run time.
    CRUX_BUILTIN_COMMANDS = (
        "help",
        "logout",
        "passwd",
        "account list",
        "account create",
        "account remove",
        "account role",
        "account password",
        "account key",
    )
    # Crux permission names at the pin: crux/reboot.h, crux/management_status.h and crux/access.h.
    CRUX_PERMISSIONS = {
        "CRUX_REBOOT_PERMISSION": "system.reboot",
        "CRUX_MGMT_STATUS_PERMISSION_READ": "status.read",
        "CRUX_ACCESS_PERMISSION_MANAGE": "access.manage",
    }

    def scenario_commands(self):
        code = code_of(read(f"{self.SCENARIO}/src/test_base.c"))
        block = re.search(r"serial_commands\[\]\s*=\s*\{(.*?)\};", code, flags=re.DOTALL)
        self.assertIsNotNone(block, "test_base.c has no list serial_commands")
        return re.findall(r'"([^"]+)"', block.group(1))

    # Commands that the base image does not have, because it keeps no log files and no crash records, and
    # the scenario that types them.
    NOT_IN_THE_BASE_IMAGE = {
        "framework/src/log_file_commands.c": "tests/framework/log_file/src/test_log_file.c",
        "framework/src/crash_commands.c": "tests/framework/crash_files/src/test_crash_files.c",
    }
    # The command of a development image. The scenario recovery types it, first without a login.
    FAULT_COMMAND = "test fault"

    def base_command_entries(self):
        return [entry for entry in self.framework_command_entries()
                if entry[2] not in self.NOT_IN_THE_BASE_IMAGE and entry[0] != self.FAULT_COMMAND]

    def test_the_fault_command_is_not_in_the_base_image_and_is_typed_in_its_scenario(self):
        self.assertIn(self.FAULT_COMMAND, [name for name, _, _ in self.framework_command_entries()])
        self.assertNotIn("CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND", read(f"{self.SCENARIO}/prj.conf"))
        code = code_of(read("tests/framework/recovery/src/test_recovery.c"))
        typed = code.index(f'scenario_console_type("{self.FAULT_COMMAND}")')
        refused = code.index('expect("login failed")')
        self.assertLess(typed, refused, "the scenario first types the command without a login")
        self.assertEqual(2, code.count(f'scenario_console_type("{self.FAULT_COMMAND}")'))

    def test_the_commands_outside_the_base_image_are_typed_in_their_scenario(self):
        names = {name: path for name, _, path in self.framework_command_entries()
                 if path in self.NOT_IN_THE_BASE_IMAGE}
        self.assertEqual({"log status", "log file", "crash list", "crash clear"}, set(names))
        for name, path in names.items():
            self.assertRegex(code_of(read(self.NOT_IN_THE_BASE_IMAGE[path])), rf'"{name}[ "]')

    def framework_command_entries(self):
        """(name, access, path) of every CRUX_CLI_COMMAND in the framework's sources."""
        entries = []
        # The summary: a string literal, which more literals and macros may continue.
        summary = r'"(?:[^"\\]|\\.)*"(?:\s*(?:"(?:[^"\\]|\\.)*"|[A-Z_]+))*'
        for path in sorted((ROOT / "framework").rglob("*.c")):
            code = code_of(path.read_text())
            for match in re.finditer(r'CRUX_CLI_COMMAND\(\s*"([^"]+)"\s*,\s*' + summary + r'\s*,\s*'
                                     r"([A-Z_]+(?:\(\s*[A-Z_]+\s*\))?)", code):
                entries.append((match.group(1), match.group(2), path.relative_to(ROOT).as_posix()))
        return entries

    def test_the_framework_has_command_tables(self):
        names = [name for name, _, _ in self.framework_command_entries()]
        self.assertIn("factory reset", names)
        self.assertIn("status", names)

    def test_the_scenario_types_every_registered_command_at_the_login_prompt(self):
        # Criteria 29 and 34 (serial part): the list that the scenario types without a login holds
        # every command of the image's framework tables and Crux's built-in commands, each once.
        listed = self.scenario_commands()
        self.assertEqual(len(listed), len(set(listed)), listed)
        expected = set(self.CRUX_BUILTIN_COMMANDS)
        expected.update(name for name, _, _ in self.base_command_entries())
        self.assertEqual(expected, set(listed))

    def test_the_administrator_holds_every_permission_a_framework_command_names(self):
        # The scenario binds its list to the registry through the administrator's help, which shows
        # only the commands that the session may run; so the administrator must hold each permission.
        header = read("framework/src/management_policy.h")
        names = dict(re.findall(r'#define (MANAGEMENT_PERMISSION_[A-Z_]+) "([^"]+)"', header))
        names.update(self.CRUX_PERMISSIONS)
        policy = code_of(read("framework/src/management_policy.c"))
        block = re.search(r"administrator_permissions\[\]\s*=\s*\{(.*?)\};", policy, flags=re.DOTALL)
        self.assertIsNotNone(block)
        held = {names[symbol] for symbol in re.findall(r"[A-Z_]+", block.group(1))}
        for name, access, path in self.framework_command_entries():
            with self.subTest(command=name, path=path):
                if access == "CRUX_CLI_SESSION_ONLY":
                    continue
                symbol = re.fullmatch(r"CRUX_CLI_PERMISSION\(\s*([A-Z_]+)\s*\)", access)
                self.assertIsNotNone(symbol, f"unknown access of {name}: {access}")
                self.assertIn(symbol.group(1), names, f"permission symbol of {name} not mapped here")
                self.assertIn(names[symbol.group(1)], held)

    def reader_permissions(self):
        """What the reader role of the scenarios holds (tests/framework/common/reader_role.c)."""
        code = code_of(read("tests/framework/common/reader_role.c"))
        block = re.search(r"reader_permissions\[\]\s*=\s*\{(.*?)\};", code, flags=re.DOTALL)
        self.assertIsNotNone(block)
        return set(re.findall(r'"([^"]+)"', block.group(1)))

    def test_the_reader_role_holds_exactly_the_five_reading_permissions(self):
        self.assertEqual({"status.read", "file.read", "app.read", "network.read", "update.read"},
                         NativeSimScenario.reader_permissions(self))

    def test_the_reader_list_is_what_the_reader_role_may_run(self):
        # Criterion 34 (permission part): the reader's expected help is Crux's session-only built-in
        # commands and every framework command whose permission the reader role holds; the
        # scenario types every other command of the full list in the reader's session.
        code = code_of(read(f"{self.SCENARIO}/src/test_base.c"))
        block = re.search(r"reader_commands\[\]\s*=\s*\{(.*?)\};", code, flags=re.DOTALL)
        self.assertIsNotNone(block)
        listed = re.findall(r'"([^"]+)"', block.group(1))
        held = self.reader_permissions()
        header = read("framework/src/management_policy.h")
        names = dict(re.findall(r'#define (MANAGEMENT_PERMISSION_[A-Z_]+) "([^"]+)"', header))
        names.update(self.CRUX_PERMISSIONS)
        expected = {"help", "logout", "passwd"}  # CRUX_CLI_SESSION_ONLY at the pin
        for name, access, _ in self.base_command_entries():
            symbol = re.fullmatch(r"CRUX_CLI_PERMISSION\(\s*([A-Z_]+)\s*\)", access)
            if access == "CRUX_CLI_SESSION_ONLY" or (symbol and names[symbol.group(1)] in held):
                expected.add(name)
        self.assertEqual(len(listed), len(set(listed)), listed)
        self.assertEqual(expected, set(listed))
        self.assertTrue(set(listed) < set(self.scenario_commands()))
        self.assertIn('READER_ROLE "reader"', read(f"{self.SCENARIO}/src/test_base.c"))

    def test_the_scenario_refuses_the_permission_route_to_the_reader(self):
        # Criterion 34 (permission part, web): the one route of the image whose access class names a
        # permission is the configuration save (framework/management/reviewed-routes.txt).
        self.assertIn("The save route of the configuration service carries config.save",
                      read("framework/management/reviewed-routes.txt"))
        code = code_of(read(f"{self.SCENARIO}/src/test_base.c"))
        self.assertIn('https_request("POST", "/api/v1/config/save"', code)
        self.assertIn('"permission_denied"', code)
        self.assertIn('target_include_directories(app PRIVATE "${ZEPHYR_CRUX_MODULE_DIR}/components/access/adapter")',
                      read(f"{self.SCENARIO}/CMakeLists.txt"))

    def test_the_scenario_checks_refusal_before_and_after_the_first_account(self):
        code = code_of(read(f"{self.SCENARIO}/src/test_base.c"))
        cases = re.findall(r"^ZTEST\(base, (\w+)\)", code, flags=re.MULTILINE)
        before = cases.index("test_05b_no_command_runs_without_a_login_before_the_first_account")
        setup = cases.index("test_06_setup_creates_the_first_account")
        after = cases.index("test_14_no_command_runs_without_a_login_after_the_first_account")
        self.assertLess(before, setup)
        self.assertLess(setup, after)
        # ztest runs the cases in the order of their names.
        self.assertEqual(sorted(cases), cases)
        self.assertEqual(3, code.count("every_command_refused_without_login("))
        for text in ("snapshot_volume(", "zassert_str_equal(volume_before, volume_after",
                     '"by an operator"', '"login failed"', '"try again in "'):
            self.assertIn(text, code)

    def test_the_scenario_logs_in_over_https(self):
        # Criterion 26: the base image answers an HTTPS login through web management.
        code = code_of(read(f"{self.SCENARIO}/src/test_base.c"))
        self.assertIn("https_login(FIRST_USER, FIRST_PASSWORD", code)
        cmake = read(f"{self.SCENARIO}/CMakeLists.txt")
        self.assertRegex(cmake, r"target_sources\(app PRIVATE src/test_base\.c \.\./common/https\.c\)")

    @ci_map.needs_tomllib
    def test_ci_counts_every_case_of_the_scenario(self):
        code = code_of(read(f"{self.SCENARIO}/src/test_base.c"))
        cases = len(re.findall(r"^ZTEST\(base,", code, flags=re.MULTILINE))
        self.assertIn(f"assert len(statuses) == {cases}, statuses", ci_map.run("base-native-sim-report"))


class ApplicationScenarioPermission(unittest.TestCase):
    """Criterion 34, permission part: a permission that a session-class route checks inside its
    handler. PUT /api/v1/config/{name} is session-class (framework/management/reviewed-routes.txt);
    the configuration service then checks the write permission of the parameter, and the route
    answers 403 permission_denied for a parameter that the session may read and not write (Crux
    components/web/management/web_management_routes.c, on_config_put, at the pin)."""

    SCENARIO = "tests/framework/application"
    SAID = "read-only account: parameter update refused, value unchanged"

    def test_the_route_is_session_class(self):
        self.assertIn("session PUT /api/v1/config/{name}",
                      read("framework/management/reviewed-routes.txt").splitlines())

    def test_the_reader_may_read_and_not_write_the_fixture_parameter(self):
        fixture = code_of(read("tests/framework/fixture/fixture.c"))
        self.assertRegex(fixture, r"\{&period,\s*CRUX_MGMT_STATUS_PERMISSION_READ,\s*"
                                  r"CRUX_CONFIG_SERVICE_PERMISSION_SAVE,\s*false,")
        held = NativeSimScenario.reader_permissions(self)
        self.assertIn("status.read", held)
        self.assertNotIn("config.save", held)

    def test_the_scenario_sends_the_update_as_the_reader_and_checks_the_refusal(self):
        code = code_of(read(f"{self.SCENARIO}/src/test_application.c"))
        self.assertIn('https_login(READER, READER_PASSWORD', code)
        self.assertIn('https_request("PUT", "/api/v1/config/fixture.period"', code)
        # The session's Origin and XSRF token, so a 403 is the permission's and not the CSRF check's.
        # Read from the raw text: the comment filter also cuts a string at "https://".
        raw = read(f"{self.SCENARIO}/src/test_application.c")
        self.assertIn('"%sOrigin: https://" HTTPS_HOST "\\r\\nX-XSRF-TOKEN: %s\\r\\n"', raw)
        self.assertIn("Content-Type: application/json", raw)
        self.assertIn('status != 403 || strstr(response, "\\"permission_denied\\"") == NULL', code)
        # The value read back afterwards is the default of the fixture.
        self.assertIn('"\\"value\\":100}"', code)
        self.assertIn(f'say("{self.SAID}")', code)

    def test_the_harness_expects_the_refusal_after_the_read_only_stop(self):
        lines = read(f"{self.SCENARIO}/testcase.yaml")
        stop = lines.index("read-only account: application stop refused, application running")
        update = lines.index(self.SAID)
        operator_stop = lines.index("stop reason=operator")
        self.assertLess(stop, update)
        self.assertLess(update, operator_stop)


if __name__ == "__main__":
    unittest.main()
