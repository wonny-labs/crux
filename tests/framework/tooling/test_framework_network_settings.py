# SPDX-License-Identifier: Apache-2.0
"""Checks of the network settings in the framework.

The framework symbol CRUX_FRAMEWORK_NETWORK_SETTINGS of framework/Kconfig takes the network settings
service of Crux into the start: the boot call after the core part, the five parameters in the
configuration table, the worker with its task watchdog channel, the permissions of the roles, the
address of the HTTPS listener and the wait before a restart. The decisions are host tested
(tests/framework/host/test_network_settings_start.c); this file holds the wiring and the build
refusals, and the native_sim scenario tests/framework/network_settings runs the whole on Linux.
"""

import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
CHECK = ROOT / "framework" / "cmake" / "network_settings.cmake"


def read(path):
    return (ROOT / path).read_text()


def c_code(text):
    """C text without its comments, on single spaces."""
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", " ", text)


def body(code, signature):
    found = code[code.index(signature):]
    return found[:found.index("\n}\n")]


def kconfig_entry(name):
    match = re.search(rf"^config {name}\n(.*?)(?=^\S)", read("framework/Kconfig"),
                      flags=re.DOTALL | re.MULTILINE)
    assert match, f"framework/Kconfig has no config {name}"
    return match.group(1)


class Kconfig(unittest.TestCase):
    def test_it_is_a_service_on_by_default_when_its_symbols_are_on(self):
        entry = kconfig_entry("CRUX_FRAMEWORK_NETWORK_SETTINGS")
        self.assertIn("\tdefault y\n", entry)
        needed = " ".join(re.findall(r"^\tdepends on (.*)$", entry, flags=re.MULTILINE))
        for symbol in ("CRUX_FRAMEWORK_SUPERVISION", "CRUX_FRAMEWORK_ACCESS", "CRUX_NETWORK_SETTINGS",
                       "!CRUX_NETWORK_SETTINGS_NO_APPLY", "CRUX_CONFIGURATION_SETTINGS_PROVIDER",
                       "NET_CONFIG_SETTINGS", "NET_NATIVE_IPV4", "!NET_IPV4_AUTO"):
            self.assertIn(symbol, needed.split(), symbol)

    def test_an_image_with_the_dhcp_client_needs_the_choice_of_dhcp(self):
        # A client that the network settings do not know would add a second address.
        self.assertIn("\tdepends on !NET_DHCPV4 || CRUX_NETWORK_SETTINGS_DHCP\n",
                      kconfig_entry("CRUX_FRAMEWORK_NETWORK_SETTINGS"))

    def test_it_selects_the_apply_port_of_the_default_interface(self):
        self.assertIn("\tselect CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR\n",
                      kconfig_entry("CRUX_FRAMEWORK_NETWORK_SETTINGS"))

    def test_the_worker_runs_in_the_device_management_band_by_default(self):
        entry = re.search(r"^config CRUX_NETWORK_SETTINGS_WORKER_PRIORITY\n(.*?)(?=^\S)",
                          read("zephyr/Kconfig"), flags=re.DOTALL | re.MULTILINE).group(1)
        self.assertEqual(["11 if CRUX_FRAMEWORK_NETWORK_SETTINGS", "6"],
                         re.findall(r"^\tdefault (.*)$", entry, flags=re.MULTILINE))

    def test_the_applications_share_of_the_channels_stays(self):
        text = read("framework/Kconfig")
        block = text[text.index("configdefault TASK_WDT_CHANNELS\n"):]
        defaults = re.findall(r"^\tdefault (\d+) if (\w+)$", block[:block.index("\n\n")], flags=re.MULTILINE)
        self.assertEqual([("13", "CRUX_FRAMEWORK_NETWORK_SETTINGS"), ("12", "CRUX_FRAMEWORK_SUPERVISION")],
                         defaults)


class Refusals(unittest.TestCase):
    """framework/cmake/network_settings.cmake, run by CMake itself."""

    GOOD = {
        "CONFIG_NET_CONFIG_MY_IPV4_ADDR": "192.0.2.1",
        "CONFIG_CRUX_FRAMEWORK_MANAGEMENT": "y",
        "CONFIG_CRUX_WEB_BIND_ADDRESS": "192.0.2.1",
        "CONFIG_CRUX_SSH": "y",
        "CONFIG_CRUX_SSH_BIND_ADDRESS": "",
    }

    def run_check(self, **changed):
        if shutil.which("cmake") is None:
            self.skipTest("cmake is not installed")
        values = {**self.GOOD, **changed}
        with tempfile.TemporaryDirectory() as folder:
            script = pathlib.Path(folder) / "check.cmake"
            script.write_text("".join(f'set({name} "{value}")\n' for name, value in values.items()
                                      if value is not None) +
                              f'include("{CHECK.as_posix()}")\ncrux_framework_network_settings_check()\n')
            done = subprocess.run(["cmake", "-P", str(script)], capture_output=True, text=True, check=False)
        return done.returncode, " ".join(done.stderr.split())

    def test_an_image_that_fits_builds(self):
        self.assertEqual((0, ""), self.run_check())

    def test_an_image_without_web_management_and_ssh_builds(self):
        self.assertEqual((0, ""), self.run_check(CONFIG_CRUX_FRAMEWORK_MANAGEMENT=None, CONFIG_CRUX_SSH=None,
                                                 CONFIG_CRUX_WEB_BIND_ADDRESS="127.0.0.1",
                                                 CONFIG_CRUX_SSH_BIND_ADDRESS=None))

    def test_no_default_address_is_refused(self):
        code, text = self.run_check(CONFIG_NET_CONFIG_MY_IPV4_ADDR="", CONFIG_CRUX_WEB_BIND_ADDRESS="")
        self.assertNotEqual(0, code)
        self.assertIn("CONFIG_NET_CONFIG_MY_IPV4_ADDR", text)

    def test_a_fixed_ssh_address_is_refused(self):
        code, text = self.run_check(CONFIG_CRUX_SSH_BIND_ADDRESS="192.0.2.1")
        self.assertNotEqual(0, code)
        self.assertIn("CONFIG_CRUX_SSH_BIND_ADDRESS", text)

    def test_a_web_address_that_is_not_the_default_one_is_refused(self):
        # The certificate names the web address, and the apply port removes every other address.
        code, text = self.run_check(CONFIG_CRUX_WEB_BIND_ADDRESS="0.0.0.0")
        self.assertNotEqual(0, code)
        self.assertIn("CONFIG_CRUX_WEB_BIND_ADDRESS", text)

    def test_dhcp_with_a_start_that_waits_for_the_network_is_refused(self):
        # Without a lease the application would never start.
        code, text = self.run_check(CONFIG_CRUX_NETWORK_SETTINGS_DHCP="y",
                                    CONFIG_CRUX_FRAMEWORK_PREREQUISITE_NETWORK="y")
        self.assertNotEqual(0, code)
        self.assertIn("CONFIG_CRUX_FRAMEWORK_PREREQUISITE_NETWORK=n", text)

    def test_either_one_alone_builds(self):
        self.assertEqual((0, ""), self.run_check(CONFIG_CRUX_NETWORK_SETTINGS_DHCP="y"))
        self.assertEqual((0, ""), self.run_check(CONFIG_CRUX_FRAMEWORK_PREREQUISITE_NETWORK="y"))

    SECOND = {
        "CONFIG_CRUX_NETWORK_SETTINGS_SECOND": "y",
        "CONFIG_NET_CONFIG_MY_IPV4_NETMASK": "255.255.255.0",
        "CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_ADDRESS": "198.18.0.1",
        "CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_NETMASK": "255.255.0.0",
    }

    def test_a_second_interface_in_a_network_of_its_own_builds(self):
        self.assertEqual((0, ""), self.run_check(**self.SECOND))
        # Without the option nobody reads the two addresses.
        self.assertEqual((0, ""), self.run_check(CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_ADDRESS="192.0.2.1"))

    def test_a_second_interface_without_an_address_is_refused(self):
        for address in ("", None, "198.18.0", "198.18.0.256", "198.18.0.010"):
            with self.subTest(address):
                code, text = self.run_check(**{**self.SECOND,
                                               "CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_ADDRESS": address})
                self.assertNotEqual(0, code)
                self.assertIn("CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_ADDRESS", text)

    def test_two_default_addresses_in_one_network_are_refused(self):
        # The wider of the two networks decides.
        for address, first, second in (("192.0.2.7", "255.255.255.0", "255.255.255.0"),
                                       ("192.0.9.7", "255.255.255.0", "255.255.0.0"),
                                       ("192.0.9.7", "255.255.0.0", "255.255.255.0"),
                                       ("192.0.2.130", "255.255.255.0", "255.255.255.128")):
            with self.subTest(address=address, first=first, second=second):
                code, text = self.run_check(**{**self.SECOND, "CONFIG_NET_CONFIG_MY_IPV4_NETMASK": first,
                                               "CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_ADDRESS": address,
                                               "CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_NETMASK": second})
                self.assertNotEqual(0, code)
                self.assertIn("CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_ADDRESS", text)
        self.assertEqual((0, ""), self.run_check(**{**self.SECOND,
                                                    "CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_ADDRESS": "192.0.3.7",
                                                    "CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_NETMASK":
                                                    "255.255.255.0"}))

    def test_the_framework_runs_the_check_and_builds_the_source(self):
        text = read("framework/CMakeLists.txt")
        block = text[text.index("if(CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS)"):]
        block = block[:block.index("endif()")]
        self.assertIn("framework/cmake/network_settings.cmake", block)
        self.assertIn("crux_framework_network_settings_check()", block)
        self.assertIn("framework/src/network_settings_start.c", block)
        self.assertIn("crux::network_settings", block)


class Start(unittest.TestCase):
    def setUp(self):
        self.code = c_code(read("framework/src/framework.c"))

    def test_the_boot_call_follows_a_successful_core_part(self):
        phase = body(self.code, "static int phase_storage_and_access(void)")
        boot = phase.index("crux_framework_network_boot(&network_defaults)")
        self.assertLess(phase.index("crux_framework_mgmt_port_core_start("), boot)
        self.assertRegex(phase, r"if \(core_started\) \{\s*crux_framework_network_boot\(")
        # Zephyr's DHCP client may run since before main(), so a failed core part ends it too.
        self.assertRegex(phase, r"\} else \{\s*crux_framework_network_boot_default\(&network_defaults\);")

    def test_the_defaults_are_those_of_zephyrs_network_configuration(self):
        block = self.code[self.code.index("network_defaults_t network_defaults = {"):]
        self.assertEqual(["CONFIG_NET_CONFIG_MY_IPV4_ADDR", "CONFIG_NET_CONFIG_MY_IPV4_NETMASK",
                          "CONFIG_NET_CONFIG_MY_IPV4_GW"],
                         re.findall(r"CONFIG_\w+", block[:block.index("};")]))

    def test_a_release_withdraws_the_applications_parameters_only(self):
        # The table of the service also holds the network settings, which outlive the application.
        phase = body(self.code, "static int phase_management(void)")
        kept = phase.index("const void *const application_parameters = config.parameters")
        joined = phase.index("crux_framework_network_table(")
        self.assertLess(kept, joined)
        self.assertLess(joined, phase.index("crux_framework_mgmt_port_services_start("))
        self.assertIn("given_parameters = application_parameters;", phase)
        self.assertNotIn("given_parameters = config.parameters", phase)

    def test_the_listener_gets_the_address_that_the_boot_applied(self):
        phase = body(self.code, "static int phase_management(void)")
        self.assertIn("config.listen_address = crux_framework_network_listen_address();", phase)
        web = c_code(read("framework/compose/management_start.c"))
        self.assertIn(".bind_address = config->listen_address", web)

    def test_the_log_names_the_address_that_listens(self):
        web = " ".join(c_code(read("framework/compose/management_start.c")).split())
        self.assertRegex(web, r"config->listen_address != NULL \? config->listen_address : "
                              r"CONFIG_CRUX_WEB_BIND_ADDRESS")

    def test_the_service_starts_after_crux_reboot_and_never_refuses_the_step(self):
        services = body(self.code, "static int start_after_events(void)")
        self.assertLess(services.index("crux_framework_compose_reboot_start()"),
                        services.index("crux_framework_network_start()"))
        self.assertIn("supervise_crux_thread(SERVICE_THREAD_NETWORK_SETTINGS)", services)
        self.assertRegex(services, r"return result;\s*$")
        self.assertIn("config.after_events = start_after_events;", self.code)

    def test_the_applications_table_leaves_room_for_the_five(self):
        register = body(self.code, "crux_app_result_t crux_app_parameters_register(")
        self.assertIn("count > PARAMETERS_APPLICATION_MAX", register)
        self.assertIn("#define PARAMETERS_APPLICATION_MAX NETWORK_SETTINGS_TABLE_ROOM", self.code)
        self.assertIn("#define PARAMETERS_APPLICATION_MAX ((size_t)CRUX_CONFIG_SERVICE_MAX)", self.code)

    def test_the_grants_join_the_one_list(self):
        config = body(self.code, "static management_port_config_t management_config(void)")
        self.assertIn("add_grants(&config, crux_framework_network_grants, NETWORK_SETTINGS_GRANTS);", config)

    def test_the_health_of_the_network_includes_the_settings(self):
        update = body(self.code, "static void update_network_health(void)")
        self.assertIn("crux_framework_network_health(health)", update)

    def test_the_lease_is_followed_where_the_health_is_set(self):
        update = body(self.code, "static void update_network_health(void)")
        self.assertLess(update.index("crux_framework_network_follow_lease()"),
                        update.index("crux_framework_network_health(health)"))


class SecondInterface(unittest.TestCase):
    """Its decisions are host tested (tests/framework/host/test_network_second_start.c), and the filter runs
    in tests/framework/network_second."""

    def setUp(self):
        self.code = c_code(read("framework/src/framework.c"))

    def test_each_boot_call_follows_the_one_of_the_first_interface(self):
        phase = body(self.code, "static int phase_storage_and_access(void)")
        second = phase.index("crux_framework_port2_boot(&network_second_defaults)")
        self.assertLess(phase.index("crux_framework_network_boot_default(&network_defaults)"), second)
        self.assertRegex(phase[:second], r"#ifdef CONFIG_CRUX_NETWORK_SETTINGS_SECOND\s*if \(core_started\) \{\s*$")
        self.assertRegex(phase, r"\} else \{\s*crux_framework_port2_boot_default\(&network_second_defaults\);")

    def test_the_supervisor_checks_the_leases_before_it_reads_them(self):
        tick = body(self.code, "static void supervisor_tick(uint64_t now_ms)")
        self.assertLess(tick.index("crux_framework_port2_follow(now_ms)"),
                        tick.index("update_network_health()"))

    def test_management_on_it_is_off_by_default_and_the_filter_is_its_opposite(self):
        entry = kconfig_entry("CRUX_FRAMEWORK_NETWORK_SECOND_MANAGEMENT")
        self.assertNotRegex(entry, r"(?m)^\tdefault y")
        self.assertIn("\tdepends on CRUX_FRAMEWORK_NETWORK_SETTINGS && CRUX_NETWORK_SETTINGS_SECOND\n", entry)
        entry = kconfig_entry("CRUX_FRAMEWORK_NETWORK_SECOND_FILTER")
        self.assertRegex(entry, r"^\tbool\n\tdefault y if !CRUX_FRAMEWORK_NETWORK_SECOND_MANAGEMENT\n")
        self.assertIn("\tselect CRUX_NETWORK_SETTINGS_SECOND_FILTER\n", entry)

    def test_the_framework_builds_the_source_under_its_symbol(self):
        text = read("framework/CMakeLists.txt")
        source = "framework/src/network_second_start.c"
        block = text[text.index("if(CONFIG_CRUX_NETWORK_SETTINGS_SECOND)"):]
        self.assertIn(source, block[:block.index("endif()")])
        self.assertEqual(1, text.count(source))


class Restart(unittest.TestCase):
    def test_a_restart_waits_for_a_save(self):
        code = c_code(read("framework/compose/supervision_start.c"))
        start = body(code, "int crux_framework_compose_reboot_start(void)\n{\n    static")
        self.assertRegex(code, r"wait_sources\[\] = \{\s*\{crux_framework_network_save_pending, NULL, true\},")
        self.assertIn(".wait_sources = WAIT_SOURCES", start)

    def test_the_worker_reports_to_its_own_channel(self):
        code = body(c_code(read("framework/compose/supervision_start.c")), "static void on_progress(")
        self.assertRegex(code, r"case CRUX_SERVICE_THREAD_NETWORK_SETTINGS_WORKER:\s*"
                               r"crux_framework_progress_report\(SERVICE_THREAD_NETWORK_SETTINGS\);")


class FactoryReset(unittest.TestCase):
    """The decision is host tested (tests/framework/host/test_configuration_close.c)."""

    def test_saving_ends_before_anything_is_removed(self):
        reset = body(c_code(read("framework/compose/access_start.c")),
                     "management_port_status_t crux_framework_mgmt_port_factory_reset(")
        closed = reset.index("crux_framework_configuration_close(service_table, service_table_count,")
        removal = "crux_framework_mgmt_port_reset_erase(false)"
        self.assertLess(closed, reset.index(removal))
        for call in ("crux_framework_root_reset(", "fs_unlink(", "crux_credential_erase"):
            self.assertNotIn(call, reset)
        self.assertRegex(reset, r"atomic_load\(&configuration_started\) &&\s*"
                                r"!crux_framework_configuration_close\(")
        self.assertIn("return MANAGEMENT_PORT_ERR_STEP_FAILED;", reset[closed:reset.index(removal)])

    def test_only_a_store_that_never_became_ready_in_this_boot_is_excused(self):
        code = c_code(read("framework/compose/access_start.c"))
        self.assertEqual(1, code.count("crux_config_zephyr_init()"))
        self.assertEqual(1, len(re.findall(r"saving_never_ready = ", code)))
        self.assertIn("saving_never_ready = saving != CRUX_CONFIG_OK;", code)
        self.assertRegex(code, r"service_table_count,\s*!saving_never_ready\)")

    def test_the_watchdog_channel_of_the_reboot_thread_covers_the_waits(self):
        """The sum of the waits of one call, from the sources that hold them."""
        def constant(path, name):
            found = re.search(rf"^#define {name}\s+\(?(\d+)u?\b", read(path), flags=re.MULTILINE)
            self.assertIsNotNone(found, name)
            return int(found.group(1))

        reboot = "components/reboot/src/reboot.c"
        thread = "framework/ports/zephyr/reboot_zephyr.c"
        call = sum(constant(reboot, f"CRUX_REBOOT_{name}_MS")
                   for name in ("WORKER_WAIT", "DELAY", "SETTLE_WAIT"))
        self.assertEqual(17000, call)
        self.assertGreaterEqual(constant(thread, "REBOOT_CALL_MS") - call, 13000)
        ssh = re.search(r"#ifdef CONFIG_CRUX_FRAMEWORK_SSH\n#define REBOOT_SSH_STOP_MS \((\d+)u \+ "
                        r"\(uint32_t\)CONFIG_CRUX_SSH_IO_TIMEOUT_MS\)", read(thread))
        drain = constant("components/ssh/ports/zephyr/crux_ssh_wolf_provider.c", "WOLF_DRAIN_MS")
        # An allowance: a product command over SSH that saves the configuration waits this long.
        save = constant("components/config_service/src/config_service_port.h",
                        "CRUX_CONFIG_SERVICE_SAVE_WAIT_MS")
        self.assertGreaterEqual(int(ssh.group(1)), save + drain)
        self.assertIn("#define REBOOT_FACTORY_RESET_MS (REBOOT_SSH_STOP_MS + CONFIGURATION_CLOSE_WAIT_MS)",
                      read(thread))
        # With the file log, the planned reset also waits for it (REBOOT_LOG_SYNC_MS), and a factory
        # reset for the end of its write (REBOOT_LOG_CLOSE_MS). With the crash records as files it waits
        # for the end of that store (REBOOT_CRASH_CLOSE_MS).
        self.assertRegex(read(thread), r"#define REBOOT_RELOAD_MS\s*\\\n\s*\(REBOOT_CALL_MS \+ REBOOT_PLANNED_STOP_MS "
                                       r"\+ REBOOT_FACTORY_RESET_MS \+ REBOOT_LOG_SYNC_MS \+\s*\\\n"
                                       r"\s*REBOOT_LOG_CLOSE_MS \+ REBOOT_CRASH_CLOSE_MS\)")

    def test_the_reboot_thread_has_the_stack_of_the_threads_that_save(self):
        thread = read("framework/ports/zephyr/reboot_zephyr.c")
        self.assertIn("#define REBOOT_STACK_BYTES CONFIG_CRUX_THREAD_STACK_BYTES\n", thread)

    def test_a_stack_below_the_floor_stops_the_build(self):
        """The symbol goes down to 1024, and the default without a console or web session is 4096."""
        thread = read("framework/ports/zephyr/reboot_zephyr.c")
        self.assertIn("#define REBOOT_STACK_FLOOR_BYTES 4096\n", thread)
        self.assertRegex(thread, r"BUILD_ASSERT\(REBOOT_STACK_BYTES >= REBOOT_STACK_FLOOR_BYTES,")
        entry = re.search(r"^config CRUX_THREAD_STACK_BYTES\n(.*?)(?=^\S)", read("zephyr/Kconfig"),
                          flags=re.DOTALL | re.MULTILINE).group(1)
        self.assertIn("\tdefault 4096\n", entry)

    def test_the_factory_reset_is_a_serial_command(self):
        """No SSH thread asks for one, so the SSH stop never waits for the reboot thread itself."""
        table = c_code(read("framework/compose/supervision_start.c"))
        entry = table[table.index('CRUX_CLI_COMMAND("factory reset"'):]
        entry = entry[:entry.index("factory_reset_command")]
        self.assertIn("CRUX_CLI_CHANNEL_SERIAL,", entry)
        self.assertNotIn("CRUX_CLI_CHANNEL_SSH", entry)

    def test_the_whole_table_of_the_service_is_closed(self):
        start = body(c_code(read("framework/compose/access_start.c")),
                     "crux_framework_mgmt_port_services_start(const management_port_config_t *config)\n{")
        self.assertIn("crux_config_service_start(service_table, service_table_count)", start)
        self.assertLess(start.index("service_table = "), start.index("crux_config_service_start("))


if __name__ == "__main__":
    unittest.main()
