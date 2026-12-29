# SPDX-License-Identifier: Apache-2.0
"""Checks of the crash records as files, CRUX_FRAMEWORK_CRASH_DUMP_STORE of framework/Kconfig.

What each part does is in the host tests test_crash_store.c, test_crash_commands.c,
test_storage_logs.c and test_file_area_start.c. This file holds the defaults of the symbols and the
order in which framework.c and the Access start call the parts, which no host test compiles.
"""

import pathlib
import re
import sys
import tempfile
import unittest

import yaml

import ci_map
from test_framework_ssh import ROOT, c_code, cmake_code, function_body, guarded, read

sys.path.insert(0, str(ROOT / "tests" / "build"))
from test_board_neutral_zephyr import KCONFIGLIB  # noqa: E402

STORE = "CRUX_FRAMEWORK_CRASH_DUMP_STORE"
RECORD = "CRUX_FRAMEWORK_CRASH_RECORD"
DUMP = "CRUX_FRAMEWORK_CRASH_DUMP"
# The Crux and Zephyr symbols that framework/Kconfig reads here, as plain prompted symbols.
BASE = ("CRUX_TIME", "CRUX_LOGGING", "MULTITHREADING", "CRUX_ACCESS", "CRUX_CONFIG_SERVICE",
        "CRUX_MGMT_STATUS", "CRUX_SYSTEM", "FILE_SYSTEM", "TASK_WDT", "RETAINED_MEM",
        "CRUX_FRAMEWORK")
BOARD = ("ARCH_SUPPORTS_COREDUMP", "CPU_CORTEX_M")
STUBS = tuple(name for name in BASE if name != "CRUX_FRAMEWORK") + BOARD + (
    "BOARD_NATIVE_SIM", "DEBUG_COREDUMP", "TASK_WDT_HW_FALLBACK")
NODE = "$(dt_nodelabel_enabled,crux_framework_crash)"


@unittest.skipUnless(KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class Defaults(unittest.TestCase):
    """framework/Kconfig itself, evaluated, for a devicetree with the node of the record or without."""

    def kconf(self, *enabled, node=True, **values):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            text = read("framework/Kconfig")
            self.assertIn(NODE, text)
            (root / "framework").write_text(text.replace(NODE, "y" if node else "n"))
            (root / "Kconfig").write_text(
                "".join(f'config {name}\n\tbool "{name}"\n' for name in STUBS) +
                f'source "{root / "framework"}"\n')
            kconf = KCONFIGLIB.Kconfig(str(root / "Kconfig"), warn=False)
        for name in BASE + enabled:
            kconf.syms[name].set_value("y")
        for name, value in values.items():
            kconf.syms[name].set_value(value)
        return kconf

    def value(self, kconf, name):
        return kconf.syms[name].str_value

    def test_it_is_off_by_default(self):
        kconf = self.kconf(*BOARD, DUMP)
        self.assertEqual(("y", "y", "n"), tuple(self.value(kconf, name) for name in (DUMP, RECORD, STORE)))

    def test_it_keeps_five_records(self):
        kconf = self.kconf(*BOARD, DUMP, STORE)
        self.assertEqual("y", self.value(kconf, STORE))
        self.assertEqual("5", self.value(kconf, "CRUX_FRAMEWORK_CRASH_DUMP_FILES"))

    def test_it_needs_a_record_and_a_volume(self):
        self.assertEqual("n", self.value(self.kconf(*BOARD, STORE), STORE))
        self.assertEqual("n", self.value(self.kconf(*BOARD, DUMP, STORE, node=False), STORE))
        self.assertEqual("n", self.value(self.kconf(*BOARD, DUMP, STORE,
                                                    CRUX_FRAMEWORK_ACCESS="n"), STORE))

    def test_a_simulated_image_has_the_record_without_the_dump(self):
        kconf = self.kconf("BOARD_NATIVE_SIM", "CRUX_FRAMEWORK_FAULT_INJECTION", STORE)
        self.assertEqual(("n", "y", "y"), tuple(self.value(kconf, name) for name in (DUMP, RECORD, STORE)))
        kconf = self.kconf("BOARD_NATIVE_SIM", STORE)
        self.assertEqual(("n", "n"), tuple(self.value(kconf, name) for name in (RECORD, STORE)))


class Build(unittest.TestCase):
    def test_the_sources_are_built_under_their_symbols(self):
        framework = cmake_code(read("framework/CMakeLists.txt"))
        for symbol, sources in (
                (RECORD, ("framework/src/crash_record.c", "framework/ports/zephyr/crash_area_zephyr.c")),
                (DUMP, ("framework/ports/zephyr/crash_zephyr.c",)),
                (STORE, ("framework/src/crash_store.c",))):
            block = re.search(rf"if\(CONFIG_{symbol}\)(.*?)\n\s*endif\(\)", framework, re.DOTALL)
            self.assertIsNotNone(block, symbol)
            for source in sources:
                self.assertIn(source, block.group(1))
        compose = cmake_code(read("framework/compose/CMakeLists.txt"))
        block = re.search(rf"if\(CONFIG_{STORE} AND CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI\)"
                          r"(.*?)\nendif\(\)", compose, re.DOTALL)
        self.assertIsNotNone(block)
        self.assertIn("crash_commands_record.c", block.group(1))
        self.assertIn("framework/src/crash_commands.c", block.group(1))
        self.assertIn("CRUX_CLI_MODULE(crux_framework_crash, crux_framework_crash_commands);",
                      c_code(read("framework/compose/crash_commands_record.c")))


class Wiring(unittest.TestCase):
    def setUp(self):
        self.code = c_code(read("framework/src/framework.c"))
        self.access = c_code(read("framework/compose/access_start.c"))

    def assertGuarded(self, text, position):
        self.assertTrue(guarded(text, position, f"CONFIG_{STORE}"))

    def test_the_access_start_binds_the_root_without_stopping_at_a_failure(self):
        core = function_body(self.access,
                             "management_port_status_t crux_framework_mgmt_port_core_start(")
        bind = core.index("crux_framework_storage_port_crashes_bind(")
        self.assertIn("config->crash_files > 0u &&", core[bind - 60:bind])
        self.assertIn("note(CRUX_LOG_ERROR,", core[bind:bind + 300])
        self.assertNotIn("return", core[bind:bind + 300])
        config = function_body(self.code, "static management_port_config_t management_config(void)")
        self.assertGuarded(config, config.index("config.crash_files = CRASH_STORE_RECORDS_MAX;"))
        self.assertIn("config.crash_file_bytes = crux_framework_crash_port_memory()->size;", config)
        self.assertIn("config.crash_text_bytes = CRASH_TEXT_SIZE;", config)

    def test_the_storage_worker_stores_a_while_after_the_start_and_with_no_application_too(self):
        tick = function_body(self.code, "static bool storage_tick(void)")
        work = tick.index("crux_framework_crash_store_work()")
        self.assertGuarded(tick, work)
        self.assertLess(tick.index("atomic_load(&fw.startup_done)"), work)
        self.assertRegex(tick, r"if \(application_present\(\)\) \{\s*check_data_root\(\);")
        phase = function_body(self.code, "static int phase_storage_and_access(void)")
        self.assertRegex(phase, r"if \(core_started && \(application_present\(\) \|\| STORES_CRASHES\)\)")
        self.assertRegex(self.code, rf"#ifdef CONFIG_{STORE}\n(?:[^\n]*\n)*?#define STORES_CRASHES true")

    def test_the_file_log_counts_the_records_as_bytes_of_others(self):
        start = function_body(self.code, "static void start_log_file(void)")
        add = start.index("boot.other_max_bytes += crux_framework_crashes_limit();")
        self.assertGuarded(start, add)
        self.assertLess(add, start.index("crux_framework_log_file_start(&boot, core_started);"))

    def test_the_event_of_the_command_is_declared(self):
        self.assertIn('{FRAMEWORK_EVENT_CRASH_CLEARED, "crash.files_cleared", CRUX_SECURITY_EVENT_CHANGE}',
                      self.access)

    def test_a_factory_reset_ends_the_store_and_removes_the_files(self):
        reset = function_body(self.code, "static management_port_status_t factory_reset(void)")
        close = reset.index("!crux_framework_crash_store_close()")
        self.assertGuarded(reset, close)
        # Before the RAM is erased: a store that still runs could write it to the volume.
        self.assertLess(reset.index("return MANAGEMENT_PORT_ERR_STEP_FAILED;", close),
                        reset.index("erase_kept_ram()"))
        # In every image with Access, as the other roots.
        removal = function_body(self.access,
                                "management_port_status_t crux_framework_mgmt_port_factory_reset(")
        crashes = removal.index("!crux_framework_root_reset(STORAGE_PORT_CRASHES_ROOT)")
        self.assertGreater(crashes, removal.index("STORAGE_PORT_LOGS_ROOT"))
        self.assertLess(crashes, removal.index("crux_credential_erase_accounts()"))
        self.assertLess(crashes, removal.index("CONFIG_SETTINGS_FILE"))
        opening = removal.rfind("#if", 0, crashes)
        self.assertTrue(opening < 0 or "#endif" in removal[opening:crashes])

    def test_a_planned_reset_ends_the_store_so_that_it_is_no_attempt(self):
        planned = function_body(self.code, "void crux_framework_control_planned_reset(void)")
        close = planned.index("crux_framework_crash_store_close()")
        self.assertGuarded(planned, close)
        self.assertGreater(close, planned.index("say_factory_reset(factory_reset());"))
        self.assertLess(close, planned.index("crux_framework_log_file_sync();"))

    def test_the_reboot_thread_has_time_for_it(self):
        code = c_code(read("framework/ports/zephyr/reboot_zephyr.c"))
        self.assertGuarded(code, code.index("#define REBOOT_CRASH_CLOSE_MS CRASH_STORE_CLOSE_MS"))
        self.assertRegex(code, r"#define REBOOT_RELOAD_MS[^\n]*(\\\n[^\n]*)*REBOOT_CRASH_CLOSE_MS")

    def test_the_worker_feeds_its_channel_between_two_pieces(self):
        run = function_body(c_code(read("framework/ports/zephyr/storage_worker_zephyr.c")),
                            "static void storage_worker_run(")
        loop = run[run.index("for (;;)"):]
        tick = loop.index("worker_tick()")
        self.assertLess(loop.index("crux_framework_supv_port_feed_channel(channel);"), tick)
        self.assertGreater(loop.rindex("crux_framework_supv_port_feed_channel(channel);"), tick)
        self.assertRegex(loop, r"k_msleep\(more \? STORAGE_WORKER_PAUSE_MS : \(int32_t\)worker_period_ms\);")


class ArmBuild(unittest.TestCase):
    """The CI build of the core dump backend, crash_zephyr.c, for the board. No native_sim image and no
    host test compiles that file against Zephyr's own headers."""

    SCENARIO = "tests/zephyr/framework_crash_dump_link"

    def test_the_scenario_is_built_for_the_board_only_and_never_run(self):
        tests = yaml.safe_load(read(f"{self.SCENARIO}/testcase.yaml"))["tests"]
        self.assertEqual(["crux.framework.crash_dump_link_rt1060"], list(tests))
        scenario = tests["crux.framework.crash_dump_link_rt1060"]
        self.assertIs(True, scenario["build_only"])
        self.assertEqual(["mimxrt1060_evk@B/mimxrt1062/qspi"], scenario["platform_allow"])

    def test_the_image_has_the_backend_or_the_build_stops(self):
        self.assertIn(f"CONFIG_{DUMP}=y", read(f"{self.SCENARIO}/prj.conf").splitlines())
        self.assertRegex(cmake_code(read(f"{self.SCENARIO}/CMakeLists.txt")),
                         rf"if\(NOT CONFIG_{DUMP}\)\s+message\(FATAL_ERROR")

    def test_no_deprecated_crux_symbol_is_on_in_the_image(self):
        # Twister builds with warnings as errors, and Zephyr then stops at an enabled symbol that selects
        # DEPRECATED. The files are merged as CMakeLists.txt orders them: a later one wins.
        deprecated = {name for name, body in re.findall(r"^config (\w+)\n((?:[ \t].*\n|\n)*)", read("zephyr/Kconfig"),
                                                        flags=re.MULTILINE) if "select DEPRECATED" in body}
        self.assertIn("CRUX_FILE_FATFS_RT1060_RAM_DISK", deprecated)
        fragments = re.search(r"set\(EXTRA_CONF_FILE([^)]*)\)", cmake_code(read(f"{self.SCENARIO}/CMakeLists.txt")))
        folders = {"${crux_base_image}": "tests/framework/fixture/image", "${CMAKE_CURRENT_LIST_DIR}": self.SCENARIO}
        files = [f"{self.SCENARIO}/prj.conf"]
        for path in re.findall(r'"([^"]+)"', fragments[1]):
            variable, _, rest = path.partition("/")
            files.append(f"{folders[variable]}/{rest}")
        values = dict(re.findall(r"^CONFIG_(\w+)=(.*)$", "\n".join(map(read, files)), flags=re.MULTILINE))
        self.assertEqual([], sorted(name for name in deprecated if values.get(name) == "y"))
        self.assertEqual("y", values["CRUX_FILE_FATFS_RAM_DISK"])

    @ci_map.needs_tomllib
    def test_the_check_builds_the_scenario_and_fails_when_twister_filters_it_out(self):
        run = ci_map.run("crash-dump-board-build")
        self.assertIn(f"-T crux/{self.SCENARIO}", run)
        self.assertIn("--build-only", run)
        # Twister succeeds when it filters every scenario out, so the check reads its report.
        self.assertIn('("crux.framework.crash_dump_link_rt1060", "not run")', run)


if __name__ == "__main__":
    unittest.main()
