# SPDX-License-Identifier: Apache-2.0
"""Checks of the framework's file log, CRUX_FRAMEWORK_LOG_FILE of framework/Kconfig.

What each part does is in the host tests test_log_file_start.c, test_log_file_commands.c,
test_storage_logs.c and test_file_area_start.c. This file holds the defaults of the symbols and the
order in which framework.c and the Access start call the parts, which no host test compiles.
"""

import pathlib
import re
import sys
import tempfile
import unittest

from test_framework_ssh import ROOT, c_code, cmake_code, function_body, guarded, read

sys.path.insert(0, str(ROOT / "tests" / "build"))
from test_board_neutral_zephyr import KCONFIGLIB  # noqa: E402

LOG = "CRUX_LOG_FILE"
FRAMEWORK_LOG = "CRUX_FRAMEWORK_LOG_FILE"
RESERVE = "CRUX_FRAMEWORK_STORAGE_RESERVE_BYTES"
# The Crux and Zephyr symbols that framework/Kconfig reads here, as plain prompted symbols.
BASE = ("CRUX_TIME", "CRUX_LOGGING", "MULTITHREADING", "CRUX_ACCESS", "CRUX_CONFIG_SERVICE",
        "CRUX_MGMT_STATUS", "CRUX_SYSTEM", "FILE_SYSTEM", "TASK_WDT", "LOG_MODE_DEFERRED",
        "LOG_PROCESS_THREAD", "CRUX_FRAMEWORK")
SETTINGS = "CRUX_CONFIGURATION_SETTINGS_PROVIDER"
KEEP = "CRUX_FRAMEWORK_STORAGE_KEEP"
STUBS = tuple(name for name in BASE if name != "CRUX_FRAMEWORK") + (
    LOG, SETTINGS, "LOG_TIMESTAMP_USE_REALTIME", "TASK_WDT_HW_FALLBACK", "CRUX_FILE_SERVICE")


@unittest.skipUnless(KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class Defaults(unittest.TestCase):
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

    def assertLog(self, kconf, built, started):
        self.assertEqual("y" if built else "n", kconf.syms[LOG].str_value)
        self.assertEqual("y" if started else "n", kconf.syms[FRAMEWORK_LOG].str_value)
        self.assertEqual("262144" if started else "", kconf.syms[RESERVE].str_value)

    def test_it_is_on_where_the_volume_and_the_settings_persist(self):
        self.assertLog(self.kconf(KEEP, SETTINGS), True, True)

    def test_it_is_off_where_one_of_them_does_not(self):
        for enabled in ((), (KEEP,), (SETTINGS,)):
            with self.subTest(enabled=enabled):
                self.assertLog(self.kconf(*enabled), False, False)

    def test_a_product_can_decide_otherwise(self):
        self.assertLog(self.kconf(KEEP, SETTINGS, **{LOG: "n"}), False, False)
        self.assertLog(self.kconf(LOG), True, True)
        self.assertLog(self.kconf(LOG, **{FRAMEWORK_LOG: "n"}), True, False)

    def test_the_default_leaves_out_what_the_file_log_refuses(self):
        for name, value in (("LOG_MODE_DEFERRED", "n"), ("LOG_PROCESS_THREAD", "n"),
                            ("LOG_TIMESTAMP_USE_REALTIME", "y")):
            with self.subTest(name=name):
                self.assertLog(self.kconf(KEEP, SETTINGS, **{name: value}), False, False)

    def test_an_image_without_supervision_or_access_has_no_file_log_of_the_framework(self):
        for name in ("CRUX_FRAMEWORK_SUPERVISION", "CRUX_FRAMEWORK_ACCESS"):
            with self.subTest(name=name):
                self.assertLog(self.kconf(LOG, **{name: "n"}), True, False)


class Build(unittest.TestCase):
    def test_the_sources_are_built_under_the_symbol(self):
        framework = cmake_code(read("framework/CMakeLists.txt"))
        block = re.search(rf"if\(CONFIG_{FRAMEWORK_LOG}\)(.*?)\n\s*endif\(\)", framework, re.DOTALL)
        self.assertIsNotNone(block)
        self.assertIn("framework/src/log_file_start.c", block.group(1))
        self.assertIn("crux::log_file", block.group(1))
        compose = cmake_code(read("framework/compose/CMakeLists.txt"))
        block = re.search(rf"if\(CONFIG_{FRAMEWORK_LOG} AND CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI\)"
                          r"(.*?)\nendif\(\)", compose, re.DOTALL)
        self.assertIsNotNone(block)
        self.assertIn("log_file_record.c", block.group(1))
        self.assertIn("framework/src/log_file_commands.c", block.group(1))
        self.assertIn("CRUX_CLI_MODULE(crux_framework_log, crux_framework_log_file_commands);",
                      c_code(read("framework/compose/log_file_record.c")))


class Wiring(unittest.TestCase):
    def setUp(self):
        self.code = c_code(read("framework/src/framework.c"))
        self.access = c_code(read("framework/compose/access_start.c"))

    def assertGuarded(self, text, position):
        self.assertTrue(guarded(text, position, f"CONFIG_{FRAMEWORK_LOG}"))

    def test_it_starts_after_the_volume_and_the_settings_also_in_safe_mode(self):
        phase = function_body(self.code, "static int phase_storage_and_access(void)")
        self.assertIn("crux_framework_log_file_start(&boot, core_started);",
                      function_body(self.code, "static void start_log_file(void)"))
        start = phase.index("start_log_file();")
        self.assertGuarded(phase, start)
        self.assertGreater(start, phase.index("crux_framework_mgmt_port_core_start(&config)"))
        self.assertNotIn("safe_mode", phase[:start])

    def test_its_settings_join_the_table_of_the_configuration_service(self):
        phase = function_body(self.code, "static int phase_management(void)")
        own = phase.index("crux_framework_log_file_table(")
        self.assertGuarded(phase, own)
        self.assertGreater(own, phase.index("crux_framework_network_table("))
        self.assertLess(own, phase.index("crux_framework_mgmt_port_services_start(&config)"))

    def test_an_application_leaves_room_for_them(self):
        register = function_body(self.code, "crux_app_result_t crux_app_parameters_register(")
        self.assertIn("count > PARAMETERS_APPLICATION_MAX - PARAMETERS_LOG_FILE", register)
        position = self.code.index("#define PARAMETERS_LOG_FILE LOG_FILE_SETTINGS")
        self.assertGuarded(self.code, position)

    def test_the_access_start_binds_the_root_without_stopping_at_a_failure(self):
        core = function_body(self.access,
                             "management_port_status_t crux_framework_mgmt_port_core_start(")
        bind = core.index("crux_framework_storage_port_logs_bind(config->log_files, "
                          "config->log_file_bytes)")
        self.assertIn("config->log_files > 0u &&", core[bind - 60:bind])
        self.assertIn("note(CRUX_LOG_ERROR,", core[bind:bind + 200])
        self.assertLess(bind, core.index("crux_config_zephyr_init()"))
        config = function_body(self.code, "static management_port_config_t management_config(void)")
        self.assertGuarded(config, config.index("config.log_files = CONFIG_CRUX_LOG_FILE_FILES;"))
        self.assertIn("config.log_file_bytes = CONFIG_CRUX_LOG_FILE_FILE_BYTES;", config)

    def test_only_a_role_that_manages_accounts_gains_log_read(self):
        table = self.access[self.access.index("log_grants[] = {"):]
        table = table[:table.index("};")]
        self.assertEqual([("MANAGEMENT_PERMISSION_ACCESS_MANAGE", "FILE_AREA_PORT_PERMISSION_LOG_READ")],
                         re.findall(r"\{\s*(\w+)\s*,\s*(\w+)\s*\}", table))
        build = function_body(self.access, "static void add_permissions(")
        self.assertRegex(build, r"if \(config->log_files > 0u\) \{\s*added_count \+=\s*"
                                r"crux_framework_mgmt_grants_for\(role, log_grants, LOG_GRANTS,")
        self.assertIn('#define FILE_AREA_PORT_PERMISSION_LOG_READ "log.read"',
                      read("framework/src/file_area_port.h"))

    def test_the_events_of_the_commands_are_declared(self):
        for entry in ('{FRAMEWORK_EVENT_LOG_CHANGED, "log.setting_changed", CRUX_SECURITY_EVENT_CHANGE}',
                      '{FRAMEWORK_EVENT_LOG_CLEARED, "log.files_cleared", CRUX_SECURITY_EVENT_CHANGE}'):
            self.assertIn(entry, self.access)

    def test_a_factory_reset_stops_the_file_log_and_removes_its_files(self):
        reset = function_body(self.code, "static management_port_status_t factory_reset(void)")
        close = reset.index("!crux_framework_log_file_close()")
        self.assertGuarded(reset, close)
        self.assertGreater(close, reset.index("crux_framework_ssh_port_stop()"))
        self.assertLess(reset.index("return MANAGEMENT_PORT_ERR_STEP_FAILED;", close),
                        reset.index("crux_framework_mgmt_port_factory_reset()"))
        # In every image with Access, as the other two roots.
        removal = function_body(c_code(read("framework/src/reset_erase.c")),
                                "reset_erase_stop_t crux_framework_reset_erase(")
        logs = removal.index("STORAGE_PORT_LOGS_ROOT")
        self.assertGreater(logs, removal.index("STORAGE_PORT_FILES_ROOT"))
        self.assertLess(logs, removal.index("port->remove_settings("))
        self.assertLess(logs, removal.index("port->erase_store("))
        self.assertNotIn("#if", removal)

    def test_a_factory_reset_goes_on_when_the_kept_ram_cannot_be_erased_and_ends_as_failed(self):
        # A memory that fails for good must not block every factory reset, and must not hide in it.
        erase = function_body(self.code, "static bool erase_kept_ram(void)")
        calls = (("crux_log_file_erase_kept() != CRUX_OK", f"CONFIG_{FRAMEWORK_LOG}"),
                 ("!crux_framework_crash_port_erase()", "CONFIG_CRUX_FRAMEWORK_CRASH_RECORD"))
        for call, symbol in calls:
            with self.subTest(call=call):
                position = erase.index(call)
                self.assertTrue(guarded(erase, position, symbol))
                self.assertRegex(erase[position:], r"\A[^}]*say\(CRUX_LOG_ERROR,[^}]*erased = false;")
        self.assertEqual(1, erase.count("return"))
        self.assertNotIn("nothing was removed", erase)
        reset = function_body(self.code, "static management_port_status_t factory_reset(void)")
        kept = reset.index("const bool erased = erase_kept_ram();")
        self.assertGreater(kept, reset.index("!crux_framework_log_file_close()"))
        self.assertLess(kept, reset.index("crux_framework_mgmt_port_factory_reset()"))
        self.assertRegex(reset, r"return result == MANAGEMENT_PORT_OK && !erased\s*"
                                r"\? MANAGEMENT_PORT_ERR_STEP_FAILED\s*: result;")

    def test_a_planned_reset_writes_what_waits_last(self):
        planned = function_body(self.code, "void crux_framework_control_planned_reset(void)")
        sync = planned.index("crux_framework_log_file_sync();")
        self.assertGuarded(planned, sync)
        self.assertGreater(sync, planned.index("say_factory_reset(factory_reset());"))

    def test_the_reboot_thread_has_time_for_it(self):
        code = c_code(read("framework/ports/zephyr/reboot_zephyr.c"))
        self.assertGuarded(code, code.index("#define REBOOT_LOG_SYNC_MS LOG_FILE_SYNC_MS"))
        self.assertRegex(code, r"#define REBOOT_RELOAD_MS[^\n]*(\\\n[^\n]*)*REBOOT_LOG_SYNC_MS")
        self.assertGuarded(code, code.index("#define REBOOT_LOG_CLOSE_MS LOG_FILE_CLOSE_MS"))
        self.assertRegex(code, r"#define REBOOT_RELOAD_MS[^\n]*(\\\n[^\n]*)*REBOOT_LOG_CLOSE_MS")


if __name__ == "__main__":
    unittest.main()
