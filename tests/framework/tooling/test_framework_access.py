# SPDX-License-Identifier: Apache-2.0
"""Checks of the framework's start of Access without web management.

The framework symbol CRUX_FRAMEWORK_ACCESS of framework/Kconfig starts the storage mount, the
credential store, Access, the security events and the configuration and status services, through
framework/compose/access_start.c. Web management (CRUX_FRAMEWORK_MANAGEMENT, framework/compose/
management_start.c) and the serial command line (CRUX_FRAMEWORK_CLI_SERIAL) depend on it, so an
image can log in on the serial command line with web management off. The native_sim scenario
tests/framework/serial_only shows that image.
"""

import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
SCENARIO = "tests/framework/serial_only"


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


class Kconfig(unittest.TestCase):
    def test_access_is_a_service_of_its_own_on_by_default(self):
        entry = kconfig_entry("CRUX_FRAMEWORK_ACCESS")
        self.assertIn("bool ", entry)
        self.assertIn("default y", entry)
        needed = depends(entry)
        for symbol in ("CRUX_ACCESS", "CRUX_CONFIG_SERVICE", "CRUX_MGMT_STATUS", "CRUX_SYSTEM",
                       "FILE_SYSTEM"):
            self.assertRegex(needed, rf"\b{symbol}\b", symbol)

    def test_access_needs_nothing_of_tls_or_the_web(self):
        needed = depends(kconfig_entry("CRUX_FRAMEWORK_ACCESS"))
        for symbol in ("CRUX_TLS_CERTIFICATE", "CRUX_WEB", "CRUX_WEB_SESSION", "CRUX_WEB_MANAGEMENT",
                       "TLS_CREDENTIALS", "CRUX_FRAMEWORK_MANAGEMENT"):
            self.assertNotRegex(needed, rf"\b{symbol}\b", symbol)

    def test_web_management_depends_on_access_and_not_the_reverse(self):
        needed = depends(kconfig_entry("CRUX_FRAMEWORK_MANAGEMENT"))
        self.assertRegex(needed, r"\bCRUX_FRAMEWORK_ACCESS\b")
        for symbol in ("CRUX_TLS_CERTIFICATE", "CRUX_WEB_SESSION", "CRUX_WEB_MANAGEMENT",
                       "TLS_CREDENTIALS"):
            self.assertRegex(needed, rf"\b{symbol}\b", symbol)

    def test_the_command_line_needs_access_and_not_web_management(self):
        needed = depends(kconfig_entry("CRUX_FRAMEWORK_CLI_SERIAL"))
        self.assertRegex(needed, r"\bCRUX_FRAMEWORK_ACCESS\b")
        self.assertRegex(needed, r"\bCRUX_CLI_CONSOLE\b")
        self.assertNotRegex(needed, r"\bCRUX_FRAMEWORK_MANAGEMENT\b")

    def test_reboot_needs_access_and_not_web_management(self):
        needed = depends(kconfig_entry("CRUX_FRAMEWORK_REBOOT"))
        self.assertRegex(needed, r"\bCRUX_FRAMEWORK_ACCESS\b")
        self.assertNotRegex(needed, r"\bCRUX_FRAMEWORK_MANAGEMENT\b")


class Zone(unittest.TestCase):
    def test_the_zone_builds_access_and_web_under_their_own_symbols(self):
        compose = cmake_code(read("framework/compose/CMakeLists.txt"))
        access = re.search(r"if\(CONFIG_CRUX_FRAMEWORK_ACCESS\)(.*?)endif\(\)", compose, re.DOTALL)
        web = re.search(r"if\(CONFIG_CRUX_FRAMEWORK_MANAGEMENT\)(.*?)endif\(\)", compose, re.DOTALL)
        self.assertIsNotNone(access)
        self.assertIsNotNone(web)
        self.assertIn("access_start.c", access.group(1))
        self.assertNotIn("management_start.c", access.group(1))
        self.assertIn("management_start.c", web.group(1))
        for target in ("crux::web_zephyr", "crux::web_session", "crux::web_management",
                       "crux::tls_certificate"):
            self.assertNotIn(target, access.group(1), target)
            self.assertIn(target, web.group(1), target)

    def test_the_access_start_names_no_web_or_tls_header(self):
        code = c_code(read("framework/compose/access_start.c"))
        for name in re.findall(r"#\s*include\s*[<\"]([^>\"]+)[>\"]", code):
            self.assertNotRegex(name, r"crux/(web|tls_certificate)|tls_credentials", name)
        self.assertIn("management_port_status_t crux_framework_mgmt_port_core_start(", code)
        self.assertRegex(code, r"management_port_status_t\s+crux_framework_mgmt_port_services_start\(")

    def test_the_access_start_reaches_web_management_only_under_its_symbol(self):
        code = c_code(read("framework/compose/access_start.c"))
        calls = list(re.finditer(r"\bcrux_framework_web_[a-z_]+\(", code))
        self.assertTrue(calls)
        for call in calls:
            guard = code.rfind("#ifdef CONFIG_CRUX_FRAMEWORK_MANAGEMENT", 0, call.start())
            end = code.rfind("#endif", 0, call.start())
            self.assertGreater(guard, end, call.group(0))

    def test_the_storage_roots_follow_the_access_symbol(self):
        code = c_code(read("framework/compose/storage_mount.c"))
        self.assertIn("#ifdef CONFIG_CRUX_FRAMEWORK_ACCESS", code)
        self.assertNotIn("CONFIG_CRUX_WEB_MANAGEMENT", code)


class Start(unittest.TestCase):
    def test_the_step_table_names_device_services_when_web_management_is_off(self):
        code = c_code(read("framework/src/framework.c"))
        table = code[code.index("static const startup_step_t steps[]"):]
        table = table[:table.index("\n};")]
        self.assertRegex(table, r'#ifdef CONFIG_CRUX_FRAMEWORK_MANAGEMENT\s*\{\{"web management",')
        self.assertRegex(table, r'#elif defined\(CONFIG_CRUX_FRAMEWORK_ACCESS\)\s*'
                                r'\{\{"device services",')

    def test_the_framework_reports_web_health_only_with_web_management(self):
        code = c_code(read("framework/src/framework.c"))
        phase = code[code.index("static int phase_management"):]
        phase = phase[:phase.index("\n}\n")]
        position = phase.index("SERVICE_WEB")
        self.assertGreater(phase.rfind("#ifdef CONFIG_CRUX_FRAMEWORK_MANAGEMENT", 0, position),
                           phase.rfind("#endif", 0, position))


class SerialOnlyScenario(unittest.TestCase):
    def test_the_scenario_turns_web_management_off_and_the_console_on(self):
        values = conf_values(f"{SCENARIO}/prj.conf")
        for key in ("CONFIG_CRUX_FRAMEWORK", "CONFIG_CRUX_ACCESS", "CONFIG_CRUX_CONFIG_SERVICE",
                    "CONFIG_CRUX_MGMT_STATUS", "CONFIG_CRUX_CLI_CONSOLE"):
            self.assertEqual("y", values.get(key), key)
        for key in ("CONFIG_CRUX_TLS_CERTIFICATE", "CONFIG_CRUX_WEB", "CONFIG_CRUX_WEB_SESSION",
                    "CONFIG_CRUX_WEB_MANAGEMENT", "CONFIG_TLS_CREDENTIALS"):
            self.assertNotEqual("y", values.get(key), key)

    def test_the_scenario_enables_psa_crypto_itself_without_the_tls_sockets(self):
        # In Zephyr the provider choice and MBEDTLS depend on PSA_CRYPTO, which the TLS socket
        # option selects (modules/mbedtls/Kconfig.psa.logic, subsys/net/lib/sockets/Kconfig). This
        # image has no TLS sockets, so without PSA_CRYPTO=y the Mbed provider has no effect and
        # CONFIG_CRUX_ACCESS refuses the configuration.
        values = conf_values(f"{SCENARIO}/prj.conf")
        self.assertNotEqual("y", values.get("CONFIG_NET_SOCKETS_SOCKOPT_TLS"))
        self.assertEqual("y", values.get("CONFIG_PSA_CRYPTO"))
        self.assertEqual("y", values.get("CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS"))

    def test_the_build_refuses_web_management_and_requires_access_and_the_console(self):
        cmake = read(f"{SCENARIO}/CMakeLists.txt")
        self.assertIn("NOT CONFIG_CRUX_FRAMEWORK_ACCESS", cmake)
        self.assertIn("NOT CONFIG_CRUX_FRAMEWORK_CLI_SERIAL", cmake)
        self.assertIn("CONFIG_CRUX_FRAMEWORK_MANAGEMENT", cmake)

    def test_the_scenario_sets_up_the_first_account_and_logs_in(self):
        code = c_code(read(f"{SCENARIO}/src/test_serial_only.c"))
        for text in ('"!setup"', '"account created"', '"setup not available"', '"login failed"',
                     '"phase device services ok"', '"phase command line ok"', '"status"',
                     'device.certificate', '"https management started"',
                     '"startup done phases=6 failed=0"'):
            self.assertIn(text, code)


class ParameterWithdrawal(unittest.TestCase):
    """Gap C20: when the framework releases the application's registrations, it withdraws the
    application's parameters from the configuration service (crux_config_service_disable()). The
    table stays borrowed for the program's life, because the service keeps pointing at it."""

    def test_the_port_declares_the_withdrawal(self):
        code = c_code(read("framework/src/management_port.h"))
        self.assertRegex(code, r"management_port_status_t\s+crux_framework_mgmt_port_withdraw"
                               r"\(\s*const void \*parameters,\s*size_t parameter_count\s*\);")

    def test_the_zone_disables_each_parameter_and_keeps_a_busy_one_pending(self):
        code = c_code(read("framework/compose/access_start.c"))
        body = code[code.index("crux_framework_mgmt_port_withdraw("):]
        body = body[:body.index("\n}\n")]
        self.assertIn("crux_config_service_disable(", body)
        self.assertIn("CRUX_CONFIG_SERVICE_ERR_NOT_FOUND", body)
        self.assertIn("CRUX_CONFIG_SERVICE_ERR_BUSY", body)
        self.assertIn("MANAGEMENT_PORT_ERR_NOT_READY", body)
        self.assertNotRegex(body, r"\bfree\(|memset\(")

    def test_the_framework_withdraws_after_a_release_and_retries_on_its_tick(self):
        code = c_code(read("framework/src/framework.c"))
        self.assertIn("crux_framework_mgmt_port_withdraw(", code)
        withdraw = code[code.index("static void withdraw_released_parameters"):]
        withdraw = withdraw[:withdraw.index("\n}\n")]
        self.assertIn("crux_framework_contract_items_available(", withdraw)
        tick = code[code.index("static void supervisor_tick"):]
        tick = tick[:tick.index("\n}\n")]
        self.assertIn("withdraw_released_parameters()", tick)
        work = code[code.index("static void application_work"):]
        work = work[:work.index("\n}\n")]
        self.assertIn("withdraw_released_parameters()", work)

    def test_the_port_reports_that_the_configuration_service_holds_the_table(self):
        # A later step of the services part can refuse after the configuration service took the
        # table, so the aggregate result of the part cannot say whether a withdrawal is needed.
        code = c_code(read("framework/src/management_port.h"))
        self.assertRegex(code, r"bool\s+crux_framework_mgmt_port_config_started\(void\);")
        zone = c_code(read("framework/compose/access_start.c"))
        body = zone[zone.index("bool crux_framework_mgmt_port_config_started(void)"):]
        body = body[:body.index("\n}\n")]
        self.assertIn("atomic_load(&configuration_started)", body)

    def test_the_framework_keeps_the_table_whenever_the_configuration_service_took_it(self):
        code = c_code(read("framework/src/framework.c"))
        phase = code[code.index("static int phase_management"):]
        phase = phase[:phase.index("\n}\n")]
        given = phase.index("atomic_store(&parameters_given, true)")
        condition = phase[phase.rindex("if (", 0, given):given]
        self.assertIn("crux_framework_mgmt_port_config_started()", condition)
        self.assertNotIn("management_services_started", condition)

    def test_the_status_refused_scenario_withdraws_after_a_failed_start(self):
        cmake = cmake_code(read(f"{SCENARIO}/CMakeLists.txt"))
        self.assertIn("src/test_status_refused.c", cmake)
        self.assertIn("-Wl,--wrap=crux_mgmt_status_start", cmake)
        harness = read(f"{SCENARIO}/testcase.yaml")
        self.assertIn("crux.framework.native_sim.serial_only.status_refused", harness)
        self.assertIn("CRUX_SERIAL_ONLY_SCENARIO=status_refused", harness)
        self.assertIn("CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG=y", harness)
        code = c_code(read(f"{SCENARIO}/src/test_status_refused.c"))
        for text in ("__wrap_crux_mgmt_status_start(", "crux_app_parameters_register(",
                     "crux_config_service_try_read(", "CRUX_CONFIG_SERVICE_ERR_NOT_FOUND",
                     '"phase device services failed"', '"application parameters withdrawn"'):
            self.assertIn(text, code)

    def test_the_application_scenario_reads_the_released_parameter_as_missing(self):
        source = read("tests/framework/application/src/test_application.c")
        self.assertIn('crux_config_service_try_read("fixture.period"', source)
        self.assertIn("CRUX_CONFIG_SERVICE_ERR_NOT_FOUND", source)
        self.assertIn("status != 404", source)
        self.assertIn("application scenario: the configuration service answers the released "
                      "parameter as missing", read("tests/framework/application/testcase.yaml"))


IDENTITY_SCENARIO = "tests/framework/identity_required"


class RequireExistingIdentity(unittest.TestCase):
    """Gap C9 and specification section 5.5: with the framework option
    CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY, the TLS certificate start runs with Crux's
    require_existing_identity, so a volume without the device identity is refused, nothing is
    written to the credential store, and the boot enters safe mode. Without the option the start
    makes a missing identity, as before."""

    def test_the_option_needs_web_management_and_supervision_and_is_off_by_default(self):
        entry = kconfig_entry("CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY")
        self.assertIn("bool ", entry)
        # Zephyr's Kconfig tips ("Redundant defaults"): a bool symbol is off without a default.
        self.assertNotRegex(entry, re.compile(r"^\s*default\b", re.MULTILINE))
        needed = depends(entry)
        self.assertRegex(needed, r"\bCRUX_FRAMEWORK_MANAGEMENT\b")
        self.assertRegex(needed, r"\bCRUX_FRAMEWORK_SUPERVISION\b")

    def test_the_port_carries_the_option_and_reports_a_missing_identity(self):
        code = c_code(read("framework/src/management_port.h"))
        config = code[code.index("typedef struct {", code.index("management_port_thread_t")):]
        config = config[:config.index("} management_port_config_t;")]
        self.assertRegex(config, r"\bbool require_existing_identity;")
        self.assertRegex(code, r"bool\s+crux_framework_mgmt_port_identity_absent\(void\);")

    def test_the_zone_passes_the_option_to_crux_and_names_no_framework_symbol(self):
        web = c_code(read("framework/compose/management_start.c"))
        self.assertIn(".require_existing_identity = require_existing_identity", web)
        self.assertIn("CRUX_TLS_CERTIFICATE_ERR_NO_IDENTITY", web)
        self.assertIn('"identity missing"', web)
        self.assertRegex(web, r"bool crux_framework_mgmt_port_identity_absent\(void\)")
        self.assertNotIn("CONFIG_CRUX_FRAMEWORK", web)
        access = c_code(read("framework/compose/access_start.c"))
        self.assertIn("crux_framework_web_certificate_start(config->require_existing_identity)", access)

    def test_the_framework_sets_the_option_and_enters_safe_mode_before_the_event(self):
        code = c_code(read("framework/src/framework.c"))
        config = code[code.index("static management_port_config_t management_config"):]
        config = config[:config.index("\n}\n")]
        self.assertRegex(config, r"#ifdef CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY\s*"
                                 r"config\.require_existing_identity = true;")
        phase = code[code.index("static int phase_storage_and_access"):]
        phase = phase[:phase.index("\n}\n")]
        missing = phase.index("crux_framework_mgmt_port_identity_absent()")
        self.assertLess(missing, phase.index("atomic_store(&fw.safe_mode, true)"))
        self.assertLess(phase.index("atomic_store(&fw.safe_mode, true)"),
                        phase.index("FRAMEWORK_EVENT_SAFE_MODE"))
        self.assertIn('"device identity missing: safe mode for this boot"', phase)

    def test_a_core_part_that_did_not_finish_also_enters_safe_mode(self):
        # Fail closed: without a finished core part (an unusable credential store, for example) the
        # identity was never checked, so the boot cannot treat it as present.
        code = c_code(read("framework/src/framework.c"))
        phase = code[code.index("static int phase_storage_and_access"):]
        phase = phase[:phase.index("\n}\n")]
        guard = phase.index("#ifdef CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY")
        block = phase[guard:phase.index("#endif", guard)]
        self.assertRegex(block, r"\(!core_started \|\| !crux_framework_mgmt_port_presence_known\(\)\)")
        self.assertIn('"device identity not established: safe mode for this boot"', block)
        self.assertLess(block.index("!core_started"), block.index("atomic_store(&fw.safe_mode, true)"))
        self.assertLess(guard, phase.index("application_present()"))

    def test_an_identity_check_that_could_not_read_the_store_is_not_known(self):
        # Fail closed: a TLS certificate start that ended before it found both records (a store read
        # error, a lock that could not be made) leaves the identity's presence unknown. Only a
        # result that the start gives after it found both records counts as known.
        port = c_code(read("framework/src/management_port.h"))
        self.assertRegex(port, r"bool\s+crux_framework_mgmt_port_presence_known\(void\);")
        web = c_code(read("framework/compose/management_start.c"))
        states = web[web.index("CERTIFICATE_NOT_STARTED = 0"):web.index("} certificate_state_t;")]
        self.assertTrue(states.rstrip().rstrip(",").endswith("CERTIFICATE_UNREAD"), states)
        mapping = web[web.index("static certificate_state_t refused_state("):]
        mapping = mapping[:mapping.index("\n}\n")]
        found = mapping[:mapping.index("CERTIFICATE_REFUSED")]
        for result in ("CRUX_TLS_CERTIFICATE_ERR_INVALID:", "CRUX_TLS_CERTIFICATE_ERR_MALFORMED",
                       "CRUX_TLS_CERTIFICATE_ERR_KEY_MISMATCH"):
            self.assertIn(result, found, result)
        for result in ("CRUX_TLS_CERTIFICATE_ERR_STORE", "CRUX_TLS_CERTIFICATE_ERR_NOT_READY",
                       "CRUX_TLS_CERTIFICATE_ERR_CRYPTO", "CRUX_TLS_CERTIFICATE_ERR_TOO_LARGE"):
            self.assertNotIn(result, mapping, result)
        self.assertIn("CRUX_TLS_CERTIFICATE_ERR_NO_IDENTITY", mapping)
        self.assertIn("return CERTIFICATE_UNREAD;", mapping)
        known = web[web.index("bool crux_framework_mgmt_port_presence_known(void)"):]
        known = known[:known.index("\n}\n")]
        self.assertIn("CERTIFICATE_NOT_STARTED", known)
        self.assertIn("CERTIFICATE_UNREAD", known)
        self.assertIn('"refused"', web[web.index("crux_framework_mgmt_port_certificate("):])

    def test_the_certificate_unread_scenario_holds_the_application(self):
        cmake = cmake_code(read(f"{IDENTITY_SCENARIO}/CMakeLists.txt"))
        self.assertIn("src/test_certificate_unread.c", cmake)
        harness = read(f"{IDENTITY_SCENARIO}/testcase.yaml")
        self.assertIn("crux.framework.native_sim.identity_required.certificate_unread", harness)
        self.assertIn("CRUX_IDENTITY_SCENARIO=certificate_unread", harness)
        code = c_code(read(f"{IDENTITY_SCENARIO}/src/test_certificate_unread.c"))
        for text in ("__wrap_crux_tls_certificate_start(", "CRUX_TLS_CERTIFICATE_ERR_STORE",
                     '"device identity not established: safe mode for this boot"',
                     '"application held: safe mode"', '"phase storage access ok"'):
            self.assertIn(text, code)

    def test_the_store_unusable_scenario_holds_the_application(self):
        cmake = cmake_code(read(f"{IDENTITY_SCENARIO}/CMakeLists.txt"))
        self.assertIn("src/test_store_unusable.c", cmake)
        self.assertIn("-Wl,--wrap=crux_credential_start", cmake)
        harness = read(f"{IDENTITY_SCENARIO}/testcase.yaml")
        self.assertIn("crux.framework.native_sim.identity_required.store_unusable", harness)
        self.assertIn("CRUX_IDENTITY_SCENARIO=store_unusable", harness)
        code = c_code(read(f"{IDENTITY_SCENARIO}/src/test_store_unusable.c"))
        for text in ("__wrap_crux_credential_start(", "CRUX_CREDENTIAL_ERR_UNUSABLE",
                     '"device identity not established: safe mode for this boot"',
                     '"application held: safe mode"', '"management start refused at credential store"'):
            self.assertIn(text, code)

    def test_the_scenario_turns_the_option_on_with_web_management(self):
        values = conf_values(f"{IDENTITY_SCENARIO}/prj.conf")
        for key in ("CONFIG_CRUX_FRAMEWORK", "CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY",
                    "CONFIG_CRUX_TLS_CERTIFICATE", "CONFIG_CRUX_WEB_MANAGEMENT",
                    "CONFIG_CRUX_CLI_CONSOLE"):
            self.assertEqual("y", values.get(key), key)
        cmake = read(f"{IDENTITY_SCENARIO}/CMakeLists.txt")
        self.assertIn("NOT CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY", cmake)
        self.assertIn("crux.framework.native_sim.identity_required",
                      read(f"{IDENTITY_SCENARIO}/testcase.yaml"))

    def test_the_scenario_shows_the_refusal_an_empty_store_and_safe_mode(self):
        code = c_code(read(f"{IDENTITY_SCENARIO}/src/test_identity_required.c"))
        for text in ('"device identity missing: safe mode for this boot"',
                     "CRUX_TLS_CERTIFICATE_ERR_NO_IDENTITY", "require_existing_identity",
                     "CRUX_CREDENTIAL_STATE_EMPTY", "crux_credential_store_get_info(",
                     "crux_tls_certificate_fingerprint(", "CRUX_TLS_CERTIFICATE_ERR_NOT_READY",
                     '"https management started"', "device.safe_mode", "identity missing",
                     '"!setup"'):
            self.assertIn(text, code)


STORAGE_SCENARIO = "tests/framework/storage"


class ConfigurationSaving(unittest.TestCase):
    """Gap C22: with a Settings File selection of Crux Configuration, the composition zone calls
    crux_config_zephyr_init() from <crux/configuration_zephyr.h> after the volume is mounted and its
    roots are bound and after the credential store, where a reset by the input ends the start, before the
    application's init loads a parameter and before the configuration service starts. FatFs images have no Settings File selection and keep the interim state of C4."""

    def test_the_zone_initialises_saving_only_with_a_settings_file_selection(self):
        code = c_code(read("framework/compose/access_start.c"))
        include = code.index("#include <crux/configuration_zephyr.h>")
        guard = code.rfind("#ifdef CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER", 0, include)
        self.assertGreater(guard, code.rfind("#endif", 0, include))
        core = code[code.index("management_port_status_t crux_framework_mgmt_port_core_start("):]
        core = core[:core.index("\n}\n")]
        init = core.index("crux_config_zephyr_init()")
        self.assertGreater(init, core.index("crux_framework_storage_port_store_bind()"))
        self.assertGreater(init, core.index("crux_framework_storage_port_app_bind("))
        self.assertGreater(init, core.index("crux_credential_start("))
        # An unusable store ends the core part only after saving has started, as before.
        self.assertLess(init, core.index('failed("credential store")'))
        guard = core.rfind("#ifdef CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER", 0, init)
        self.assertGreater(guard, core.rfind("#endif", 0, init))

    def test_the_zone_links_the_composition_target_only_with_a_settings_file_selection(self):
        compose = cmake_code(read("framework/compose/CMakeLists.txt"))
        block = re.search(r"if\(CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER\)(.*?)endif\(\)", compose,
                          re.DOTALL)
        self.assertIsNotNone(block)
        self.assertIn("crux::configuration_zephyr", block.group(1))
        self.assertEqual(1, compose.count("crux::configuration_zephyr"))

    def test_the_boundary_allows_the_header(self):
        # The SSH composition interface joined the list later; test_framework_ssh.py checks it.
        text = read("scripts/framework/check_boundary.py")
        allowed = text[text.index("COMPOSITION_CRUX_HEADERS = frozenset("):]
        allowed = allowed[:allowed.index(")\n")]
        self.assertIn('"crux/configuration_zephyr.h"', allowed)

    def test_the_storage_scenario_saves_a_parameter_and_reads_it_after_a_restart(self):
        values = conf_values(f"{STORAGE_SCENARIO}/prj.conf")
        self.assertEqual("y", values.get("CONFIG_CRUX_CONFIGURATION_SETTINGS_FILE_ANY_FS"))
        self.assertEqual("y", values.get("CONFIG_SETTINGS_FILE"))
        code = c_code(read(f"{STORAGE_SCENARIO}/src/test_storage.c"))
        for text in ("crux_config_service_update(", "crux_config_service_save(",
                     "crux_app_parameters_register(", "crux_config_load(", "CRUX_CONFIG_OK",
                     "CRUX_CONFIG_DEFAULT_MISSING", "sys_reboot(SYS_REBOOT_COLD)", "boot_4()"):
            self.assertIn(text, code)
        harness = read(f"{STORAGE_SCENARIO}/testcase.yaml")
        lines = [line.strip().strip('"') for line in re.findall(r'^\s*- "(.*)"$', harness, re.M)]
        expected = ["storage scenario: parameter saved before a restart", "storage scenario boot 4",
                    "storage scenario: the saved parameter kept its value after the restart",
                    "storage scenario done"]
        positions = [lines.index(line) for line in expected]
        self.assertEqual(sorted(positions), positions)
        self.assertEqual(len(lines) - 1, positions[-1])


class PasswordEchoCheck(unittest.TestCase):
    """The console scenarios fail when the console echoes any word of a typed password. That check
    is exact only if no word of a password occurs in what the console writes, so each word is kept
    out of every text the scenario expects from the console."""

    SOURCES = (f"{SCENARIO}/src/test_serial_only.c",
               f"{IDENTITY_SCENARIO}/src/test_identity_required.c")

    @staticmethod
    def passwords(code):
        return dict(re.findall(r'^#define (\w*PASSWORD) "([^"]*)"$', code, flags=re.MULTILINE))

    def test_each_password_is_checked_word_by_word_on_every_console_read(self):
        for source in self.SOURCES:
            code = c_code(read(source))
            names = self.passwords(code)
            self.assertTrue(names, source)
            drain = code[code.index("static void console_drain(void)"):]
            drain = drain[:drain.index("\n}\n")]
            for name in names:
                self.assertIn(f"check_not_echoed({name})", drain, f"{source}: {name}")
            self.assertNotRegex(code, r"PASSWORD_START", source)

    def test_no_word_of_a_password_occurs_in_a_text_the_scenario_expects(self):
        for source in self.SOURCES:
            code = c_code(read(source))
            words = {word for value in self.passwords(code).values() for word in value.split()}
            body = re.sub(r"^#define \w*PASSWORD\w* \"[^\"]*\"$", " ", code, flags=re.MULTILINE)
            for literal in re.findall(r'"((?:[^"\\]|\\.)*)"', body):
                for word in words:
                    self.assertNotIn(word, literal, f"{source}: {word!r} is in {literal!r}")


if __name__ == "__main__":
    unittest.main()
