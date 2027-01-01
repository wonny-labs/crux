# SPDX-License-Identifier: Apache-2.0
"""Checks of the framework's start of SSH, with the command line over SSH and SFTP.

The framework symbol CRUX_FRAMEWORK_SSH of framework/Kconfig starts the Crux SSH server through the
composition interface <crux/ssh_zephyr.h>, after the serial command line, and with SFTP the file
area first (test_framework_file_area.py). The native_sim scenario tests/framework/ssh shows a login, a command and an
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
            # The area's own symbol, which SFTP turns on (test_framework_file_area.py evaluates it).
            self.assertEqual("CRUX_FRAMEWORK_FILE_AREA", depends(entry), name)


class Zone(unittest.TestCase):
    def test_the_zone_builds_the_ssh_start_under_its_symbol_and_links_the_interface_once(self):
        compose = cmake_code(read("framework/compose/CMakeLists.txt"))
        block = re.search(r"if\(CONFIG_CRUX_FRAMEWORK_SSH\)(.*?)\nendif\(\)", compose, re.DOTALL)
        self.assertIsNotNone(block)
        self.assertIn("ssh_start.c", block.group(1))
        self.assertIn("crux::ssh_zephyr", block.group(1))
        # The file area links the File service, under its own symbol (test_framework_file_area.py).
        self.assertNotIn("crux::file", block.group(1))
        self.assertEqual(1, compose.count("crux::ssh_zephyr"))
        self.assertEqual(1, compose.count("ssh_start.c"))

    def test_the_start_uses_only_the_composition_interface_and_public_headers(self):
        code = c_code(read("framework/compose/ssh_start.c"))
        includes = re.findall(r"#\s*include\s*([<\"][^>\"]+[>\"])", code)
        self.assertIn("<crux/ssh_zephyr.h>", includes)
        for name in includes:
            self.assertNotRegex(name, r"wolf|zephyr/|crux_ssh_|crux/web|tls", name)

    def test_sftp_starts_the_file_area_before_the_server(self):
        code = c_code(read("framework/compose/ssh_start.c"))
        start = function_body(code, "ssh_port_status_t crux_framework_ssh_port_start(")
        files = start.index("crux_framework_file_area_port_start(")
        self.assertLess(files, start.index("crux_ssh_start()"))
        self.assertTrue(guarded(start, files, "CONFIG_CRUX_SSH_SFTP"))

    def test_the_area_is_on_its_own_root_and_the_store_roots_are_reserved(self):
        code = c_code(read("framework/compose/file_area_start.c"))
        self.assertIn("STORAGE_PORT_FILES_ROOT", code)
        self.assertIn("STORAGE_PORT_STORE_ROOT_A", code)
        self.assertIn("STORAGE_PORT_STORE_ROOT_B", code)
        self.assertIn("FILE_AREA_PORT_PERMISSION_READ", code)
        self.assertIn("FILE_AREA_PORT_PERMISSION_WRITE", code)
        for symbol in ("CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES",
                       "CONFIG_CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES",
                       "CONFIG_CRUX_FRAMEWORK_SFTP_MAX_ENTRIES"):
            self.assertIn(symbol, code)
        self.assertIn("no_credential_store = false", code)

    def test_the_start_logs_the_public_fingerprint(self):
        code = c_code(read("framework/compose/ssh_start.c"))
        self.assertIn("crux_ssh_host_key_fingerprint(", code)

    def test_the_stop_ends_the_server_for_good_and_never_while_it_starts(self):
        self.assertIn("ssh_port_status_t crux_framework_ssh_port_stop(void);",
                      read("framework/src/ssh_port.h"))
        code = c_code(read("framework/compose/ssh_start.c"))
        stop = function_body(code, "ssh_port_status_t crux_framework_ssh_port_stop(")
        self.assertEqual(1, code.count("crux_ssh_stop("))
        self.assertIn("crux_ssh_stop()", stop)
        # A start in progress is not stopped: the reset fails, and the operator repeats it.
        starting = stop.index("case SSH_STATE_STARTING:")
        self.assertIn("return SSH_PORT_ERR_STOP;", stop[starting:stop.index("case", starting + 5)])
        # A stop leaves the state closed, so the startup step cannot start the server afterwards.
        self.assertIn("SSH_STATE_CLOSED", stop)
        start = function_body(code, "ssh_port_status_t crux_framework_ssh_port_start(")
        self.assertIn("atomic_compare_exchange_strong(&state, &idle, SSH_STATE_STARTING)", start)

    def test_the_files_root_is_bound_in_every_image_with_access(self):
        # The bind is called whenever Access is on (a runtime flag decides), so it must exist then.
        storage = c_code(read("framework/compose/storage_mount.c"))
        position = storage.index("storage_port_status_t crux_framework_storage_port_files_bind(void)")
        self.assertFalse(guarded(storage, position, "CONFIG_CRUX_FRAMEWORK_SSH"))
        self.assertFalse(guarded(storage, position, "CONFIG_CRUX_SSH_SFTP"))

    def test_the_files_root_is_bound_in_the_core_part_with_the_area_only(self):
        header = c_code(read("framework/src/storage_port.h"))
        self.assertRegex(header, r"#define STORAGE_PORT_FILES_ROOT 4\b")
        self.assertIn("crux_framework_storage_port_files_bind(void)", header)
        core = function_body(c_code(read("framework/compose/access_start.c")),
                             "management_port_status_t crux_framework_mgmt_port_core_start(")
        bind = core.index("crux_framework_storage_port_files_bind()")
        self.assertGreater(bind, core.index("crux_framework_storage_port_store_bind()"))
        self.assertLess(bind, core.index("crux_credential_start("))
        # The Access part names no framework symbol but web management (test_management.py): the
        # framework says through the port whether the image has the file area.
        self.assertIn("if (config->file_area && crux_framework_storage_port_files_bind() != "
                      "STORAGE_PORT_OK)", core)
        self.assertIn('"sftp root not bound: sftp is not available"', read(
            "framework/compose/access_start.c"))

    def test_a_factory_reset_stops_ssh_before_it_removes_anything(self):
        # The Access part names no framework symbol but web management (test_management.py), so
        # framework.c, which runs the reset on the reboot thread, stops SSH before it calls it.
        code = c_code(read("framework/src/framework.c"))
        reset = function_body(code, "static management_port_status_t factory_reset(void)")
        stop = reset.index("crux_framework_ssh_port_stop()")
        self.assertTrue(guarded(reset, stop, "CONFIG_CRUX_FRAMEWORK_SSH"))
        self.assertIn("!= SSH_PORT_OK", reset[stop:stop + 60])
        failed = reset.index("return MANAGEMENT_PORT_ERR_STEP_FAILED;", stop)
        self.assertLess(failed, reset.index("crux_framework_mgmt_port_factory_reset()"))
        planned = function_body(code, "void crux_framework_control_planned_reset(void)")
        self.assertIn("say_factory_reset(factory_reset());", planned)
        self.assertIn("if (crux_framework_factory_reset_take()) {", planned)
        self.assertEqual(1, code.count("crux_framework_mgmt_port_factory_reset()"))

    def test_a_factory_reset_removes_nothing_while_the_application_runs(self):
        # A stop that returned an error leaves the contract in APP_RUNNING, and the supervisor's
        # latch does not end the application's threads at once: the reset refuses before SSH stops
        # and before anything is removed or erased (the decision: test_app_requests.c).
        code = c_code(read("framework/src/framework.c"))
        reset = function_body(code, "static management_port_status_t factory_reset(void)")
        gate = reset.index("crux_framework_requests_quiet_for_reset(")
        self.assertFalse(guarded(reset, gate, "CONFIG_CRUX_FRAMEWORK_SSH"))
        self.assertIn("crux_framework_contract_state(&fw.app) == APP_RUNNING", reset[gate:gate + 120])
        self.assertIn("application_present()", reset[:gate])
        refused = reset.index("return MANAGEMENT_PORT_ERR_STEP_FAILED;", gate)
        self.assertLess(refused, reset.index("crux_framework_ssh_port_stop()"))
        self.assertLess(refused, reset.index("crux_framework_mgmt_port_factory_reset()"))
        # The planned stop and the supervisor's reaction to a failed one stay as they were.
        planned = function_body(code, "void crux_framework_control_planned_reset(void)")
        self.assertLess(planned.index("crux_framework_app_port_call(REQUEST_PLANNED_STOP);"),
                        planned.index("say_factory_reset(factory_reset());"))
        report = function_body(code, "static void say_factory_reset(management_port_status_t result)")
        self.assertIn('"failed, repeat it"', report)
        stop = function_body(code, "static void run_stop(app_stop_reason_t reason)")
        self.assertIn("crux_framework_supv_port_latch(BOOT_FAULT_STOP, CALL_STOP);", stop)

    def test_a_factory_reset_removes_the_transferred_files_before_the_account_erase(self):
        code = c_code(read("framework/compose/access_start.c"))
        # Both roots in every image with Access, not only in an image with SFTP: an earlier image on
        # the same volume can have left files (the host tests test_root_clear.c and test_reset_erase.c
        # run the rules).
        reset = function_body(c_code(read("framework/src/reset_erase.c")),
                              "reset_erase_stop_t crux_framework_reset_erase(")
        app = reset.index("STORAGE_PORT_APP_ROOT")
        files = reset.index("STORAGE_PORT_FILES_ROOT")
        self.assertLess(app, files)
        self.assertLess(files, reset.index("port->erase_store("))
        self.assertNotIn("#if", reset)
        self.assertNotIn("file_area", reset)
        self.assertRegex(code, r"reset_erase_port_t reset_erase = \{crux_framework_root_reset, remove_settings,\s*"
                               r"erase_store\};")
        # The removal itself is the portable root_clear.c, tested on the host (test_root_clear.c).
        self.assertNotIn("crux_file_remove_at(", code)
        self.assertIn('"../src/root_clear.h"', code)
        # The port lists and removes with the file system's own calls, which see every entry of any
        # type and name; a Crux File listing hides directories and names it cannot decode. It binds
        # and creates nothing, and checks the mount point before it takes -ENOENT for an absent
        # directory.
        storage = c_code(read("framework/compose/storage_mount.c"))
        first = function_body(storage, "storage_port_status_t crux_framework_storage_port_first_entry(")
        self.assertIn("fs_opendir(&reset_listing, reset_path)", first)
        self.assertIn("fs_readdir(&reset_listing, &reset_entry)", first)
        self.assertIn("fs_closedir(&reset_listing)", first)
        mounted = first.index("fs_stat(volume()->mnt_point, &reset_entry)")
        self.assertLess(mounted, first.index("return STORAGE_PORT_ERR_ABSENT;"))
        removal = function_body(storage, "storage_port_status_t crux_framework_storage_port_remove_entry(")
        self.assertIn("fs_unlink(reset_path)", removal)
        self.assertIn("relative[0] == '\\0'", removal)
        path = function_body(storage, "static int reset_path_of(")
        for name in ("STATE_DIRECTORY", "UPDATE_DIRECTORY", "LOG_DIRECTORY", "CRASH_DIRECTORY",
                     '"app"', '"sftp"', '"logs"', '"crashes"'):
            self.assertIn(name, path)
        for body in (first, removal, path):
            self.assertNotIn("mkdir", body)
            self.assertNotIn("make_directory", body)
            self.assertNotIn("crux_file_", body)
        self.assertNotIn("reset_bind", storage)
        # The reset's buffers are static, not on the reboot thread's small stack.
        self.assertIn("static struct fs_dirent reset_entry;", storage)
        self.assertIn("static struct fs_dir_t reset_listing;", storage)

    def test_the_removal_is_built_with_access_and_tested_on_the_host(self):
        framework = cmake_code(read("framework/CMakeLists.txt"))
        blocks = re.findall(r"if\(CONFIG_CRUX_FRAMEWORK_ACCESS\)(.*?)\n    endif\(\)", framework,
                            re.DOTALL)
        sources = [block for block in blocks if "management_policy.c" in block]
        self.assertEqual(1, len(sources))
        self.assertIn("framework/src/root_clear.c", sources[0])
        # root_clear.c uses the storage port only, not Crux File.
        self.assertNotIn("<crux/file.h>", read("framework/src/root_clear.c"))
        host = cmake_code(read("tests/framework/host/CMakeLists.txt"))
        self.assertIn("add_test(NAME root_clear COMMAND crux_framework_root_clear_test)", host)


class Policy(unittest.TestCase):
    """The portable policy names only the permissions every image checks (test_management.py); the
    file permissions belong to the file area's port and are added to the roles in an image with it."""

    def test_the_file_permissions_have_their_names_in_the_file_area_port(self):
        header = read("framework/src/file_area_port.h")
        self.assertIn('#define FILE_AREA_PORT_PERMISSION_READ "file.read"', header)
        self.assertIn('#define FILE_AREA_PORT_PERMISSION_WRITE "file.write"', header)
        self.assertNotIn("file.", c_code(read("framework/src/management_policy.c")))

    def test_the_framework_says_through_the_port_that_the_image_has_the_file_area(self):
        self.assertRegex(c_code(read("framework/src/management_port.h")), r"\bbool file_area;")
        code = c_code(read("framework/src/framework.c"))
        position = code.index("config.file_area = true;")
        self.assertTrue(guarded(code, position, "CONFIG_CRUX_FRAMEWORK_FILE_AREA"))

    def test_file_access_follows_what_a_role_may_already_do(self):
        code = c_code(read("framework/compose/access_start.c"))
        table = code[code.index("file_grants[] = {"):]
        table = table[:table.index("};")]
        # access.manage reads and writes, status.read reads, any other role gets nothing. The rule
        # reads the role's permissions through the plain-C policy (host tests
        # a_role_is_granted_... and a_role_list_gains_...), not its name.
        self.assertEqual(
            {("MANAGEMENT_PERMISSION_ACCESS_MANAGE", "FILE_AREA_PORT_PERMISSION_READ"),
             ("MANAGEMENT_PERMISSION_ACCESS_MANAGE", "FILE_AREA_PORT_PERMISSION_WRITE"),
             ("MANAGEMENT_PERMISSION_STATUS_READ", "FILE_AREA_PORT_PERMISSION_READ")},
            set(re.findall(r"\{\s*(\w+)\s*,\s*(\w+)\s*\}", table)))
        self.assertNotIn("strcmp(", code)

    def test_one_function_builds_the_whole_list_of_a_role(self):
        # A second function that started again from the policy's role would drop what the first one
        # added, so every group of permissions joins one list, and the list is made once.
        code = c_code(read("framework/compose/access_start.c"))
        self.assertEqual(1, code.count("crux_framework_mgmt_role_with("))
        self.assertEqual(1, code.count(".permissions = role_permissions["))
        build = function_body(code, "static void add_permissions(")
        self.assertRegex(build, r"if \(config->file_area\) \{\s*"
                                r"added_count = crux_framework_mgmt_grants_for\(role, file_grants,")
        self.assertIn("crux_framework_mgmt_grants_for(role, config->grants, config->grant_count,",
                      build)
        self.assertIn("crux_framework_mgmt_role_with(role, added, added_count,", build)
        # A role that does not fit loses only what the image adds; the core part still starts.
        self.assertIn("if (added_count == 0u)", build)
        core = function_body(code, "management_port_status_t crux_framework_mgmt_port_core_start(")
        self.assertIn("    copy_policy(config);", core)
        self.assertLess(core.index("copy_policy(config)"), core.index("crux_access_init("))
        self.assertIn("config->grant_count > MANAGEMENT_PORT_GRANTS_MAX", core)
        self.assertNotIn("sftp permissions", core)


class Identity(unittest.TestCase):
    def test_ssh_stays_off_when_the_required_identity_is_missing(self):
        # CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY promises that a boot without the identity
        # writes nothing to the credential store; the SSH start would save a new host key there.
        code = c_code(read("framework/src/framework.c"))
        phase = function_body(code, "static int phase_ssh(void)")
        refusal = phase.index("return PHASE_SSH_NO_IDENTITY;")
        self.assertTrue(guarded(phase, refusal, "CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY"))
        self.assertLess(refusal, phase.index("crux_framework_ssh_port_start("))
        self.assertIn("identity_refused = true;", code)
        self.assertIn("SSH", kconfig_entry("CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY"))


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

    def test_ssh_reads_healthy_only_after_the_server_started(self):
        code = c_code(read("framework/src/framework.c"))
        phase = function_body(code, "static int phase_ssh(void)")
        self.assertEqual(["SERVICE_FAILED", "SERVICE_HEALTHY"],
                         re.findall(r"set_ssh_health\((\w+)\)", phase))
        self.assertLess(phase.index("set_ssh_health(SERVICE_FAILED);"), phase.index("return "))
        self.assertRegex(phase, r"const int result = \(int\)crux_framework_ssh_port_start\(\);\s*"
                                r"if \(result == 0\) \{\s*set_ssh_health\(SERVICE_HEALTHY\);\s*\}\s*"
                                r"return result;")

    def test_the_alarm_of_ssh_runs_only_while_ssh_is_healthy_and_reports(self):
        code = c_code(read("framework/src/framework.c"))
        health = function_body(code, "static void set_ssh_health(service_health_t health)")
        self.assertRegex(health, r"if \(health == SERVICE_HEALTHY && fw\.progress_registered\) \{\s*"
                                 r"crux_framework_alarm_start\(SERVICE_ALARM_SSH, ALARM_SSH_MS\);\s*"
                                 r"return;\s*\}")
        start = health.index("crux_framework_alarm_start(")
        self.assertTrue(guarded(health, start, "SERVICE_PROGRESS_ON"))
        self.assertLess(start, health.index("crux_framework_alarm_stop(SERVICE_ALARM_SSH);"))
        self.assertEqual(1, code.count("crux_framework_alarm_start(SERVICE_ALARM_SSH"))

    def test_a_factory_reset_ends_the_alarm_only_after_ssh_stopped(self):
        code = c_code(read("framework/src/framework.c"))
        reset = function_body(code, "static management_port_status_t factory_reset(void)")
        stop = reset.index("crux_framework_ssh_port_stop()")
        refused = reset.index("return MANAGEMENT_PORT_ERR_STEP_FAILED;", stop)
        self.assertLess(refused, reset.index("set_ssh_health(SERVICE_ABSENT);"))
        self.assertEqual(1, reset.count("set_ssh_health("))

    def test_only_ssh_itself_is_progress_of_ssh(self):
        # An update over SSH only prevents the alarm (test_supervision_commands.c shows it).
        code = c_code(read("framework/compose/supervision_start.c"))
        progress = function_body(code, "static void on_progress(")
        self.assertRegex(progress, r"case CRUX_SERVICE_THREAD_SSH:\s*(?:#ifdef CONFIG_CRUX_FRAMEWORK_SSH\s*)?"
                                   r"crux_framework_alarm_progress\(SERVICE_ALARM_SSH\);")
        self.assertEqual(1, code.count("crux_framework_alarm_progress(SERVICE_ALARM_SSH);"))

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
        source = read(f"{SCENARIO}/src/test_ssh.c")
        for text in ("crux_framework_start(NULL)", '"!setup"', "account created", "READY"):
            self.assertIn(text, source, text)

    def test_the_driver_logs_in_runs_a_command_and_transfers_a_file_both_ways(self):
        driver = read(f"{SCENARIO}/run_ssh.py")
        for text in ("READY", "PreferredAuthentications=password", '"help"', "sftp", "put ",
                     "get ", "phase ssh ok", "SHA256:", "ssh-keyscan"):
            self.assertIn(text, driver, text)

    def test_the_sftp_batch_still_asks_for_the_password(self):
        # sftp -b turns BatchMode on, which turns the password prompt off (OpenSSH sftp(1)); an
        # option before -b turns it back on.
        call = re.search(r"\[\"sftp\",(.*?)\]", read(f"{SCENARIO}/run_ssh.py"), re.DOTALL)
        self.assertIsNotNone(call)
        arguments = call.group(1)
        self.assertLess(arguments.index('"BatchMode=no"'), arguments.index('"-b"'))

    def test_the_driver_lists_the_area_so_the_long_name_path_runs(self):
        # A listing makes the server build each entry's long name, which reads the local time
        # (wolfSSH WLOCALTIME, localtime_r): the path that the C library must declare.
        driver = read(f"{SCENARIO}/run_ssh.py")
        self.assertIn('f"ls -l /{AREA}"', driver)
        self.assertIn("lists the area", driver)

    def test_the_readme_names_the_west_groups_that_the_scenario_needs(self):
        readme = read(f"{SCENARIO}/README.md")
        for group in ("crux-secure-management", "crux-framework-test"):
            self.assertIn(group, readme, group)

    def test_the_repository_says_that_no_ci_job_runs_the_scenario(self):
        for path in (f"{SCENARIO}/CMakeLists.txt", f"{SCENARIO}/run_ssh.py"):
            self.assertIn("No CI job runs this scenario", read(path), path)


class WolfsshBuild(unittest.TestCase):
    """wolfSSH calls strtok_r and localtime_r, which the C library declares only with a POSIX feature
    macro under Zephyr's strict C standard. Undeclared, they return int: on native_sim/64 a pointer
    is cut to 32 bits."""

    def test_the_wolfssh_sources_get_the_posix_macro_and_fail_on_an_implicit_declaration(self):
        cmake = read("components/ssh/ports/zephyr/wolf_ssh_settings.cmake")
        start = cmake.index("set_source_files_properties(${wolfssh_sources}")
        call = cmake[start:cmake.index(")", cmake.index("COMPILE_DEFINITIONS", start)) + 1]
        self.assertIn("-Werror=implicit-function-declaration", call)
        self.assertIn("_POSIX_C_SOURCE=200809L", call)
        # After -Wno-error, so that the one warning stays an error.
        self.assertLess(call.index("-Wno-error"), call.index("-Werror=implicit-function-declaration"))


class Template(unittest.TestCase):
    WOLF = "templates/product/app/prj_wolf_ssh.conf"
    BOARD = "templates/product/app/boards/native_sim_native_64.conf"
    WOLF_BOARD = "templates/product/app/boards/native_sim_native_64_wolf_ssh.conf"
    REFERENCE = "templates/product/app/boards/mimxrt1060_evk_mimxrt1062_qspi.conf"
    WOLF_REFERENCE = "templates/product/app/boards/mimxrt1060_evk_mimxrt1062_qspi_wolf_ssh.conf"
    STORAGE = {"CONFIG_CRUX_LOG_FILE", "CONFIG_CRUX_LOG_FILE_FILES", "CONFIG_CRUX_LOG_FILE_FILE_BYTES",
               "CONFIG_CRUX_FRAMEWORK_APP_ROOT_MAX_BYTES", "CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES",
               "CONFIG_CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES", "CONFIG_CRUX_FRAMEWORK_STORAGE_RESERVE_BYTES"}
    REFERENCE_OVERLAY = "templates/product/app/boards/mimxrt1060_evk_mimxrt1062_qspi.overlay"
    WOLF_REFERENCE_OVERLAY = "templates/product/app/boards/mimxrt1060_evk_mimxrt1062_qspi_wolf_ssh.overlay"
    # The console and Logging on one UART (docs/cli-contract.md): the UART backend must be off, and
    # Zephyr's own console must not own that UART.
    ONE_UART = {"CONFIG_CRUX_CLI_CONSOLE_UART_SHARED": "y", "CONFIG_LOG_BACKEND_UART": "n",
                "CONFIG_UART_CONSOLE": "n"}
    QUEUE = "CONFIG_CRUX_LOGGING_CONSOLE_QUEUE_BYTES"
    # The command that causes a fatal error, which only a development image may have.
    DEVELOPMENT = "templates/product/app/development.conf"
    FAULT = {"CONFIG_CRUX_DEVELOPMENT_IMAGE": "y", "CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND": "y"}

    def test_the_mbed_template_is_unchanged_and_has_no_ssh(self):
        values = conf_values("templates/product/app/prj.conf")
        self.assertEqual("y", values.get("CONFIG_MBEDTLS"))
        self.assertNotIn("CONFIG_CRUX_SSH", values)

    def test_the_wolf_configuration_turns_ssh_on_and_states_the_licence_boundary(self):
        self.assertFalse((ROOT / "templates/product/app/wolf-ssh.conf").exists())
        values = conf_values(self.WOLF)
        for key in ("CONFIG_CRUX_SSH", "CONFIG_CRUX_SSH_CLI", "CONFIG_CRUX_SSH_SFTP",
                    "CONFIG_CRUX_FILE_SERVICE", "CONFIG_WOLFSSH"):
            self.assertEqual("y", values.get(key), key)
        self.assertEqual("n", values.get("CONFIG_MBEDTLS"))
        self.assertIn("GPL-3.0-or-later", read(self.WOLF))
        readme = read("templates/product/README.md")
        self.assertIn("app/prj_wolf_ssh.conf", readme)
        self.assertIn("GPL-3.0-or-later", readme)

    def test_the_build_keeps_a_board_file_with_the_suffix(self):
        # With -DCONF_FILE Zephyr merges no boards/<board>.conf; with FILE_SUFFIX it takes
        # prj_<suffix>.conf and boards/<board>_<suffix>.conf where they exist (Zephyr
        # cmake/modules/configuration_files.cmake, zephyr_file_suffix() in extensions.cmake).
        readme = read("templates/product/README.md")
        self.assertIn("-DFILE_SUFFIX=wolf_ssh", readme)
        self.assertNotIn("-DCONF_FILE=", readme)
        board = conf_values(self.BOARD)
        wolf_board = conf_values(self.WOLF_BOARD)
        # The board file of the Wolf build is the native_sim board file without web management.
        del board["CONFIG_CRUX_WEB_BIND_ADDRESS"]
        self.assertEqual(board, wolf_board)

    def test_the_reference_board_file_of_the_ssh_build_is_its_board_file_with_ssh_values(self):
        board = conf_values(self.REFERENCE)
        wolf_board = conf_values(self.WOLF_REFERENCE)
        del board["CONFIG_CRUX_WEB_BIND_ADDRESS"]
        # The SSH start and the first host key run on the main thread. The other values are the
        # storage limits and the one UART. The fault command is in the development file only.
        self.assertEqual(set(), set(self.FAULT) & (set(board) | set(wolf_board)))
        self.assertEqual(self.FAULT, conf_values(self.DEVELOPMENT))
        self.assertIn("-DEXTRA_CONF_FILE=development.conf", read("templates/product/README.md"))
        board.update(self.ONE_UART)
        board[self.QUEUE] = wolf_board[self.QUEUE]
        board["CONFIG_MAIN_STACK_SIZE"] = conf_values(self.WOLF_BOARD)["CONFIG_MAIN_STACK_SIZE"]
        self.assertEqual(board, {key: value for key, value in wolf_board.items() if key not in self.STORAGE})
        self.assertEqual("y", wolf_board["CONFIG_CRUX_LOG_FILE"])

    def test_the_ssh_build_of_the_reference_board_has_the_console_and_the_log_on_the_debug_uart(self):
        overlay = c_code(read(self.WOLF_REFERENCE_OVERLAY))
        # Zephyr takes the suffixed overlay in place of the board overlay, so it includes that one.
        self.assertIn('#include "mimxrt1060_evk_mimxrt1062_qspi.overlay"', overlay)
        self.assertRegex(overlay, r"crux-serial0\s*=\s*&lpuart1\s*;")
        self.assertRegex(overlay, r"&lpuart3\s*\{\s*status\s*=\s*\"disabled\"\s*;\s*\}")
        base = c_code(read(self.REFERENCE_OVERLAY))
        self.assertRegex(base, r"uarts\s*=\s*<&lpuart1>\s*;")
        # The default build keeps its two UARTs.
        self.assertRegex(base, r"crux-serial0\s*=\s*&lpuart3\s*;")
        self.assertEqual(set(), set(self.ONE_UART) & set(conf_values(self.REFERENCE)))

    def test_the_queue_of_the_shared_uart_is_as_large_as_the_log_buffer(self):
        # The start fills the log buffer before the console prints, and a line that does not fit the
        # queue is dropped. One of these lines is the host key fingerprint, which a person must see.
        values = conf_values(self.WOLF_REFERENCE)
        self.assertGreaterEqual(int(values[self.QUEUE]), int(values["CONFIG_LOG_BUFFER_SIZE"]))

    def test_the_steps_for_the_reference_board_need_one_debug_cable_and_no_adapter(self):
        readme = read("templates/product/README.md")
        steps = readme[readme.index("### Try it on the RT1060-EVKB"):readme.index("\n## Add a command")]
        self.assertNotRegex(steps, r"(?i)adapter|LPUART3|\bD0\b|\bD1\b")
        self.assertIn("Log lines can appear between", steps)

    def test_the_storage_limits_of_the_ssh_build_fit_the_ram_disk_of_the_reference_board(self):
        # The framework leaves the file log off when the volume is smaller than this sum. An eighth of
        # the disk is left for the FAT structures and for files rounded up to clusters.
        values = {key: int(value) for key, value in conf_values(self.WOLF_REFERENCE).items()
                  if key in self.STORAGE and value.isdigit()}
        overlay = read("templates/product/app/boards/mimxrt1060_evk_mimxrt1062_qspi.overlay")
        disk = (int(re.search(r"sector-size = <(\d+)>", overlay).group(1)) *
                int(re.search(r"sector-count = <(\d+)>", overlay).group(1)))
        limits = (values["CONFIG_CRUX_LOG_FILE_FILES"] * values["CONFIG_CRUX_LOG_FILE_FILE_BYTES"] +
                  values["CONFIG_CRUX_FRAMEWORK_APP_ROOT_MAX_BYTES"] +
                  values["CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES"] +
                  values["CONFIG_CRUX_FRAMEWORK_STORAGE_RESERVE_BYTES"])
        self.assertLessEqual(limits, disk * 7 // 8)
        self.assertLessEqual(values["CONFIG_CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES"],
                             values["CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES"])

    def test_the_ssh_scenario_runs_with_the_storage_limits_of_the_board_file(self):
        scenario = conf_values(f"{SCENARIO}/prj.conf")
        board = conf_values(self.WOLF_REFERENCE)
        for key in sorted(self.STORAGE):
            with self.subTest(symbol=key):
                self.assertEqual(board[key], scenario.get(key))

    def test_no_symbol_is_set_in_the_ssh_configuration_and_again_in_its_board_files(self):
        # The reference board turns off the UART backend and Zephyr's console, which native_sim keeps.
        common = set(conf_values(self.WOLF))
        for path, replaced in ((self.WOLF_BOARD, set()),
                               (self.WOLF_REFERENCE, {"CONFIG_LOG_BACKEND_UART", "CONFIG_UART_CONSOLE"})):
            with self.subTest(board=path):
                self.assertEqual(replaced, common & set(conf_values(path)))


class WebSshTemplate(unittest.TestCase):
    """The template variant with web management and SSH (ADR-0034, Experimental), -DFILE_SUFFIX=web_ssh. It repeats
    prj.conf and a board file, because Zephyr takes a suffixed file in place of the plain one, so these tests keep the
    copies equal."""

    BASE = "templates/product/app/prj.conf"
    VARIANT = "templates/product/app/prj_web_ssh.conf"
    REFERENCE = Template.REFERENCE
    SSH_REFERENCE = Template.WOLF_REFERENCE
    VARIANT_REFERENCE = "templates/product/app/boards/mimxrt1060_evk_mimxrt1062_qspi_web_ssh.conf"
    VARIANT_OVERLAY = "templates/product/app/boards/mimxrt1060_evk_mimxrt1062_qspi_web_ssh.overlay"
    SSH = {"CONFIG_CRUX_FILE_SERVICE": "y", "CONFIG_CRUX_SSH": "y", "CONFIG_CRUX_SSH_CLI": "y",
           "CONFIG_CRUX_SSH_SFTP": "y", "CONFIG_WOLFSSL": "y", "CONFIG_WOLFSSL_CURVE25519": "y",
           "CONFIG_WOLFSSH": "y", "CONFIG_WOLFSSH_SETTINGS_FILE": '"crux_wolfssh_settings.h"'}
    # What crypto_profile.cmake demands of SSH beside Mbed TLS. prj.conf has the PSA locks already.
    PROFILE = {"CONFIG_WOLFSSL_CRYPTO_ONLY": "y", "CONFIG_WOLFSSL_AES_CONSTANT_TIME": "y"}
    SIZES = {"CONFIG_MBEDTLS_HEAP_SIZE", "CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT", "CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE",
             "CONFIG_FS_FATFS_NUM_FILES"}

    def test_the_variant_is_the_default_configuration_with_ssh_and_its_sizes(self):
        variant = conf_values(self.VARIANT)
        self.assertEqual(set(), self.SIZES - set(variant))
        sizes = {key: variant[key] for key in self.SIZES}
        self.assertEqual({**conf_values(self.BASE), **self.SSH, **self.PROFILE, **sizes}, variant)

    def test_the_default_configuration_has_no_ssh(self):
        base = conf_values(self.BASE)
        self.assertEqual(set(), set(base) & (set(self.SSH) | set(self.PROFILE)))

    def test_the_sizes_leave_room_above_the_peaks_measured_on_native_sim(self):
        # docs/ssh-integrated-image.md, "The image on Mbed TLS", has the peaks of its own image.
        document = read("docs/ssh-integrated-image.md")
        for figure in ("108,128 B", "92,272 B"):
            self.assertIn(figure, document)
        variant = conf_values(self.VARIANT)
        self.assertGreaterEqual(int(variant["CONFIG_MBEDTLS_HEAP_SIZE"]) * 4, 108128 * 5)
        self.assertGreaterEqual(int(variant["CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE"]), 2 * 92272)
        self.assertGreater(int(variant["CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT"]), 16)
        self.assertEqual(conf_values(Template.WOLF)["CONFIG_FS_FATFS_NUM_FILES"], variant["CONFIG_FS_FATFS_NUM_FILES"])

    def test_the_reference_board_file_is_its_board_file_with_the_changes_of_the_ssh_build(self):
        base, ssh = conf_values(self.REFERENCE), conf_values(self.SSH_REFERENCE)
        changes = {key: value for key, value in ssh.items() if base.get(key) != value}
        self.assertIn("CONFIG_MAIN_STACK_SIZE", changes)
        self.assertEqual({**base, **changes}, conf_values(self.VARIANT_REFERENCE))
        self.assertIn('#include "mimxrt1060_evk_mimxrt1062_qspi_wolf_ssh.overlay"', c_code(read(self.VARIANT_OVERLAY)))

    def test_the_file_states_the_licence_and_that_it_is_experimental(self):
        text = read(self.VARIANT)
        for words in ("GPL-3.0-or-later", "Experimental", "-DFILE_SUFFIX=web_ssh"):
            self.assertIn(words, text)

    def test_the_readme_says_how_to_choose_build_and_size_the_variant(self):
        readme = read("templates/product/README.md")
        section = readme[readme.index("\n## Serve SSH and SFTP"):readme.index("### Try it on the RT1060-EVKB")]
        for words in ("app/prj_web_ssh.conf", "-DFILE_SUFFIX=web_ssh", "Experimental", "leave `wolfpsa` blocked",
                      "seven sessions", "syslog", "CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT", "CONFIG_MBEDTLS_HEAP_SIZE"):
            with self.subTest(words=words):
                self.assertIn(words, section)
        # The one board file of the variant is not proven, and the reader must see that before a build.
        self.assertIn("It has no board build and no board run", section)

    def test_the_scenario_uses_the_file_of_the_template_and_no_size_of_its_own(self):
        scenario = "tests/native/framework_web_ssh"
        self.assertIn("templates/product/app/prj_web_ssh.conf", read(f"{scenario}/CMakeLists.txt"))
        self.assertEqual(set(), self.SIZES & set(conf_values(f"{scenario}/native_sim.conf")))
        runner = read("scripts/test-template-web-ssh.sh")
        self.assertIn("-DFILE_SUFFIX=web_ssh", runner)
        self.assertIn(scenario, runner)
        self.assertNotIn("mimxrt", runner)


if __name__ == "__main__":
    unittest.main()
