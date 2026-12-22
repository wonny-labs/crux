# SPDX-License-Identifier: Apache-2.0
"""Checks of the framework's start of SSH, with the command line over SSH and SFTP.

The framework symbol CRUX_FRAMEWORK_SSH of framework/Kconfig starts the Crux SSH server through the
composition interface <crux/ssh_zephyr.h>, after the serial command line, and with SFTP the Crux
File service with one area on its own root. Crux's CONFIG_CRUX_SSH needs wolfSSH, so only the Wolf
profile can carry it. The native_sim scenario tests/framework/ssh shows a login, a command and an
SFTP transfer with OpenSSH; it runs on Linux only.
"""

import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
SCENARIO = "tests/framework/ssh"


def read(path):
    return (ROOT / path).read_text()


def c_code(text):
    """C text without its comments."""
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", " ", text)


def cmake_code(text):
    """CMake text without its line comments."""
    return re.sub(r"#[^\n]*", " ", text)


def kconfig_entry(name):
    text = read("framework/Kconfig")
    match = re.search(rf"^config {name}\n(.*?)(?=^\S)", text, flags=re.DOTALL | re.MULTILINE)
    assert match, f"framework/Kconfig has no config {name}"
    return match.group(1)


def depends(entry):
    return " ".join(re.findall(r"^\s*depends on (.*)$", entry, flags=re.MULTILINE))


def conf_values(path):
    values = {}
    for line in read(path).splitlines():
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            key, value = line.split("=", 1)
            values[key] = value
    return values


def function_body(code, signature):
    body = code[code.index(signature):]
    return body[:body.index("\n}\n")]


def guarded(code, position, symbol):
    """True when the text at position lies inside an #if block that names symbol."""
    opening = max(code.rfind(f"#ifdef {symbol}", 0, position),
                  code.rfind(f"defined({symbol})", 0, position))
    return opening > code.rfind("#endif", 0, position)


class Kconfig(unittest.TestCase):
    def test_ssh_is_a_service_on_by_default_when_its_crux_symbols_are_on(self):
        entry = kconfig_entry("CRUX_FRAMEWORK_SSH")
        self.assertIn("bool ", entry)
        self.assertIn("default y", entry)
        needed = depends(entry)
        self.assertRegex(needed, r"\bCRUX_FRAMEWORK_ACCESS\b")
        self.assertRegex(needed, r"\bCRUX_SSH\b")

    def test_the_command_line_over_ssh_needs_the_serial_registry(self):
        needed = depends(kconfig_entry("CRUX_FRAMEWORK_SSH"))
        self.assertIn("CRUX_FRAMEWORK_CLI_SERIAL || !CRUX_SSH_CLI", needed)

    def test_sftp_needs_the_file_service(self):
        needed = depends(kconfig_entry("CRUX_FRAMEWORK_SSH"))
        self.assertIn("CRUX_FILE_SERVICE || !CRUX_SSH_SFTP", needed)

    def test_ssh_needs_nothing_of_tls_or_the_web(self):
        needed = depends(kconfig_entry("CRUX_FRAMEWORK_SSH"))
        for symbol in ("CRUX_FRAMEWORK_MANAGEMENT", "CRUX_TLS_CERTIFICATE", "CRUX_WEB", "MBEDTLS",
                       "TLS_CREDENTIALS"):
            self.assertNotRegex(needed, rf"\b{symbol}\b", symbol)

    def test_the_step_deadline_and_the_area_limits_are_options(self):
        deadline = kconfig_entry("CRUX_FRAMEWORK_DEADLINE_SSH_MS")
        self.assertIn("default 60000", deadline)
        self.assertRegex(depends(deadline), r"\bCRUX_FRAMEWORK_SSH\b")
        for name, default in (("CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES", "4194304"),
                              ("CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES", "2097152"),
                              ("CRUX_FRAMEWORK_SFTP_MAX_ENTRIES", "16")):
            entry = kconfig_entry(name)
            self.assertIn(f"default {default}", entry, name)
            needed = depends(entry)
            self.assertRegex(needed, r"\bCRUX_FRAMEWORK_SSH\b", name)
            self.assertRegex(needed, r"\bCRUX_SSH_SFTP\b", name)


class Zone(unittest.TestCase):
    def test_the_zone_builds_the_ssh_start_under_its_symbol_and_links_the_interface_once(self):
        compose = cmake_code(read("framework/compose/CMakeLists.txt"))
        block = re.search(r"if\(CONFIG_CRUX_FRAMEWORK_SSH\)(.*?)\nendif\(\)", compose, re.DOTALL)
        self.assertIsNotNone(block)
        self.assertIn("ssh_start.c", block.group(1))
        self.assertIn("crux::ssh_zephyr", block.group(1))
        self.assertIn("crux::file_service", block.group(1))
        self.assertEqual(1, compose.count("crux::ssh_zephyr"))
        self.assertEqual(1, compose.count("ssh_start.c"))

    def test_the_start_uses_only_the_composition_interface_and_public_headers(self):
        code = c_code(read("framework/compose/ssh_start.c"))
        includes = re.findall(r"#\s*include\s*([<\"][^>\"]+[>\"])", code)
        self.assertIn("<crux/ssh_zephyr.h>", includes)
        for name in includes:
            self.assertNotRegex(name, r"wolf|zephyr/|crux_ssh_|crux/web|tls", name)

    def test_sftp_starts_the_file_service_before_the_server(self):
        code = c_code(read("framework/compose/ssh_start.c"))
        start = function_body(code, "ssh_port_status_t crux_framework_ssh_port_start(")
        files = start.index("crux_file_service_start(")
        self.assertLess(files, start.index("crux_ssh_start()"))
        self.assertTrue(guarded(start, files, "CONFIG_CRUX_SSH_SFTP"))

    def test_the_area_is_on_its_own_root_and_the_store_roots_are_reserved(self):
        code = c_code(read("framework/compose/ssh_start.c"))
        self.assertIn("STORAGE_PORT_FILES_ROOT", code)
        self.assertIn("STORAGE_PORT_STORE_ROOT_A", code)
        self.assertIn("STORAGE_PORT_STORE_ROOT_B", code)
        self.assertIn("SSH_PORT_PERMISSION_FILE_READ", code)
        self.assertIn("SSH_PORT_PERMISSION_FILE_WRITE", code)
        for symbol in ("CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES",
                       "CONFIG_CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES",
                       "CONFIG_CRUX_FRAMEWORK_SFTP_MAX_ENTRIES"):
            self.assertIn(symbol, code)
        self.assertIn("no_credential_store = false", code)

    def test_the_start_logs_the_public_fingerprint_and_never_stops_on_success(self):
        code = c_code(read("framework/compose/ssh_start.c"))
        self.assertIn("crux_ssh_host_key_fingerprint(", code)
        self.assertNotIn("crux_ssh_stop(", code)

    def test_the_files_root_is_bound_in_the_core_part_with_sftp_only(self):
        header = c_code(read("framework/src/storage_port.h"))
        self.assertRegex(header, r"#define STORAGE_PORT_FILES_ROOT 4\b")
        self.assertIn("crux_framework_storage_port_files_bind(void)", header)
        core = function_body(c_code(read("framework/compose/access_start.c")),
                             "management_port_status_t crux_framework_mgmt_port_core_start(")
        bind = core.index("crux_framework_storage_port_files_bind()")
        self.assertGreater(bind, core.index("crux_framework_storage_port_store_bind()"))
        self.assertLess(bind, core.index("crux_credential_start("))
        # The Access part names no framework symbol but web management (test_management.py): the
        # framework says through the port whether the image serves SFTP.
        self.assertIn("sftp_area && crux_framework_storage_port_files_bind()", core)

    def test_a_factory_reset_removes_the_transferred_files_before_the_account_erase(self):
        reset = function_body(c_code(read("framework/compose/access_start.c")),
                              "management_port_status_t crux_framework_mgmt_port_factory_reset(")
        files = reset.index("remove_root_files(STORAGE_PORT_FILES_ROOT)")
        self.assertLess(files, reset.index("crux_credential_erase_accounts()"))
        self.assertIn("sftp_area && !remove_root_files(STORAGE_PORT_FILES_ROOT)", reset)


class Policy(unittest.TestCase):
    """The portable policy names only the permissions every image checks (test_management.py); the
    file permissions belong to the SSH port and are added to the roles in an image with SFTP."""

    def test_the_file_permissions_have_their_names_in_the_ssh_port(self):
        header = read("framework/src/ssh_port.h")
        self.assertIn('#define SSH_PORT_PERMISSION_FILE_READ "file.read"', header)
        self.assertIn('#define SSH_PORT_PERMISSION_FILE_WRITE "file.write"', header)
        self.assertNotIn("file.", c_code(read("framework/src/management_policy.c")))

    def test_the_framework_says_through_the_port_that_the_image_serves_sftp(self):
        self.assertRegex(c_code(read("framework/src/management_port.h")), r"\bbool sftp_area;")
        code = c_code(read("framework/src/framework.c"))
        position = code.index("config.sftp_area = true;")
        self.assertTrue(guarded(code, position, "CONFIG_CRUX_SSH_SFTP"))

    def test_the_administrator_writes_and_the_read_only_role_reads(self):
        code = c_code(read("framework/compose/access_start.c"))
        add = function_body(code, "static size_t add_file_permissions(")
        # The rule reads the role's permissions through the plain-C policy (host test
        # a_role_manages_when_it_holds_the_access_manage_permission), not its name.
        self.assertIn("crux_framework_mgmt_role_manages(role)", add)
        self.assertRegex(add, r"manages \? 2u : 1u")
        self.assertLess(add.index("SSH_PORT_PERMISSION_FILE_READ"),
                        add.index("SSH_PORT_PERMISSION_FILE_WRITE"))
        self.assertNotIn("strcmp(", code)
        copy = function_body(code, "static bool copy_policy(")
        self.assertIn("if (sftp_area)", copy)
        core = function_body(code, "management_port_status_t crux_framework_mgmt_port_core_start(")
        self.assertLess(core.index("copy_policy(config->policy, sftp_area)"),
                        core.index("crux_access_init("))


class Start(unittest.TestCase):
    def table(self):
        code = c_code(read("framework/src/framework.c"))
        table = code[code.index("static const startup_step_t steps[]"):]
        return table[:table.index("\n};")]

    def test_the_ssh_step_follows_the_command_line_and_precedes_time_synchronisation(self):
        table = self.table()
        step = table.index('{{"ssh", phase_ssh, false}, DEADLINE_SSH_MS, NULL}')
        self.assertTrue(guarded(table, step, "CONFIG_CRUX_FRAMEWORK_SSH"))
        self.assertGreater(step, table.index('{{"command line",'))
        self.assertLess(step, table.index('{{"time synchronisation",'))

    def test_the_step_needs_the_services_and_with_the_command_line_the_registry(self):
        code = c_code(read("framework/src/framework.c"))
        phase = function_body(code, "static int phase_ssh(void)")
        self.assertIn("management_services_started", phase)
        ready = phase.index("crux_framework_cli_port_registry_ready()")
        self.assertTrue(guarded(phase, ready, "CONFIG_CRUX_SSH_CLI"))
        self.assertLess(ready, phase.index("crux_framework_ssh_port_start("))

    def test_the_registry_reads_ready_only_after_the_tables_were_accepted(self):
        self.assertIn("bool crux_framework_cli_port_registry_ready(void);",
                      read("framework/src/cli_port.h"))
        start = function_body(c_code(read("framework/compose/cli_start.c")),
                              "cli_port_status_t crux_framework_cli_port_start(")
        self.assertGreater(start.index("registry_ready = true"), start.index("crux_cli_init("))
        self.assertLess(start.index("registry_ready = true"), start.index("crux_cli_serial_start("))

    def test_the_port_header_names_no_crux_or_zephyr_header(self):
        header = c_code(read("framework/src/ssh_port.h"))
        for name in re.findall(r"#\s*include\s*[<\"]([^>\"]+)[>\"]", header):
            self.assertIn(name, ("stdbool.h", "stddef.h", "stdint.h"), name)


class Boundary(unittest.TestCase):
    def test_the_boundary_allows_the_ssh_composition_interface(self):
        text = read("scripts/framework/check_boundary.py")
        allowed = text[text.index("COMPOSITION_CRUX_HEADERS = frozenset("):]
        allowed = allowed[:allowed.index(")\n")]
        self.assertIn('"crux/ssh_zephyr.h"', allowed)

    def test_the_zone_document_lists_the_interface(self):
        for path in ("docs/framework/composition-zone.md", "docs/framework/contributing.md"):
            self.assertIn("<crux/ssh_zephyr.h>", read(path), path)


class Scenario(unittest.TestCase):
    def test_the_scenario_is_the_wolf_profile_with_ssh_and_no_web(self):
        values = conf_values(f"{SCENARIO}/prj.conf")
        values.update(conf_values(f"{SCENARIO}/wolf.conf"))
        for key in ("CONFIG_CRUX_FRAMEWORK", "CONFIG_CRUX_ACCESS", "CONFIG_CRUX_CLI_CONSOLE",
                    "CONFIG_CRUX_FILE_SERVICE", "CONFIG_CRUX_SSH", "CONFIG_CRUX_SSH_CLI",
                    "CONFIG_CRUX_SSH_SFTP", "CONFIG_WOLFSSH", "CONFIG_WOLFPSA_THREAD_SAFE"):
            self.assertEqual("y", values.get(key), key)
        for key in ("CONFIG_MBEDTLS", "CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS", "CONFIG_CRUX_WEB",
                    "CONFIG_NET_SOCKETS_SOCKOPT_TLS"):
            self.assertNotEqual("y", values.get(key), key)

    def test_the_build_requires_the_framework_ssh_symbol_on_native_sim(self):
        cmake = read(f"{SCENARIO}/CMakeLists.txt")
        self.assertIn("NOT CONFIG_CRUX_FRAMEWORK_SSH", cmake)
        self.assertIn("CONFIG_FAKE_ENTROPY_NATIVE_SIM", cmake)
        self.assertIn("crux_framework_image()", cmake)

    def test_the_image_makes_the_first_account_over_serial_and_says_when_it_is_ready(self):
        # As the serial-only scenario does: the image types the setup into the console's emulated
        # UART, then prints its log and a ready line on standard output for the host driver.
        source = read(f"{SCENARIO}/src/main.c")
        for text in ("crux_framework_start(NULL)", '"!setup"', "account created", "READY"):
            self.assertIn(text, source, text)

    def test_the_driver_logs_in_runs_a_command_and_transfers_a_file_both_ways(self):
        driver = read(f"{SCENARIO}/run_ssh.py")
        for text in ("READY", "PreferredAuthentications=password", '"help"', "sftp", "put ",
                     "get ", "phase ssh ok", "SHA256:", "ssh-keyscan"):
            self.assertIn(text, driver, text)


class Template(unittest.TestCase):
    def test_the_mbed_template_is_unchanged_and_has_no_ssh(self):
        values = conf_values("templates/product/app/prj.conf")
        self.assertEqual("y", values.get("CONFIG_MBEDTLS"))
        self.assertNotIn("CONFIG_CRUX_SSH", values)

    def test_the_wolf_fragment_turns_ssh_on_and_states_the_licence_boundary(self):
        fragment = read("templates/product/app/wolf-ssh.conf")
        values = conf_values("templates/product/app/wolf-ssh.conf")
        for key in ("CONFIG_CRUX_SSH", "CONFIG_CRUX_SSH_CLI", "CONFIG_CRUX_SSH_SFTP",
                    "CONFIG_CRUX_FILE_SERVICE", "CONFIG_WOLFSSH"):
            self.assertEqual("y", values.get(key), key)
        self.assertEqual("n", values.get("CONFIG_MBEDTLS"))
        self.assertIn("GPL-3.0-or-later", fragment)
        readme = read("templates/product/README.md")
        self.assertIn("wolf-ssh.conf", readme)
        self.assertIn("GPL-3.0-or-later", readme)


if __name__ == "__main__":
    unittest.main()
